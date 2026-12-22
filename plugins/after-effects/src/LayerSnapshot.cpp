#include "LayerSnapshot.h"

#include "PngWriter.h"
#include "Streams.h"

#include "PipeConnection.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>

namespace spatialae::bridge {

namespace {

using ipc::Json;

const Suites &S()
{
    return g_suites;
}

constexpr int kMinSize = 64;
constexpr int kMaxSize = 2048;

std::wstring snapshotDir()
{
    wchar_t temp[MAX_PATH + 1] = {};
    const DWORD n = GetTempPathW(MAX_PATH + 1, temp);
    std::wstring dir = (n > 0 && n <= MAX_PATH) ? std::wstring(temp, n) : std::wstring(L".\\");
    dir += L"SpatialAe";
    CreateDirectoryW(dir.c_str(), nullptr);
    dir += L"\\snapshots";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

// Owns the render options.
struct Options
{
    AEGP_LayerRenderOptionsH h = nullptr;
    ~Options()
    {
        if (h)
            S().layerRender->AEGP_Dispose(h);
    }
};

// Checks the frame in however the copy ends.
struct Receipt
{
    AEGP_FrameReceiptH h = nullptr;
    ~Receipt()
    {
        if (h)
            S().render->AEGP_CheckinFrame(h);
    }
};

std::int64_t integerParam(const Json &params, const char *name, std::int64_t fallback, bool required)
{
    const Json &v = params[name];
    if (v.isNull()) {
        if (required)
            throw ParamsError{std::string("\"") + name + "\" is required"};
        return fallback;
    }
    if (!v.isNumber())
        throw ParamsError{std::string("\"") + name + "\" must be a number"};
    const auto n = v.asInteger(-(std::int64_t(1) << 53), std::int64_t(1) << 53);
    if (!n)
        throw ParamsError{std::string("\"") + name + "\" must be an integer"};
    return *n;
}

} // namespace

void cleanSnapshots()
{
    const std::wstring dir = snapshotDir();
    WIN32_FIND_DATAW f{};
    const HANDLE h = FindFirstFileW((dir + L"\\*.png").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do {
        DeleteFileW((dir + L"\\" + f.cFileName).c_str());
    } while (FindNextFileW(h, &f));
    FindClose(h);
}

Json renderLayerFrame(const Json &params)
{
    if (!S().layerRender || !S().render || !S().world)
        throw HostFailure{"this After Effects does not provide the render suites ae.renderLayerFrame needs"};
    if (!params.isObject())
        throw ParamsError{"params must be an object"};
    const std::int64_t compId = integerParam(params, "compId", 0, true);
    const std::int64_t layerId = integerParam(params, "layerId", 0, true);
    const std::int64_t maxSize = integerParam(params, "maxSize", 1024, false);
    if (compId <= 0 || compId > 0x7FFFFFFF)
        throw ParamsError{"\"compId\" must be a project item id"};
    if (layerId <= 0 || layerId > 0x7FFFFFFF)
        throw ParamsError{"\"layerId\" must be a layer id"};
    if (maxSize < kMinSize || maxSize > kMaxSize)
        throw ParamsError{format("\"maxSize\" must be %d-%d", kMinSize, kMaxSize)};
    std::optional<A_Time> time;
    if (!params["time"].isNull()) {
        time = timeFromJson(params["time"]);
        if (!time)
            throw ParamsError{"\"time\" must be [value, scale]"};
    }

    const auto started = std::chrono::steady_clock::now();
    const AEGP_ItemH item = findComp(compId);
    AEGP_CompH comp = nullptr;
    AE_CHECK(S().comps->AEGP_GetCompFromItem(item, &comp));
    AEGP_LayerH layer = nullptr;
    {
        QuietErrors quiet;
        if (S().layers->AEGP_GetLayerFromLayerID(comp, static_cast<AEGP_LayerIDVal>(layerId), &layer) != A_Err_NONE)
            layer = nullptr;
    }
    if (!layer)
        throw NotFound{format("layer %lld is not in composition %lld", static_cast<long long>(layerId),
                              static_cast<long long>(compId))};

    AEGP_ObjectType type = AEGP_ObjectType_NONE;
    AE_CHECK(S().layers->AEGP_GetLayerObjectType(layer, &type));
    if (type != AEGP_ObjectType_AV && type != AEGP_ObjectType_TEXT && type != AEGP_ObjectType_VECTOR)
        throw Rejected{"only footage, solid, precomp, text and shape layers have pixels to snapshot"};
    AEGP_LayerFlags flags = 0;
    AE_CHECK(S().layers->AEGP_GetLayerFlags(layer, &flags));
    if (flags & AEGP_LayerFlag_NULL_LAYER)
        throw Rejected{"a null layer has no pixels"};

    // The size the downsample factor is chosen from: the source's, else the
    // comp's (text and shape layers are comp-sized).
    A_long sourceW = 0, sourceH = 0;
    AEGP_ItemH source = nullptr;
    if (S().layers->AEGP_GetLayerSourceItem(layer, &source) == A_Err_NONE && source)
        AE_CHECK(S().items->AEGP_GetItemDimensions(source, &sourceW, &sourceH));
    if (sourceW <= 0 || sourceH <= 0)
        AE_CHECK(S().items->AEGP_GetItemDimensions(item, &sourceW, &sourceH));
    if (sourceW <= 0 || sourceH <= 0)
        throw Rejected{"the layer has no size"};
    const int factor = std::clamp(static_cast<int>(std::ceil(static_cast<double>(std::max(sourceW, sourceH)) /
                                                             static_cast<double>(maxSize))),
                                  1, 64);

    Options options;
    AE_CHECK(S().layerRender->AEGP_NewFromLayer(S().id, layer, &options.h));
    if (time) {
        A_Time layerTime{};
        AE_CHECK(S().layers->AEGP_ConvertCompToLayerTime(layer, &*time, &layerTime));
        AE_CHECK(S().layerRender->AEGP_SetTime(options.h, layerTime));
    }
    AE_CHECK(S().layerRender->AEGP_SetWorldType(options.h, AEGP_WorldType_8));
    AE_CHECK(S().layerRender->AEGP_SetDownsampleFactor(options.h, static_cast<A_short>(factor),
                                                       static_cast<A_short>(factor)));
    AE_CHECK(S().layerRender->AEGP_SetMatteMode(options.h, AEGP_MatteMode_STRAIGHT));

    png::Image image;
    A_LRect region{};
    {
        Receipt receipt;
        AE_CHECK(S().render->AEGP_RenderAndCheckoutLayerFrame(options.h, nullptr, nullptr, &receipt.h));
        if (!receipt.h)
            throw HostFailure{"After Effects rendered no frame (canceled?)"};
        AEGP_WorldH world = nullptr;
        AE_CHECK(S().render->AEGP_GetReceiptWorld(receipt.h, &world));
        if (!world)
            throw HostFailure{"After Effects returned no image"};
        S().render->AEGP_GetRenderedRegion(receipt.h, &region);
        AEGP_WorldType worldType = AEGP_WorldType_NONE;
        AE_CHECK(S().world->AEGP_GetType(world, &worldType));
        if (worldType != AEGP_WorldType_8)
            throw HostFailure{format("After Effects returned a %ld-type image, not 8 bits", static_cast<long>(worldType))};
        A_long w = 0, h = 0;
        A_u_long rowBytes = 0;
        PF_Pixel8 *base = nullptr;
        AE_CHECK(S().world->AEGP_GetSize(world, &w, &h));
        AE_CHECK(S().world->AEGP_GetRowBytes(world, &rowBytes));
        AE_CHECK(S().world->AEGP_GetBaseAddr8(world, &base));
        if (w <= 0 || h <= 0 || !base || rowBytes < static_cast<A_u_long>(w) * sizeof(PF_Pixel8) || w > 16384 ||
            h > 16384)
            throw HostFailure{format("After Effects returned an unusable image (%ld x %ld)", static_cast<long>(w),
                                     static_cast<long>(h))};
        image.width = w;
        image.height = h;
        image.rgba.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
        for (A_long y = 0; y < h; ++y) {
            const auto *row = reinterpret_cast<const PF_Pixel8 *>(reinterpret_cast<const char *>(base) +
                                                                  static_cast<std::size_t>(y) * rowBytes);
            std::uint8_t *out = image.rgba.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 4u;
            for (A_long x = 0; x < w; ++x, out += 4) {
                out[0] = row[x].red;
                out[1] = row[x].green;
                out[2] = row[x].blue;
                out[3] = row[x].alpha;
            }
        }
    } // checked in here, before encoding

    const int renderedW = image.width;
    const int renderedH = image.height;
    image = png::fit(image, static_cast<int>(maxSize));
    const std::vector<std::uint8_t> bytes = png::encode(image);
    if (bytes.empty())
        throw HostFailure{"the snapshot could not be encoded"};

    const std::wstring path = snapshotDir() + L"\\" +
                              ipc::win::fromUtf8(format("c%lld-l%lld-%llu.png", static_cast<long long>(compId),
                                                        static_cast<long long>(layerId),
                                                        static_cast<unsigned long long>(GetTickCount64())));
    FILE *file = nullptr;
    if (_wfopen_s(&file, path.c_str(), L"wb") != 0 || !file)
        throw HostFailure{"the snapshot file could not be created in %TEMP%\\SpatialAe\\snapshots"};
    const std::size_t written = std::fwrite(bytes.data(), 1, bytes.size(), file);
    std::fclose(file);
    if (written != bytes.size()) {
        DeleteFileW(path.c_str());
        throw HostFailure{"the snapshot file could not be written (disk full?)"};
    }

    Json result(Json::Object{});
    result.set("path", ipc::win::toUtf8(path));
    result.set("width", static_cast<std::int64_t>(image.width));
    result.set("height", static_cast<std::int64_t>(image.height));
    result.set("downsample", static_cast<std::int64_t>(factor));
    Json::Array rect{Json(0.0), Json(0.0), Json(static_cast<double>(renderedW) * factor),
                     Json(static_cast<double>(renderedH) * factor)};
    result.set("rect", Json(std::move(rect)));
    result.set("sourceWidth", static_cast<std::int64_t>(sourceW));
    result.set("sourceHeight", static_cast<std::int64_t>(sourceH));
    Json::Array rr{Json(static_cast<std::int64_t>(region.left)), Json(static_cast<std::int64_t>(region.top)),
                   Json(static_cast<std::int64_t>(region.right)), Json(static_cast<std::int64_t>(region.bottom))};
    result.set("renderedRegion", Json(std::move(rr)));
    result.set("renderMs", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
    logLine(format("ae.renderLayerFrame: layer %lld, %d x %d (factor %d) in %.0f ms", static_cast<long long>(layerId),
                   image.width, image.height, factor, result["renderMs"].asNumber()));
    return result;
}

} // namespace spatialae::bridge
