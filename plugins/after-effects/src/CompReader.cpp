#include "CompReader.h"

#include "Streams.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace spatialae::bridge {

namespace {

using ipc::Json;

// A page stops after the layer that crosses either budget, so a page holds
// at least one layer. Both are far below the 1 MiB frame limit and keep a
// read from stalling After Effects' UI.
constexpr std::size_t kPageBudgetBytes = 384 * 1024;
constexpr double kPageBudgetMs = 100.0;
// A longer expression is cut and marked "truncated": it is kept for display,
// never for writing back.
constexpr std::size_t kMaxExpressionBytes = 200 * 1024;
// Keyframes listed per transform property; more are counted, not listed.
constexpr std::size_t kMaxListedKeys = 1000;

const Suites &S()
{
    return g_suites;
}

// Most layers a single ae.readComp may name in "layerIds".
constexpr std::size_t kMaxLayerIds = 100;

// FNV-1a, 64 bits, as 16 hex digits. Json objects keep their keys sorted, so
// the same record always gives the same text and the same fingerprint.
std::string fingerprint(const Json &record)
{
    std::uint64_t h = 1469598103934665603ull;
    for (const unsigned char c : record.dump()) {
        h ^= c;
        h *= 1099511628211ull;
    }
    static const char digits[] = "0123456789abcdef";
    std::string out(16, '0');
    for (int i = 15; i >= 0; --i, h >>= 4)
        out[static_cast<std::size_t>(i)] = digits[h & 0xF];
    return out;
}

// Non-fatal problems while reading one layer: the layer is still returned,
// with what could be read and these notes.
struct Notes
{
    std::vector<Json> list;
    bool ok(const char *what, A_Err err)
    {
        if (err == A_Err_NONE)
            return true;
        list.emplace_back(format("%s failed (A_Err %ld)", what, static_cast<long>(err)));
        return false;
    }
};
#define NOTE_OK(notes, call) (notes).ok(#call, (call))

Json number(double v)
{
    return Json(v);
}

Json integer(std::int64_t v)
{
    return Json(v);
}

Json array(std::initializer_list<double> values)
{
    Json::Array a;
    for (double v : values)
        a.emplace_back(v);
    return Json(std::move(a));
}

double ratio(const A_Ratio &r)
{
    return r.den ? static_cast<double>(r.num) / static_cast<double>(r.den) : 0.0;
}

Json color(const AEGP_ColorVal &c)
{
    return array({c.redF, c.greenF, c.blueF, c.alphaF});
}

const char *objectTypeName(AEGP_ObjectType t)
{
    switch (t) {
    case AEGP_ObjectType_AV: return "av";
    case AEGP_ObjectType_LIGHT: return "light";
    case AEGP_ObjectType_CAMERA: return "camera";
    case AEGP_ObjectType_TEXT: return "text";
    case AEGP_ObjectType_VECTOR: return "shape";
    case AEGP_ObjectType_3D_MODEL: return "3d-model";
    case AEGP_ObjectType_3D_PARAMETRIC_MESH: return "parametric-mesh";
    default: return "unknown";
    }
}

const char *streamTypeName(AEGP_StreamType t)
{
    switch (t) {
    case AEGP_StreamType_NO_DATA: return "none";
    case AEGP_StreamType_ThreeD_SPATIAL: return "3d-spatial";
    case AEGP_StreamType_ThreeD: return "3d";
    case AEGP_StreamType_TwoD_SPATIAL: return "2d-spatial";
    case AEGP_StreamType_TwoD: return "2d";
    case AEGP_StreamType_OneD: return "1d";
    case AEGP_StreamType_COLOR: return "color";
    case AEGP_StreamType_ARB: return "arbitrary";
    case AEGP_StreamType_MARKER: return "marker";
    case AEGP_StreamType_LAYER_ID: return "layer-id";
    case AEGP_StreamType_MASK_ID: return "mask-id";
    case AEGP_StreamType_MASK: return "mask";
    default: return "other";
    }
}

Json layerFlags(AEGP_LayerFlags flags)
{
    static const std::pair<AEGP_LayerFlags, const char *> kNames[] = {
        {AEGP_LayerFlag_VIDEO_ACTIVE, "videoActive"},
        {AEGP_LayerFlag_AUDIO_ACTIVE, "audioActive"},
        {AEGP_LayerFlag_EFFECTS_ACTIVE, "effectsActive"},
        {AEGP_LayerFlag_MOTION_BLUR, "motionBlur"},
        {AEGP_LayerFlag_FRAME_BLENDING, "frameBlending"},
        {AEGP_LayerFlag_LOCKED, "locked"},
        {AEGP_LayerFlag_SHY, "shy"},
        {AEGP_LayerFlag_COLLAPSE, "collapse"},
        {AEGP_LayerFlag_AUTO_ORIENT_ROTATION, "autoOrientAlongPath"},
        {AEGP_LayerFlag_ADJUSTMENT_LAYER, "adjustment"},
        {AEGP_LayerFlag_TIME_REMAPPING, "timeRemapping"},
        {AEGP_LayerFlag_LAYER_IS_3D, "is3D"},
        {AEGP_LayerFlag_LOOK_AT_CAMERA, "lookAtCamera"},
        {AEGP_LayerFlag_LOOK_AT_POI, "lookAtPointOfInterest"},
        {AEGP_LayerFlag_SOLO, "solo"},
        {AEGP_LayerFlag_MARKERS_LOCKED, "markersLocked"},
        {AEGP_LayerFlag_NULL_LAYER, "null"},
        {AEGP_LayerFlag_HIDE_LOCKED_MASKS, "hideLockedMasks"},
        {AEGP_LayerFlag_GUIDE_LAYER, "guide"},
        {AEGP_LayerFlag_ADVANCED_FRAME_BLENDING, "advancedFrameBlending"},
        {AEGP_LayerFlag_SUBLAYERS_RENDER_SEPARATELY, "sublayersRenderSeparately"},
        {AEGP_LayerFlag_ENVIRONMENT_LAYER, "environment"},
    };
    Json::Array names;
    AEGP_LayerFlags known = 0;
    for (const auto &[bit, name] : kNames) {
        known |= bit;
        if (flags & bit)
            names.emplace_back(name);
    }
    // Bits this SDK does not name are kept, not dropped.
    for (int bit = 0; bit < 32; ++bit) {
        const AEGP_LayerFlags mask = static_cast<AEGP_LayerFlags>(1u << bit);
        if ((flags & mask) && !(known & mask))
            names.emplace_back(format("0x%08lx", static_cast<unsigned long>(mask)));
    }
    return Json(std::move(names));
}

// The stream's value at comp time `t`, or null for types SpatialAe does not
// read (markers, masks, text documents, arbitrary data).
Json streamValue(AEGP_StreamRefH h, AEGP_StreamType type, const A_Time &t, bool preExpression, Notes &notes)
{
    switch (type) {
    case AEGP_StreamType_OneD:
    case AEGP_StreamType_TwoD:
    case AEGP_StreamType_TwoD_SPATIAL:
    case AEGP_StreamType_ThreeD:
    case AEGP_StreamType_ThreeD_SPATIAL:
    case AEGP_StreamType_COLOR:
        break;
    default:
        return Json();
    }
    AEGP_StreamValue2 v = {};
    if (!NOTE_OK(notes, S().streams->AEGP_GetNewStreamValue(S().id, h, AEGP_LTimeMode_CompTime, &t,
                                                            preExpression ? TRUE : FALSE, &v)))
        return Json();
    Json out;
    switch (type) {
    case AEGP_StreamType_OneD: out = number(v.val.one_d); break;
    case AEGP_StreamType_TwoD:
    case AEGP_StreamType_TwoD_SPATIAL: out = array({v.val.two_d.x, v.val.two_d.y}); break;
    case AEGP_StreamType_ThreeD:
    case AEGP_StreamType_ThreeD_SPATIAL: out = array({v.val.three_d.x, v.val.three_d.y, v.val.three_d.z}); break;
    case AEGP_StreamType_COLOR: out = color(v.val.color); break;
    default: break;
    }
    S().streams->AEGP_DisposeStreamValue(&v);
    return out;
}

// {"text", "enabled", "truncated"?} when the stream has an expression.
Json expression(AEGP_StreamRefH h, Notes &notes)
{
    AEGP_MemHandle text = nullptr;
    if (S().streams->AEGP_GetExpression(S().id, h, &text) != A_Err_NONE)
        return Json(); // the stream cannot have an expression
    std::string source = takeString(text);
    if (source.empty())
        return Json();
    A_Boolean enabled = FALSE;
    NOTE_OK(notes, S().streams->AEGP_GetExpressionState(S().id, h, &enabled));
    Json e(Json::Object{});
    if (source.size() > kMaxExpressionBytes) {
        std::size_t cut = kMaxExpressionBytes;
        while (cut > 0 && (static_cast<unsigned char>(source[cut]) & 0xC0) == 0x80)
            --cut; // keep whole UTF-8 characters
        source.resize(cut);
        e.set("truncated", true);
    }
    e.set("text", std::move(source));
    e.set("enabled", enabled != FALSE);
    return e;
}

// Adds "keyframes" (and "keyframesTruncated") to a property record.
void listKeyframes(Json &p, AEGP_StreamRefH s, AEGP_StreamType type, Notes &notes)
{
    try {
        bool truncated = false;
        p.set("keyframes", readKeyframes(s, type, kMaxListedKeys, &truncated));
        if (truncated)
            p.set("keyframesTruncated", true);
    } catch (const HostFailure &f) {
        notes.list.emplace_back("keyframes: " + f.message);
    }
}

std::int64_t keyCount(AEGP_StreamRefH h)
{
    A_long n = 0;
    if (S().keys->AEGP_GetStreamNumKFs(h, &n) != A_Err_NONE || n < 0)
        return 0;
    return n;
}

// One layer property: {"streamType", "value", "keys", "varying",
// "expression"?, "preExpressionValue"?, "separated"?, "dimensions"?}.
// Null when the property does not exist on this layer.
Json property(AEGP_LayerH layer, AEGP_LayerStream which, const A_Time &t, Notes &notes, bool listKeys)
{
    A_Boolean legal = FALSE;
    if (S().streams->AEGP_IsStreamLegal(layer, which, &legal) != A_Err_NONE || !legal)
        return Json();
    Stream s;
    if (!NOTE_OK(notes, S().streams->AEGP_GetNewLayerStream(S().id, layer, which, s.out())) || !s.get())
        return Json();
    AEGP_StreamType type = AEGP_StreamType_NO_DATA;
    NOTE_OK(notes, S().streams->AEGP_GetStreamType(s.get(), &type));

    Json p(Json::Object{});
    p.set("streamType", streamTypeName(type));
    p.set("value", streamValue(s.get(), type, t, false, notes));
    std::int64_t keys = keyCount(s.get());
    A_Boolean varying = FALSE;
    NOTE_OK(notes, S().streams->AEGP_IsStreamTimevarying(s.get(), &varying));
    p.set("varying", varying != FALSE);
    if (listKeys && keys > 0)
        listKeyframes(p, s.get(), type, notes);

    Json expr = expression(s.get(), notes);
    if (!expr.isNull()) {
        if (expr["enabled"].asBool())
            p.set("preExpressionValue", streamValue(s.get(), type, t, true, notes));
        p.set("expression", std::move(expr));
    }

    // Separated dimensions (Position): keys and expressions live on the
    // per-dimension followers, not on the leader.
    A_Boolean leader = FALSE;
    if (S().dynamic->AEGP_IsSeparationLeader(s.get(), &leader) == A_Err_NONE && leader) {
        A_Boolean separated = FALSE;
        NOTE_OK(notes, S().dynamic->AEGP_AreDimensionsSeparated(s.get(), &separated));
        p.set("separated", separated != FALSE);
        if (separated) {
            A_short dims = 0;
            NOTE_OK(notes, S().keys->AEGP_GetStreamValueDimensionality(s.get(), &dims));
            Json::Array followers;
            for (A_short d = 0; d < dims; ++d) {
                Stream f;
                Json fj(Json::Object{});
                if (NOTE_OK(notes, S().dynamic->AEGP_GetSeparationFollower(s.get(), d, f.out())) && f.get()) {
                    const std::int64_t fk = keyCount(f.get());
                    keys += fk;
                    AEGP_StreamType ft = AEGP_StreamType_NO_DATA;
                    NOTE_OK(notes, S().streams->AEGP_GetStreamType(f.get(), &ft));
                    fj.set("streamType", streamTypeName(ft));
                    fj.set("value", streamValue(f.get(), ft, t, false, notes));
                    fj.set("keys", fk);
                    if (listKeys && fk > 0)
                        listKeyframes(fj, f.get(), ft, notes);
                    Json fe = expression(f.get(), notes);
                    if (!fe.isNull())
                        fj.set("expression", std::move(fe));
                }
                followers.push_back(std::move(fj));
            }
            p.set("dimensions", Json(std::move(followers)));
        }
    }
    p.set("keys", keys);
    return p;
}

Json timeValue(const A_Time &t)
{
    return number(seconds(t));
}

Json sourceItem(AEGP_ItemH item, Notes &notes)
{
    Json src(Json::Object{});
    A_long id = 0;
    NOTE_OK(notes, S().items->AEGP_GetItemID(item, &id));
    src.set("id", integer(id));
    AEGP_MemHandle name = nullptr;
    if (NOTE_OK(notes, S().items->AEGP_GetItemName(S().id, item, &name)))
        src.set("name", takeString(name));
    AEGP_ItemType type = AEGP_ItemType_NONE;
    NOTE_OK(notes, S().items->AEGP_GetItemType(item, &type));
    const char *kind = type == AEGP_ItemType_COMP ? "composition" : type == AEGP_ItemType_FOOTAGE ? "footage" : "other";
    A_long w = 0, h = 0;
    if (NOTE_OK(notes, S().items->AEGP_GetItemDimensions(item, &w, &h))) {
        src.set("width", integer(w));
        src.set("height", integer(h));
    }
    AEGP_ItemFlags flags = 0;
    if (NOTE_OK(notes, S().items->AEGP_GetItemFlags(item, &flags)))
        src.set("missing", (flags & AEGP_ItemFlag_MISSING) != 0);
    if (type == AEGP_ItemType_FOOTAGE && S().footage) {
        AEGP_FootageH footage = nullptr;
        AEGP_FootageSignature sig = AEGP_FootageSignature_NONE;
        if (NOTE_OK(notes, S().footage->AEGP_GetMainFootageFromItem(item, &footage)) && footage &&
            NOTE_OK(notes, S().footage->AEGP_GetFootageSignature(footage, &sig))) {
            if (sig == AEGP_FootageSignature_SOLID) {
                kind = "solid";
                AEGP_ColorVal c = {};
                if (NOTE_OK(notes, S().footage->AEGP_GetSolidFootageColor(item, FALSE, &c)))
                    src.set("color", color(c));
            } else if (sig == AEGP_FootageSignature_MISSING) {
                kind = "placeholder";
            } else {
                // The main file (AE 3D model layers: the model file SpatialAe
                // can show in its textured view).
                AEGP_MemHandle path = nullptr;
                if (NOTE_OK(notes, S().footage->AEGP_GetFootagePath(footage, 0, AEGP_FOOTAGE_MAIN_FILE_INDEX, &path)))
                    src.set("path", takeString(path));
            }
        }
    }
    src.set("kind", kind);
    return src;
}

Json readLayer(AEGP_CompH comp, A_long index, const A_Time &t)
{
    AEGP_LayerH layer = nullptr;
    AE_CHECK(S().layers->AEGP_GetCompLayerByIndex(comp, index, &layer));
    Notes notes;
    Json L(Json::Object{});

    AEGP_LayerIDVal id = 0;
    AE_CHECK(S().layers->AEGP_GetLayerID(layer, &id));
    L.set("id", integer(id));

    AEGP_MemHandle name = nullptr, sourceName = nullptr;
    if (NOTE_OK(notes, S().layers->AEGP_GetLayerName(S().id, layer, &name, &sourceName))) {
        // AEGP_GetLayerName is empty for layers that show their source name.
        L.set("name", takeString(name));
        L.set("sourceName", takeString(sourceName));
    }

    AEGP_ObjectType objectType = AEGP_ObjectType_NONE;
    NOTE_OK(notes, S().layers->AEGP_GetLayerObjectType(layer, &objectType));
    L.set("objectType", objectTypeName(objectType));
    L.set("objectTypeCode", integer(objectType));

    AEGP_LayerFlags flags = 0;
    NOTE_OK(notes, S().layers->AEGP_GetLayerFlags(layer, &flags));
    L.set("flags", layerFlags(flags));
    L.set("flagBits", integer(static_cast<std::int64_t>(static_cast<unsigned long>(flags))));

    AEGP_LayerH parent = nullptr;
    AEGP_LayerIDVal parentId = 0;
    if (NOTE_OK(notes, S().layers->AEGP_GetLayerParent(layer, &parent)) && parent)
        NOTE_OK(notes, S().layers->AEGP_GetLayerID(parent, &parentId));
    L.set("parentId", integer(parentId));

    A_Time inPoint{}, duration{}, offset{};
    A_Ratio stretch{1, 1};
    if (NOTE_OK(notes, S().layers->AEGP_GetLayerInPoint(layer, AEGP_LTimeMode_CompTime, &inPoint)))
        L.set("inPoint", timeValue(inPoint));
    if (NOTE_OK(notes, S().layers->AEGP_GetLayerDuration(layer, AEGP_LTimeMode_CompTime, &duration)))
        L.set("duration", timeValue(duration));
    if (NOTE_OK(notes, S().layers->AEGP_GetLayerOffset(layer, &offset)))
        L.set("startTime", timeValue(offset));
    if (NOTE_OK(notes, S().layers->AEGP_GetLayerStretch(layer, &stretch)))
        L.set("stretch", number(ratio(stretch)));

    AEGP_LayerQuality quality = AEGP_LayerQual_NONE;
    if (NOTE_OK(notes, S().layers->AEGP_GetLayerQuality(layer, &quality)))
        L.set("quality", integer(quality));
    // Cameras and lights have no pixels to sample: AE 26.3 returns A_Err 1
    // for them (measured), so do not ask.
    if (objectType != AEGP_ObjectType_CAMERA && objectType != AEGP_ObjectType_LIGHT) {
        AEGP_LayerSamplingQuality sampling = AEGP_LayerSamplingQual_BILINEAR;
        if (NOTE_OK(notes, S().layers->AEGP_GetLayerSamplingQuality(layer, &sampling)))
            L.set("samplingQuality", integer(sampling));
    }
    AEGP_LabelID label = 0;
    if (NOTE_OK(notes, S().layers->AEGP_GetLayerLabel(layer, &label)))
        L.set("label", integer(label));
    AEGP_LayerTransferMode transfer = {};
    if (NOTE_OK(notes, S().layers->AEGP_GetLayerTransferMode(layer, &transfer))) {
        Json tm(Json::Object{});
        tm.set("mode", integer(transfer.mode));
        tm.set("flags", integer(transfer.flags));
        tm.set("trackMatte", integer(transfer.track_matte));
        L.set("transferMode", std::move(tm));
    }

    AEGP_ItemH source = nullptr;
    if (NOTE_OK(notes, S().layers->AEGP_GetLayerSourceItem(layer, &source)) && source)
        L.set("source", sourceItem(source, notes));

    if (objectType != AEGP_ObjectType_CAMERA && objectType != AEGP_ObjectType_LIGHT) {
        A_FloatRect bounds = {};
        if (NOTE_OK(notes, S().layers->AEGP_GetLayerMaskedBounds(layer, AEGP_LTimeMode_CompTime, &t, &bounds)))
            L.set("bounds", array({bounds.left, bounds.top, bounds.right, bounds.bottom}));
    }
    if (S().effects) {
        A_long n = 0;
        if (NOTE_OK(notes, S().effects->AEGP_GetLayerNumEffects(layer, &n)))
            L.set("effectCount", integer(n));
    }
    if (S().masks) {
        A_long n = 0;
        if (NOTE_OK(notes, S().masks->AEGP_GetLayerNumMasks(layer, &n)))
            L.set("maskCount", integer(n));
    }

    struct Prop
    {
        const char *name;
        AEGP_LayerStream stream;
    };
    auto readProps = [&](std::initializer_list<Prop> props, bool listKeys = false) {
        Json group(Json::Object{});
        for (const Prop &p : props) {
            Json value = property(layer, p.stream, t, notes, listKeys);
            if (!value.isNull())
                group.set(p.name, std::move(value));
        }
        return group;
    };
    // For cameras and lights the Anchor Point stream is the Point of
    // Interest (docs/ae-integration-capabilities.md).
    L.set("transform", readProps({{"anchorPoint", AEGP_LayerStream_ANCHORPOINT},
                                  {"position", AEGP_LayerStream_POSITION},
                                  {"scale", AEGP_LayerStream_SCALE},
                                  {"orientation", AEGP_LayerStream_ORIENTATION},
                                  {"rotationX", AEGP_LayerStream_ROTATE_X},
                                  {"rotationY", AEGP_LayerStream_ROTATE_Y},
                                  {"rotationZ", AEGP_LayerStream_ROTATE_Z},
                                  {"opacity", AEGP_LayerStream_OPACITY}},
                                 true));

    // Extrusion (Advanced 3D / Cinema 4D renderers): SpatialAe shows such
    // layers flat and marks them. AE reports no comp renderer through the
    // AEGP API, so the depth is read whenever the stream is legal.
    if ((flags & AEGP_LayerFlag_LAYER_IS_3D) &&
        (objectType == AEGP_ObjectType_AV || objectType == AEGP_ObjectType_TEXT || objectType == AEGP_ObjectType_VECTOR)) {
        Json geometry = readProps({{"extrusionDepth", AEGP_LayerStream_EXTRUSION_DEPTH}});
        if (!geometry.asObject().empty())
            L.set("geometry", std::move(geometry));
    }

    if (objectType == AEGP_ObjectType_CAMERA && S().cameras) {
        Json cam = readProps({{"zoom", AEGP_LayerStream_ZOOM},
                              {"depthOfField", AEGP_LayerStream_DEPTH_OF_FIELD},
                              {"focusDistance", AEGP_LayerStream_FOCUS_DISTANCE},
                              {"aperture", AEGP_LayerStream_APERTURE},
                              {"blurLevel", AEGP_LayerStream_BLUR_LEVEL}},
                             true); // keyframes listed: SpatialAe edits these
        AEGP_CameraType type = AEGP_CameraType_NONE;
        if (NOTE_OK(notes, S().cameras->AEGP_GetCameraType(layer, &type)))
            cam.set("cameraType", type == AEGP_CameraType_PERSPECTIVE    ? "perspective"
                                  : type == AEGP_CameraType_ORTHOGRAPHIC ? "orthographic"
                                                                         : "unknown");
        AEGP_FilmSizeUnits units = AEGP_FilmSizeUnits_NONE;
        A_FpLong film = 0;
        if (NOTE_OK(notes, S().cameras->AEGP_GetCameraFilmSize(layer, &units, &film))) {
            cam.set("filmSize", number(film));
            cam.set("filmSizeUnits", units == AEGP_FilmSizeUnits_HORIZONTAL ? "horizontal"
                                     : units == AEGP_FilmSizeUnits_VERTICAL ? "vertical"
                                     : units == AEGP_FilmSizeUnits_DIAGONAL ? "diagonal"
                                                                            : "none");
        }
        L.set("camera", std::move(cam));
    }
    if (objectType == AEGP_ObjectType_LIGHT && S().lights) {
        Json light = readProps({{"intensity", AEGP_LayerStream_INTENSITY},
                                {"color", AEGP_LayerStream_COLOR},
                                {"coneAngle", AEGP_LayerStream_CONE_ANGLE},
                                {"coneFeather", AEGP_LayerStream_CONE_FEATHER},
                                {"castsShadows", AEGP_LayerStream_CASTS_SHADOWS},
                                {"shadowDarkness", AEGP_LayerStream_SHADOW_DARKNESS},
                                {"shadowDiffusion", AEGP_LayerStream_SHADOW_DIFFUSION},
                                {"falloffType", AEGP_LayerStream_LIGHT_FALLOFF_TYPE},
                                {"falloffStart", AEGP_LayerStream_LIGHT_FALLOFF_START},
                                {"falloffDistance", AEGP_LayerStream_LIGHT_FALLOFF_DISTANCE}},
                               true); // keyframes listed: SpatialAe edits these
        AEGP_LightType type = AEGP_LightType_NONE;
        if (NOTE_OK(notes, S().lights->AEGP_GetLightType(layer, &type))) {
            const char *name = "unknown";
            switch (type) {
            case AEGP_LightType_PARALLEL: name = "parallel"; break;
            case AEGP_LightType_SPOT: name = "spot"; break;
            case AEGP_LightType_POINT: name = "point"; break;
            case AEGP_LightType_AMBIENT: name = "ambient"; break;
            case AEGP_LightType_ENVIRONMENT: name = "environment"; break;
            default: break;
            }
            light.set("lightType", name);
            // The layer an environment light takes its image from.
            AEGP_LayerH image = nullptr;
            if (type == AEGP_LightType_ENVIRONMENT &&
                NOTE_OK(notes, S().lights->AEGP_GetLightSource(layer, &image)) && image) {
                AEGP_LayerIDVal imageId = 0;
                if (NOTE_OK(notes, S().layers->AEGP_GetLayerID(image, &imageId)))
                    light.set("sourceLayerId", static_cast<std::int64_t>(imageId));
            }
        }
        L.set("light", std::move(light));
    }

    // AE's own layer-to-comp matrix at this time: SpatialAe checks its
    // conversion against it. A_Matrix4 is row-major with row vectors
    // (translation in row 3).
    A_Matrix4 world = {};
    if (NOTE_OK(notes, S().layers->AEGP_GetLayerToWorldXform(layer, &t, &world))) {
        Json::Array m;
        for (const auto &row : world.mat)
            for (double v : row)
                m.emplace_back(v);
        L.set("toWorld", Json(std::move(m)));
    }

    if (!notes.list.empty())
        L.set("readErrors", Json(std::move(notes.list)));
    // Everything read, except the stack position: a layer inserted above
    // moves the others without changing them.
    L.set("fp", fingerprint(L));
    L.set("index", integer(index));
    return L;
}

// The open project's name and file path (empty when never saved): item ids
// are unique only inside one project, so SpatialAe checks this before reusing
// ids it read earlier.
Json projectIdentity()
{
    Json p(Json::Object{});
    AEGP_ProjectH project = nullptr;
    AE_CHECK(S().proj->AEGP_GetProjectByIndex(0, &project));
    A_char name[AEGP_MAX_PROJ_NAME_SIZE] = {};
    AE_CHECK(S().proj->AEGP_GetProjectName(project, name));
    AEGP_MemHandle path = nullptr;
    AE_CHECK(S().proj->AEGP_GetProjectPath(project, &path));
    p.set("name", std::string(name));
    p.set("path", takeString(path));
    return p;
}

Json compRecord(AEGP_ItemH item, AEGP_CompH comp, A_Time &currentTime)
{
    Json c(Json::Object{});
    A_long id = 0;
    AE_CHECK(S().items->AEGP_GetItemID(item, &id));
    c.set("id", integer(id));
    AEGP_MemHandle name = nullptr;
    AE_CHECK(S().items->AEGP_GetItemName(S().id, item, &name));
    c.set("name", takeString(name));
    A_long w = 0, h = 0;
    AE_CHECK(S().items->AEGP_GetItemDimensions(item, &w, &h));
    c.set("width", integer(w));
    c.set("height", integer(h));
    A_Ratio par{1, 1};
    AE_CHECK(S().items->AEGP_GetItemPixelAspectRatio(item, &par));
    c.set("pixelAspect", number(ratio(par)));
    A_FpLong fps = 0;
    AE_CHECK(S().comps->AEGP_GetCompFramerate(comp, &fps));
    c.set("frameRate", number(fps));
    A_Time frame{}, duration{}, displayStart{}, workStart{}, workDuration{};
    AE_CHECK(S().comps->AEGP_GetCompFrameDuration(comp, &frame));
    c.set("frameDuration", number(seconds(frame)));
    c.set("frameDurationExact", timeJson(frame));
    AE_CHECK(S().items->AEGP_GetItemDuration(item, &duration));
    c.set("duration", timeValue(duration));
    AE_CHECK(S().items->AEGP_GetItemCurrentTime(item, &currentTime));
    c.set("currentTime", timeValue(currentTime));
    c.set("currentTimeExact", timeJson(currentTime));
    if (S().comps->AEGP_GetCompDisplayStartTime(comp, &displayStart) == A_Err_NONE)
        c.set("displayStartTime", timeValue(displayStart));
    if (S().comps->AEGP_GetCompWorkAreaStart(comp, &workStart) == A_Err_NONE &&
        S().comps->AEGP_GetCompWorkAreaDuration(comp, &workDuration) == A_Err_NONE) {
        c.set("workAreaStart", timeValue(workStart));
        c.set("workAreaDuration", timeValue(workDuration));
    }
    AEGP_ColorVal bg = {};
    if (S().comps->AEGP_GetCompBGColor(comp, &bg) == A_Err_NONE)
        c.set("backgroundColor", color(bg));
    AEGP_CompFlags compFlags = 0;
    if (S().comps->AEGP_GetCompFlags(comp, &compFlags) == A_Err_NONE)
        c.set("flagBits", integer(compFlags));
    if (S().cameras) {
        A_FpLong distance = 0;
        if (S().cameras->AEGP_GetDefaultCameraDistanceToImagePlane(comp, &distance) == A_Err_NONE)
            c.set("defaultCameraDistance", number(distance));
    }
    A_long layers = 0;
    AE_CHECK(S().layers->AEGP_GetCompNumLayers(comp, &layers));
    c.set("layerCount", integer(layers));
    c.set("project", projectIdentity());
    c.set("fp", fingerprint(c));
    return c;
}

} // namespace

Json readComp(const Json &params)
{
    if (!params.isObject())
        throw ParamsError{"params must be an object"};
    std::int64_t compId = 0;
    if (params.contains("compId")) {
        const auto v = params["compId"].asInteger(0, std::numeric_limits<A_long>::max());
        if (!v)
            throw ParamsError{"compId must be an integer >= 0"};
        compId = *v;
    }
    std::int64_t start = 0;
    if (params.contains("startIndex")) {
        const auto v = params["startIndex"].asInteger(0, std::numeric_limits<A_long>::max());
        if (!v)
            throw ParamsError{"startIndex must be an integer >= 0"};
        start = *v;
    }
    std::vector<AEGP_LayerIDVal> ids;
    const bool someLayers = params.contains("layerIds");
    if (someLayers) {
        if (params.contains("startIndex"))
            throw ParamsError{"layerIds and startIndex cannot be combined"};
        if (!params["layerIds"].isArray() || params["layerIds"].asArray().size() > kMaxLayerIds)
            throw ParamsError{format("layerIds must be an array of at most %zu layer ids", kMaxLayerIds)};
        for (const Json &v : params["layerIds"].asArray()) {
            const auto id = v.asInteger(1, std::numeric_limits<A_long>::max());
            if (!id)
                throw ParamsError{"layerIds must hold layer ids (integers >= 1)"};
            for (const AEGP_LayerIDVal seen : ids)
                if (seen == static_cast<AEGP_LayerIDVal>(*id))
                    throw ParamsError{"layerIds names a layer twice"};
            ids.push_back(static_cast<AEGP_LayerIDVal>(*id));
        }
    }

    const auto began = std::chrono::steady_clock::now();
    QuietErrors quiet;
    AEGP_ItemH item = findComp(compId);
    AEGP_CompH comp = nullptr;
    AE_CHECK(S().comps->AEGP_GetCompFromItem(item, &comp));
    A_Time now{};
    Json compJson = compRecord(item, comp, now);
    const std::int64_t count = compJson["layerCount"].asInteger(0, std::numeric_limits<A_long>::max()).value_or(0);

    Json::Array layers;
    if (someLayers) {
        // Only the named layers, in stack order; ids AE no longer has are
        // listed in "missingIds". No pages: the list is short.
        std::vector<std::pair<A_long, AEGP_LayerIDVal>> found;
        Json::Array missing;
        for (const AEGP_LayerIDVal id : ids) {
            AEGP_LayerH layer = nullptr;
            A_long index = -1;
            if (S().layers->AEGP_GetLayerFromLayerID(comp, id, &layer) == A_Err_NONE && layer &&
                S().layers->AEGP_GetLayerIndex(layer, &index) == A_Err_NONE && index >= 0 && index < count)
                found.emplace_back(index, id);
            else
                missing.emplace_back(static_cast<std::int64_t>(id));
        }
        std::sort(found.begin(), found.end());
        for (const auto &[index, id] : found)
            layers.push_back(readLayer(comp, index, now));
        Json result(Json::Object{});
        result.set("comp", std::move(compJson));
        result.set("layers", Json(std::move(layers)));
        result.set("missingIds", Json(std::move(missing)));
        result.set("nextIndex", Json());
        result.set("readMs",
                   number(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count()));
        return result;
    }
    std::size_t bytes = 0;
    std::int64_t index = start;
    while (index < count) {
        Json layer = readLayer(comp, static_cast<A_long>(index), now);
        bytes += layer.dump().size();
        layers.push_back(std::move(layer));
        ++index;
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
        if (bytes >= kPageBudgetBytes || ms >= kPageBudgetMs)
            break;
    }

    Json result(Json::Object{});
    result.set("comp", std::move(compJson));
    result.set("startIndex", integer(start));
    result.set("layers", Json(std::move(layers)));
    result.set("nextIndex", index < count ? Json(index) : Json());
    result.set("readMs", number(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count()));
    return result;
}

Json compState(const Json &params)
{
    if (!params.isObject())
        throw ParamsError{"params must be an object"};
    std::int64_t compId = 0;
    if (params.contains("compId")) {
        const auto v = params["compId"].asInteger(0, std::numeric_limits<A_long>::max());
        if (!v)
            throw ParamsError{"compId must be an integer >= 0"};
        compId = *v;
    }
    const auto began = std::chrono::steady_clock::now();
    QuietErrors quiet;
    Json result(Json::Object{});
    A_long projects = 0;
    AE_CHECK(S().proj->AEGP_GetNumProjects(&projects));
    if (projects <= 0) {
        result.set("project", Json());
        result.set("activeCompId", Json());
        result.set("comp", Json());
        result.set("layers", Json(Json::Array{}));
        return result;
    }
    result.set("project", projectIdentity());

    AEGP_ItemH active = nullptr;
    AE_CHECK(S().items->AEGP_GetActiveItem(&active));
    AEGP_ItemType activeType = AEGP_ItemType_NONE;
    if (active)
        AE_CHECK(S().items->AEGP_GetItemType(active, &activeType));
    if (active && activeType == AEGP_ItemType_COMP) {
        A_long id = 0;
        AE_CHECK(S().items->AEGP_GetItemID(active, &id));
        result.set("activeCompId", integer(id));
    } else {
        result.set("activeCompId", Json());
    }

    AEGP_ItemH item = nullptr;
    try {
        item = findComp(compId);
    } catch (const NotFound &) {
        item = nullptr; // no active comp, or the comp is gone: "comp" is null
    }
    Json::Array layers;
    if (!item) {
        result.set("comp", Json());
    } else {
        AEGP_CompH comp = nullptr;
        AE_CHECK(S().comps->AEGP_GetCompFromItem(item, &comp));
        A_Time now{};
        const Json record = compRecord(item, comp, now);
        Json c(Json::Object{});
        c.set("id", record["id"]);
        c.set("name", record["name"]);
        c.set("fp", record["fp"]);
        c.set("layerCount", record["layerCount"]);
        result.set("comp", std::move(c));
        const std::int64_t count = record["layerCount"].asInteger(0, std::numeric_limits<A_long>::max()).value_or(0);
        for (std::int64_t i = 0; i < count; ++i) {
            const Json layer = readLayer(comp, static_cast<A_long>(i), now);
            Json entry(Json::Object{});
            entry.set("id", layer["id"]);
            entry.set("fp", layer["fp"]);
            layers.push_back(std::move(entry));
        }
    }
    result.set("layers", Json(std::move(layers)));
    result.set("readMs", number(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count()));
    return result;
}

} // namespace spatialae::bridge
