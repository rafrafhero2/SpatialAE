// The setup window: one borderless dark window drawn with Direct2D, so that
// the setup needs nothing but Windows.

#include "Window.h"

#include "Motion.h"
#include "Release.h"

#include <d2d1_1.h>
#include <d2d1effects.h>
#include <dwmapi.h>
#include <dwrite.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wincodec.h>
#include <windowsx.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace spatialae::setup {

namespace {

constexpr float kWidth = 600, kHeight = 640, kHero = 200;
constexpr UINT_PTR kCloseTimer = 1;
constexpr UINT kProgressMessage = WM_APP + 1, kFinishedMessage = WM_APP + 2, kReleaseMessage = WM_APP + 3;

// The app's colours (ui/qml/Theme/Theme.qml).
constexpr UINT32 kSurface = 0x1d1d1d, kSunken = 0x111318, kRaised = 0x303030, kHover = 0x3c3c3c, kText = 0xf0f0f0,
                 kSecondary = 0xb0b0b0, kDim = 0x8a8a8a, kAccent = 0x2d8ceb, kAccentHover = 0x4096f3,
                 kAccentPressed = 0x066ce7, kSuccess = 0x3fb97a, kWarning = 0xe0a63a, kError = 0xe5534b;

D2D1_COLOR_F color(UINT32 rgb, float alpha = 1.0f) { return D2D1::ColorF(rgb, alpha); }

D2D1_COLOR_F mix(D2D1_COLOR_F a, D2D1_COLOR_F b, float t)
{
    t = clamp01(t);
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}

enum Id { Minimize = 1, Close, Primary, Second, Help, Check, Remove };

struct Control
{
    Id id;
    D2D1_RECT_F at;
    std::wstring text;
};

// A control as it is seen right now, between where it was and where it goes.
struct Look
{
    Control control;
    Spring show, hover, press, focus;
    Spring scale{1, 1, 0};
    D2D1_POINT_2F light{};  // follows the pointer
    D2D1_POINT_2F ripple{}; // where it was clicked
    float rippleAge = 1;    // 1 = over
};

struct Finished
{
    Result result;
};

class Window
{
public:
    Window(HINSTANCE instance, WindowOptions options) : m_instance(instance), m_options(std::move(options)) {}

    int run();

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM w, LPARAM l);
    LRESULT handle(UINT message, WPARAM w, LPARAM l);

    void createDeviceIndependent();
    bool createTarget();
    void dropTarget();
    void paint();
    bool animate(float dt); // false when everything has come to rest
    void draw(float dt);
    void content();
    void setPage(Page page);
    void closeSoon();
    [[nodiscard]] ComPtr<ID2D1BitmapRenderTarget> layer(float width, float height);
    [[nodiscard]] ID2D1Bitmap *glow(float width, float height, UINT32 rgb);
    void glass(const Look &look, bool primary);
    void windowButton(const Look &look);
    void link(const Look &look);
    void text(const std::wstring &s, D2D1_RECT_F at, float size, UINT32 rgb, DWRITE_FONT_WEIGHT weight,
              DWRITE_TEXT_ALIGNMENT align, bool wrap = false);
    void hero();
    void statusCard();
    [[nodiscard]] std::vector<Control> controls() const;
    [[nodiscard]] Id hit(D2D1_POINT_2F p) const;
    [[nodiscard]] D2D1_POINT_2F point(LPARAM l) const;
    void press(Id id, D2D1_POINT_2F at);
    void activate(Id id);
    void start(bool uninstall);
    void checkRelease();
    void launch(const std::filesystem::path &program, const wchar_t *arguments = L"");
    void refresh() { InvalidateRect(m_window, nullptr, FALSE); }
    [[nodiscard]] ID2D1SolidColorBrush *brush(D2D1_COLOR_F c)
    {
        c.a *= m_alpha;
        m_brush->SetColor(c);
        return m_brush.Get();
    }

    HINSTANCE m_instance;
    WindowOptions m_options;
    HWND m_window = nullptr;
    float m_scale = 1;

    Page m_page = Page::Welcome;
    bool m_uninstalling = false;
    bool m_tip = false;
    int m_percent = 0;
    std::wstring m_doing, m_message, m_installed;
    std::vector<AfterEffects> m_hosts;
    Id m_hover{}, m_pressed{}, m_focus{};
    bool m_tracking = false;

    enum class Release { Asking, Current, Newer, Unknown } m_release = Release::Asking;
    std::wstring m_newer;
    std::thread m_worker, m_checker;
    std::mutex m_mutex; // m_doingNext
    std::wstring m_doingNext;

    ComPtr<ID2D1Factory> m_d2d;
    ComPtr<IDWriteFactory> m_dwrite;
    ComPtr<IWICFormatConverter> m_logoPixels;
    ComPtr<ID2D1HwndRenderTarget> m_target;
    ID2D1RenderTarget *m_canvas = nullptr; // m_target, or a layer being made
    ComPtr<ID2D1SolidColorBrush> m_brush;
    ComPtr<ID2D1Bitmap> m_logo;

    // Made once and then only moved, so that a frame costs almost nothing.
    ComPtr<ID2D1Bitmap> m_heroPicture;
    ComPtr<ID2D1Bitmap> m_leaving; // the page before, on its way out
    ComPtr<ID2D1Effect> m_leavingBlur;
    ComPtr<ID2D1RadialGradientBrush> m_light, m_ripple;
    std::map<std::tuple<int, int, UINT32>, ComPtr<ID2D1Bitmap>> m_glows;
    std::map<std::tuple<int, int, int, bool>, ComPtr<IDWriteTextFormat>> m_formats;

    std::map<Id, Look> m_looks;
    D2D1_POINT_2F m_cursor{};
    float m_enter = 0; // the page: 0 = arriving, 1 = there
    Spring m_bar, m_tipShow, m_status{1, 1, 0};
    float m_time = 0;
    LARGE_INTEGER m_last{};
    bool m_moving = false, m_closing = false;
    bool m_still = false; // Windows' "animation effects" are off
    float m_alpha = 1;
    D2D1_MATRIX_3X2_F m_base = D2D1::Matrix3x2F::Identity();
};

void Window::createDeviceIndependent()
{
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, m_d2d.GetAddressOf());
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                        reinterpret_cast<IUnknown **>(m_dwrite.GetAddressOf()));
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    const HRSRC resource = FindResourceW(m_instance, L"LOGO", MAKEINTRESOURCEW(10));
    if (!resource || FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))))
        return;
    auto *data = static_cast<BYTE *>(LockResource(LoadResource(m_instance, resource)));
    if (FAILED(wic->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(data, SizeofResource(m_instance, resource))) ||
        FAILED(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(wic->CreateFormatConverter(&m_logoPixels)) ||
        FAILED(m_logoPixels->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                        WICBitmapPaletteTypeCustom)))
        m_logoPixels.Reset();
}

bool Window::createTarget()
{
    if (m_target)
        return true;
    RECT r;
    GetClientRect(m_window, &r);
    if (!m_d2d || FAILED(m_d2d->CreateHwndRenderTarget(
                      D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), 96 * m_scale, 96 * m_scale),
                      D2D1::HwndRenderTargetProperties(m_window, D2D1::SizeU(r.right, r.bottom)), &m_target)))
        return false;
    m_target->CreateSolidColorBrush(color(kText), &m_brush);
    if (m_logoPixels)
        m_target->CreateBitmapFromWicBitmap(m_logoPixels.Get(), nullptr, &m_logo);
    m_canvas = m_target.Get();
    const auto gradient = [this](std::initializer_list<D2D1_GRADIENT_STOP> stops, ComPtr<ID2D1RadialGradientBrush> &brush) {
        ComPtr<ID2D1GradientStopCollection> collection;
        if (SUCCEEDED(m_target->CreateGradientStopCollection(stops.begin(), static_cast<UINT32>(stops.size()), &collection)))
            m_target->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties({}, {}, 1, 1), collection.Get(), &brush);
    };
    gradient({{0.0f, color(0xffffff, 1.0f)}, {0.35f, color(0xffffff, 0.55f)}, {0.7f, color(0xffffff, 0.14f)}, {1.0f, color(0xffffff, 0.0f)}},
             m_light);
    gradient({{0.0f, color(0xffffff, 0.55f)}, {0.7f, color(0xffffff, 0.9f)}, {1.0f, color(0xffffff, 0.0f)}}, m_ripple);
    return m_brush && m_light && m_ripple;
}

void Window::dropTarget()
{
    m_glows.clear();
    m_leavingBlur.Reset();
    m_leaving.Reset();
    m_heroPicture.Reset();
    m_light.Reset();
    m_ripple.Reset();
    m_logo.Reset();
    m_brush.Reset();
    m_canvas = nullptr;
    m_target.Reset();
}

// A transparent picture to draw into, kept on the graphics card.
ComPtr<ID2D1BitmapRenderTarget> Window::layer(float width, float height)
{
    ComPtr<ID2D1BitmapRenderTarget> out;
    const D2D1_SIZE_F size{width, height};
    const D2D1_SIZE_U pixels{static_cast<UINT32>(std::ceil(width * m_scale)), static_cast<UINT32>(std::ceil(height * m_scale))};
    const D2D1_PIXEL_FORMAT format = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
    m_target->CreateCompatibleRenderTarget(&size, &pixels, &format, D2D1_COMPATIBLE_RENDER_TARGET_OPTIONS_NONE, &out);
    return out;
}

constexpr float kGlowMargin = 48;

// The blurred light around a button.
ID2D1Bitmap *Window::glow(float width, float height, UINT32 rgb)
{
    ComPtr<ID2D1Bitmap> &cached = m_glows[{static_cast<int>(width), static_cast<int>(height), rgb}];
    if (cached)
        return cached.Get();
    const float w = width + 2 * kGlowMargin, h = height + 2 * kGlowMargin;
    const ComPtr<ID2D1BitmapRenderTarget> sharp = layer(w, h), soft = layer(w, h);
    if (!sharp || !soft)
        return nullptr;
    ComPtr<ID2D1SolidColorBrush> fill;
    sharp->CreateSolidColorBrush(color(rgb), &fill);
    sharp->BeginDraw();
    sharp->Clear(color(rgb, 0));
    sharp->FillRoundedRectangle({{kGlowMargin, kGlowMargin, kGlowMargin + width, kGlowMargin + height}, height / 2, height / 2},
                                fill.Get());
    sharp->EndDraw();
    ComPtr<ID2D1Bitmap> shape;
    ComPtr<ID2D1DeviceContext> context;
    ComPtr<ID2D1Effect> blur;
    if (FAILED(sharp->GetBitmap(&shape)) || FAILED(soft.As(&context)) ||
        FAILED(context->CreateEffect(CLSID_D2D1GaussianBlur, &blur)))
        return nullptr;
    blur->SetInput(0, shape.Get());
    blur->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, 14.0f);
    soft->BeginDraw();
    soft->Clear(color(rgb, 0));
    context->DrawImage(blur.Get());
    soft->EndDraw();
    soft->GetBitmap(&cached);
    return cached.Get();
}

void Window::text(const std::wstring &s, D2D1_RECT_F at, float size, UINT32 rgb, DWRITE_FONT_WEIGHT weight,
                  DWRITE_TEXT_ALIGNMENT align, bool wrap)
{
    ComPtr<IDWriteTextFormat> &format = m_formats[{static_cast<int>(size * 10), weight, align, wrap}];
    if (!format) {
        if (FAILED(m_dwrite->CreateTextFormat(L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                              DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &format)))
            return;
        format->SetTextAlignment(align);
        format->SetParagraphAlignment(wrap ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR : DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        format->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    m_canvas->DrawTextW(s.c_str(), static_cast<UINT32>(s.size()), format.Get(), at, brush(color(rgb)));
}

std::vector<Control> Window::controls() const
{
    const float mid = kWidth / 2;
    std::vector<Control> out{{Minimize, {kWidth - 92, 0, kWidth - 46, 36}, L"Minimize"},
                             {Close, {kWidth - 46, 0, kWidth, 36}, L"Close"}};
    const D2D1_RECT_F one{mid - 150, 316, mid + 150, 364}, two{mid - 150, 376, mid + 150, 418};
    switch (m_page) {
    case Page::Welcome:
        out.push_back({Primary, one, m_installed.empty() ? L"Install SpatialAe"
                                     : compareVersions(m_installed, thisVersion()) < 0
                                         ? L"Update to " + thisVersion() : L"Reinstall SpatialAe"});
        out.push_back({Help, two, L"How to open the plugin?"});
        break;
    case Page::Working:
        break;
    case Page::Done:
        if (m_hosts.empty()) {
            out.push_back({Second, one, L"Launch SpatialAe"});
        } else {
            out.push_back({Primary, {mid - 212, 316, mid - 6, 364}, L"Launch After Effects"});
            out.push_back({Second, {mid + 6, 316, mid + 212, 364}, L"Launch SpatialAe"});
        }
        out.push_back({Help, two, L"How to open the plugin?"});
        break;
    case Page::Failed:
        out.push_back({Primary, one, L"Try Again"});
        break;
    case Page::ConfirmUninstall:
        out.push_back({Primary, one, L"Uninstall SpatialAe"});
        out.push_back({Second, two, L"Cancel"});
        break;
    case Page::Uninstalled:
        out.push_back({Primary, one, L"Close"});
        break;
    }
    if (m_page == Page::Welcome || m_page == Page::Done) {
        if (m_release != Release::Asking)
            out.push_back({Check, {kWidth - 176, 505, kWidth - 56, 539}, m_release == Release::Newer && !m_installed.empty()
                                                                              ? L"Update" : L"Check again"});
        if (!m_installed.empty())
            out.push_back({Remove, {mid - 80, 588, mid + 80, 614}, L"Uninstall SpatialAe"});
    }
    return out;
}

void Window::hero()
{
    const D2D1_RECT_F area{0, 0, kWidth, kHero};
    if (m_heroPicture) {
        m_canvas->DrawBitmap(m_heroPicture.Get(), area);
        return;
    }
    const ComPtr<ID2D1BitmapRenderTarget> picture = layer(kWidth, kHero);
    if (!picture)
        return;
    m_canvas = picture.Get();
    m_canvas->BeginDraw();
    m_canvas->Clear(color(kSurface));
    m_canvas->FillRectangle(area, brush(color(kSunken)));
    // The logo itself, large and blurred, as the background's light.
    ComPtr<ID2D1DeviceContext> context;
    ComPtr<ID2D1Effect> blur;
    if (m_logo && SUCCEEDED(picture.As(&context)) && SUCCEEDED(context->CreateEffect(CLSID_D2D1GaussianBlur, &blur))) {
        const D2D1_SIZE_F size = m_logo->GetSize();
        blur->SetInput(0, m_logo.Get());
        blur->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, size.width / 9);
        m_canvas->PushAxisAlignedClip(area, D2D1_ANTIALIAS_MODE_ALIASED);
        for (const float x : {kWidth * 0.24f, kWidth * 0.76f}) {
            const float scale = 460 / size.width;
            m_canvas->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) *
                                   D2D1::Matrix3x2F::Translation(x - 230, kHero / 2 - 230));
            context->DrawImage(blur.Get());
        }
        m_canvas->SetTransform(D2D1::Matrix3x2F::Identity());
        m_canvas->FillRectangle(area, brush(color(kSunken, 0.68f)));
        m_canvas->PopAxisAlignedClip();
    }
    ComPtr<ID2D1GradientStopCollection> stops;
    ComPtr<ID2D1LinearGradientBrush> fade;
    const D2D1_GRADIENT_STOP fadeStops[]{{0.0f, color(kSurface, 0.0f)}, {1.0f, color(kSurface)}};
    if (SUCCEEDED(m_canvas->CreateGradientStopCollection(fadeStops, 2, &stops)) &&
        SUCCEEDED(m_canvas->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0, kHero - 90}, {0, kHero}),
                                                      stops.Get(), &fade)))
        m_canvas->FillRectangle({0, kHero - 90, kWidth, kHero}, fade.Get());
    if (m_logo)
        m_canvas->DrawBitmap(m_logo.Get(), D2D1_RECT_F{kWidth / 2 - 52, 34, kWidth / 2 + 52, 138}, 1.0f,
                             D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    text(L"SpatialAe", {0, 146, kWidth, 180}, 22, kText, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    m_canvas->EndDraw();
    picture->GetBitmap(&m_heroPicture);
    m_canvas = m_target.Get();
    m_canvas->DrawBitmap(m_heroPicture.Get(), area);
}

// A button: a blurred glow that rises behind it, a light under the pointer, a
// ripple from the click, and a body that gives way and springs back.
void Window::glass(const Look &look, bool primary)
{
    const D2D1_RECT_F at = look.control.at;
    const float width = at.right - at.left, height = at.bottom - at.top, radius = height / 2;
    const D2D1_ROUNDED_RECT shape{at, radius, radius};
    const float hover = clamp01(look.hover.value), pressed = clamp01(look.press.value), alpha = std::exchange(m_alpha, m_alpha * clamp01(look.show.value));
    const float scale = look.scale.value * (0.96f + 0.04f * clamp01(look.show.value));
    m_canvas->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale, {(at.left + at.right) / 2, (at.top + at.bottom) / 2}) * m_base);

    const float strength = primary ? 0.22f + 0.62f * hover - 0.30f * pressed : 0.20f * hover - 0.06f * pressed;
    if (strength > 0.003f)
        if (ID2D1Bitmap *light = glow(width, height, primary ? kAccent : 0xffffff)) {
            const float drop = primary ? 5.0f : 0.0f;
            m_canvas->DrawBitmap(light, D2D1_RECT_F{at.left - kGlowMargin, at.top - kGlowMargin + drop, at.right + kGlowMargin,
                                                    at.bottom + kGlowMargin + drop}, strength * m_alpha);
        }
    if (primary) {
        m_canvas->FillRoundedRectangle(shape, brush(mix(mix(color(kAccent), color(kAccentHover), hover), color(kAccentPressed), pressed * 0.8f)));
    } else {
        m_canvas->FillRoundedRectangle(shape, brush(color(kSurface)));
        m_canvas->FillRoundedRectangle(shape, brush(color(0xffffff, 0.05f + 0.06f * hover + 0.05f * pressed)));
    }
    if (hover > 0.003f) {
        m_light->SetCenter(look.light);
        m_light->SetRadiusX(width * 0.42f);
        m_light->SetRadiusY(width * 0.42f);
        m_light->SetOpacity((primary ? 0.26f : 0.15f) * hover * m_alpha);
        m_canvas->FillRoundedRectangle(shape, m_light.Get());
    }
    if (look.rippleAge < 1) {
        const float reach = std::max(look.ripple.x - at.left, at.right - look.ripple.x) + height;
        const float size = height * 0.3f + reach * easeOut(look.rippleAge);
        const float fade = 1 - look.rippleAge;
        m_ripple->SetCenter(look.ripple);
        m_ripple->SetRadiusX(size);
        m_ripple->SetRadiusY(size);
        m_ripple->SetOpacity(0.30f * fade * fade * m_alpha);
        m_canvas->FillRoundedRectangle(shape, m_ripple.Get());
    }
    const D2D1_ROUNDED_RECT edge{{at.left + 0.5f, at.top + 0.5f, at.right - 0.5f, at.bottom - 0.5f}, radius - 0.5f, radius - 0.5f};
    m_canvas->DrawRoundedRectangle(edge, brush(color(0xffffff, primary ? 0.10f + 0.16f * hover : 0.16f + 0.20f * hover)), 1.0f);
    if (look.focus.value > 0.003f) {
        const float gap = 3 + 5 * (1 - clamp01(look.focus.value)); // closes in on the button
        const D2D1_RECT_F ring{at.left - gap, at.top - gap, at.right + gap, at.bottom + gap};
        m_canvas->DrawRoundedRectangle({ring, radius + gap, radius + gap}, brush(color(kAccentHover, clamp01(look.focus.value))), 1.5f);
    }
    text(look.control.text, at, look.control.id == Check ? 13.0f : 15.0f, kText, DWRITE_FONT_WEIGHT_SEMI_BOLD,
         DWRITE_TEXT_ALIGNMENT_CENTER);
    m_canvas->SetTransform(m_base);
    m_alpha = alpha;
}

void Window::windowButton(const Look &look)
{
    const D2D1_RECT_F at = look.control.at;
    const bool close = look.control.id == Close, off = close && m_page == Page::Working;
    const float lit = off ? 0.0f : std::max(clamp01(look.hover.value), clamp01(look.focus.value));
    m_canvas->FillRectangle(at, brush(close ? color(kError, lit) : color(0xffffff, 0.12f * lit)));
    const float x = (at.left + at.right) / 2, y = (at.top + at.bottom) / 2;
    m_canvas->SetTransform(D2D1::Matrix3x2F::Scale(look.scale.value, look.scale.value, {x, y}));
    ID2D1SolidColorBrush *pen = brush(color(kText, off ? 0.3f : 0.75f + 0.25f * lit));
    if (close) {
        m_canvas->DrawLine({x - 5, y - 5}, {x + 5, y + 5}, pen, 1.2f);
        m_canvas->DrawLine({x - 5, y + 5}, {x + 5, y - 5}, pen, 1.2f);
    } else {
        m_canvas->DrawLine({x - 5, y}, {x + 5, y}, pen, 1.2f);
    }
    m_canvas->SetTransform(D2D1::Matrix3x2F::Identity());
}

void Window::link(const Look &look)
{
    const D2D1_RECT_F at = look.control.at;
    const float lit = std::max(clamp01(look.hover.value), clamp01(look.focus.value)), show = clamp01(look.show.value);
    const float alpha = std::exchange(m_alpha, m_alpha * show * (0.55f + 0.45f * lit));
    text(look.control.text, at, 13, kText, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);
    const float x = (at.left + at.right) / 2, half = ((at.right - at.left) / 2 - 22) * lit; // the line grows from the middle
    if (lit > 0.003f)
        m_canvas->DrawLine({x - half, at.bottom - 3}, {x + half, at.bottom - 3}, brush(color(kText, 0.7f)), 1.0f);
    m_alpha = alpha;
}

void Window::statusCard()
{
    const D2D1_RECT_F card{40, 490, kWidth - 40, 554};
    m_canvas->FillRoundedRectangle({card, 12, 12}, brush(color(kSunken)));
    m_canvas->DrawRoundedRectangle({card, 12, 12}, brush(color(kRaised)), 1.0f);
    std::wstring state;
    UINT32 dot = kDim;
    switch (m_release) {
    case Release::Asking: state = L"Checking for updates\u2026"; break;
    case Release::Current: state = L"Up to date"; dot = kSuccess; break;
    case Release::Newer:
        state = L"Version " + m_newer + (m_installed.empty() ? L" is out; SpatialAe offers it after installing" : L" is available");
        dot = kWarning;
        break;
    case Release::Unknown: state = L"Could not check for updates right now"; break;
    }
    if (m_release == Release::Asking) { // a quiet pulse while it asks
        const float beat = m_still ? 0.5f : 0.5f + 0.5f * std::sin(m_time * 5.0f);
        m_canvas->FillEllipse({{66, 522}, 5 + 4 * beat, 5 + 4 * beat}, brush(color(kAccent, 0.25f * (1 - beat))));
        m_canvas->FillEllipse({{66, 522}, 5, 5}, brush(mix(color(kDim), color(kAccent), 0.4f + 0.6f * beat)));
    } else {
        m_canvas->FillEllipse({{66, 522}, 9, 9}, brush(color(dot, 0.18f)));
        m_canvas->FillEllipse({{66, 522}, 5, 5}, brush(color(dot)));
    }
    const float all = std::exchange(m_alpha, m_alpha * clamp01(m_status.value));
    text(state, {86, 498, kWidth - 180, 524}, 14, kText, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    m_alpha = all;
    text((m_installed.empty() ? L"This setup: version " + thisVersion()
                              : L"Installed: version " + m_installed) + L"  \u00b7  GPL-3.0",
         {86, 522, kWidth - 180, 546}, 12, kDim, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
}

// Everything below the banner: what changes with the page.
void Window::content()
{
    std::wstring title, subtitle;
    switch (m_page) {
    case Page::Welcome:
        title = m_installed.empty() ? L"Welcome to SpatialAe" : L"SpatialAe is installed";
        subtitle = m_hosts.empty() ? L"After Effects 2024 or later was not found on this computer. SpatialAe can be installed, but needs it to work."
                                   : L"A real 3D workspace for After Effects. This installs the app, the plug-in and the panel for " +
                                         m_hosts.back().name + (m_hosts.size() > 1 ? L" and your other versions." : L".");
        break;
    case Page::Working:
        title = m_uninstalling ? L"Uninstalling\u2026" : m_options.update ? L"Updating SpatialAe\u2026" : L"Installing\u2026";
        subtitle = m_doing;
        break;
    case Page::Done:
        title = L"SpatialAe is ready";
        subtitle = m_message;
        break;
    case Page::Failed:
        title = m_uninstalling ? L"Not uninstalled" : L"Not installed";
        subtitle = m_message;
        break;
    case Page::ConfirmUninstall:
        title = L"Uninstall SpatialAe?";
        subtitle = L"This removes the app, the After Effects plug-in and the panel. Your camera rigs, shortcuts and settings are kept.";
        break;
    case Page::Uninstalled:
        title = L"SpatialAe was uninstalled";
        subtitle = m_message;
        break;
    }
    text(title, {30, 206, kWidth - 30, 246}, 27, m_page == Page::Failed ? kError : kText, DWRITE_FONT_WEIGHT_SEMI_BOLD,
         DWRITE_TEXT_ALIGNMENT_CENTER);
    text(subtitle, {70, 254, kWidth - 70, 312}, 14, kSecondary, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER, true);

    if (m_page == Page::Working) {
        const D2D1_RECT_F bar{kWidth / 2 - 150, 336, kWidth / 2 + 150, 344};
        m_canvas->FillRoundedRectangle({bar, 4, 4}, brush(color(kRaised)));
        const float width = std::max(8.0f, 300.0f * clamp01(m_bar.value));
        m_canvas->FillRoundedRectangle({{bar.left, bar.top, bar.left + width, bar.bottom}, 4, 4}, brush(color(kAccent)));
        if (!m_still) { // a light runs along it: still working, also when a step takes long
            const float x = bar.left - 60 + 420 * std::fmod(m_time * 0.75f, 1.0f);
            m_canvas->PushAxisAlignedClip({bar.left, bar.top, bar.left + width, bar.bottom}, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            m_light->SetCenter({x, 340});
            m_light->SetRadiusX(60);
            m_light->SetRadiusY(60);
            m_light->SetOpacity(0.55f * m_alpha);
            m_canvas->FillRoundedRectangle({{bar.left, bar.top, bar.left + width, bar.bottom}, 4, 4}, m_light.Get());
            m_canvas->PopAxisAlignedClip();
        }
        text(std::to_wstring(std::lround(100 * clamp01(m_bar.value))) + L" %", {bar.left, 350, bar.right, 372}, 13, kDim, DWRITE_FONT_WEIGHT_NORMAL,
             DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    if (const float show = clamp01(m_tipShow.value); show > 0.003f && (m_page == Page::Welcome || m_page == Page::Done)) {
        const float alpha = std::exchange(m_alpha, m_alpha * show), rise = 10 * (1 - m_tipShow.value);
        text(L"In After Effects:  Window  \u2192  Extensions  \u2192  SpatialAe", {30, 428 - rise, kWidth - 30, 456 - rise}, 14,
             kAccentHover, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
        m_alpha = alpha;
    }
    if (m_page == Page::Welcome || m_page == Page::Done)
        statusCard();

    for (const auto &[id, look] : m_looks) {
        if (id == Remove)
            link(look);
        else if (id != Minimize && id != Close)
            glass(look, id == Primary || (id == Second && m_page == Page::Done));
    }
}

// The next page comes in while a picture of this one blurs away.
void Window::setPage(Page page)
{
    if (!m_still && createTarget()) {
        if (const ComPtr<ID2D1BitmapRenderTarget> picture = layer(kWidth, kHeight)) {
            m_canvas = picture.Get();
            m_canvas->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
            m_canvas->BeginDraw();
            m_canvas->Clear(color(kSurface, 0));
            m_base = D2D1::Matrix3x2F::Identity();
            m_alpha = 1;
            content();
            m_canvas->EndDraw();
            m_canvas = m_target.Get();
            ComPtr<ID2D1DeviceContext> context;
            m_leaving.Reset();
            if (SUCCEEDED(picture->GetBitmap(&m_leaving)) && SUCCEEDED(m_target.As(&context)) &&
                (m_leavingBlur || SUCCEEDED(context->CreateEffect(CLSID_D2D1GaussianBlur, &m_leavingBlur))))
                m_leavingBlur->SetInput(0, m_leaving.Get());
        }
    }
    m_page = page;
    m_enter = 0;
    m_focus = {};
    std::erase_if(m_looks, [](const auto &l) { return l.first != Minimize && l.first != Close; });
    refresh();
}

bool Window::animate(float dt)
{
    bool moving = false;
    const auto step = [&](Spring &s, float target, float stiffness, float damping) {
        s.target = target;
        if (m_still)
            s.snap();
        else
            s.step(dt, stiffness, damping);
        moving = moving || !s.still();
    };
    m_time += dt;
    m_enter = m_still ? 1.0f : std::min(1.0f, m_enter + dt / 0.42f);
    moving = m_enter < 1;
    if (m_enter >= 1)
        m_leaving.Reset();

    const std::vector<Control> now = controls();
    for (const Control &c : now) {
        const auto [at, fresh] = m_looks.try_emplace(c.id);
        at->second.control = c;
        if (fresh && m_enter < 0.5f) // it comes in with its page
            at->second.show = {1, 1, 0};
    }
    for (auto at = m_looks.begin(); at != m_looks.end();) {
        Look &l = at->second;
        const Id id = at->first;
        const bool there = std::any_of(now.begin(), now.end(), [id](const Control &c) { return c.id == id; });
        const bool hover = there && m_hover == id, pressed = hover && m_pressed == id;
        if (hover && l.hover.value < 0.02f)
            l.light = m_cursor; // it starts where the pointer comes in
        step(l.show, there ? 1.0f : 0.0f, 260, 32);
        step(l.hover, hover ? 1.0f : 0.0f, hover ? 210.0f : 110.0f, hover ? 29.0f : 21.0f); // quick to come, slow to go
        step(l.press, pressed ? 1.0f : 0.0f, 700, 53);
        step(l.focus, m_focus == id ? 1.0f : 0.0f, 420, 34);
        const float width = l.control.at.right - l.control.at.left; // the same few pixels on every button
        step(l.scale, 1 + (hover ? 7 / width : 0.0f) - (pressed ? 17 / width : 0.0f), 520, 25);
        if (l.hover.value > 0.003f) {
            const float follow = 1 - std::exp(-dt * 18);
            const D2D1_POINT_2F to = hover ? m_cursor : l.light;
            moving = moving || std::abs(to.x - l.light.x) + std::abs(to.y - l.light.y) > 0.3f;
            l.light = {l.light.x + (to.x - l.light.x) * follow, l.light.y + (to.y - l.light.y) * follow};
        }
        l.rippleAge = m_still ? 1.0f : std::min(1.0f, l.rippleAge + dt / 0.65f);
        moving = moving || l.rippleAge < 1;
        at = !there && l.show.value < 0.01f ? m_looks.erase(at) : std::next(at);
    }
    step(m_tipShow, m_tip ? 1.0f : 0.0f, 300, 26);
    step(m_status, 1, 160, 25);
    step(m_bar, static_cast<float>(m_percent) / 100, 60, 15.5f);
    const bool asking = m_release == Release::Asking && (m_page == Page::Welcome || m_page == Page::Done);
    return moving || (!m_still && (m_page == Page::Working || asking));
}

void Window::draw(float dt)
{
    m_moving = animate(dt);
    m_canvas = m_target.Get();
    m_alpha = 1;
    m_target->BeginDraw();
    m_target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE); // even while it moves
    m_target->SetTransform(D2D1::Matrix3x2F::Identity());
    m_target->Clear(color(kSurface));
    hero();

    ComPtr<ID2D1DeviceContext> context;
    if (const float gone = easeOut(m_enter / 0.6f); m_leaving && m_leavingBlur && gone < 1 && SUCCEEDED(m_target.As(&context))) {
        m_leavingBlur->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, 0.01f + 9 * gone);
        m_target->SetTransform(D2D1::Matrix3x2F::Translation(0, -10 * gone));
        m_target->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                                  D2D1::Matrix3x2F::Identity(), 1 - gone), nullptr);
        context->DrawImage(m_leavingBlur.Get());
        m_target->PopLayer();
    }
    const float come = easeOut((m_enter - 0.12f) / 0.88f);
    m_base = D2D1::Matrix3x2F::Translation(0, 16 * (1 - come));
    m_alpha = come;
    m_target->SetTransform(m_base);
    content();
    m_alpha = 1;
    m_base = D2D1::Matrix3x2F::Identity();
    m_target->SetTransform(m_base);

    for (const Id id : {Minimize, Close})
        if (const auto look = m_looks.find(id); look != m_looks.end())
            windowButton(look->second);
    m_target->DrawRectangle({0.5f, 0.5f, kWidth - 0.5f, kHeight - 0.5f}, brush(color(0xffffff, 0.08f)), 1.0f);
}

void Window::paint()
{
    if (!createTarget())
        return;
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    // After a rest the first step is a small one.
    const float passed = static_cast<float>(static_cast<double>(now.QuadPart - m_last.QuadPart) / static_cast<double>(frequency.QuadPart));
    m_last = now;
    draw(m_moving ? std::min(passed, 0.05f) : 1.0f / 240);
    const HRESULT shown = m_target->EndDraw(); // waits for the screen, so frames come at its own rate
    if (shown == D2DERR_RECREATE_TARGET)
        dropTarget();
    else if (m_target->CheckWindowState() & D2D1_WINDOW_STATE_OCCLUDED)
        Sleep(15); // nobody sees it and nothing waits
    if (m_moving || shown == D2DERR_RECREATE_TARGET)
        refresh();
}

D2D1_POINT_2F Window::point(LPARAM l) const
{
    return {static_cast<float>(GET_X_LPARAM(l)) / m_scale, static_cast<float>(GET_Y_LPARAM(l)) / m_scale};
}

Id Window::hit(D2D1_POINT_2F p) const
{
    for (const Control &c : controls())
        if (p.x >= c.at.left && p.x < c.at.right && p.y >= c.at.top && p.y < c.at.bottom)
            return c.id;
    return {};
}

// As the user, not as administrator, also when the setup itself was started
// as one: Explorer starts it then.
void Window::launch(const std::filesystem::path &program, const wchar_t *arguments)
{
    if (IsUserAnAdmin() && !*arguments)
        ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"\"" + program.wstring() + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
    else
        ShellExecuteW(nullptr, L"open", program.c_str(), arguments, program.parent_path().c_str(), SW_SHOWNORMAL);
}

void Window::start(bool uninstall)
{
    if (m_worker.joinable())
        m_worker.join();
    setPage(Page::Working);
    m_uninstalling = uninstall;
    m_percent = 0;
    m_bar = {};
    m_doing = L"Windows may ask for permission.";
    refresh();
    m_worker = std::thread([this, uninstall] {
        if (m_options.waitFor != 0) { // SpatialAe is closing
            if (const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, m_options.waitFor)) {
                WaitForSingleObject(process, 30000);
                CloseHandle(process);
            }
            m_options.waitFor = 0;
        }
        auto finished = std::make_unique<Finished>();
        finished->result = m_options.run(uninstall, [this](int percent, const std::wstring &what) {
            {
                const std::lock_guard lock(m_mutex);
                m_doingNext = what;
            }
            PostMessageW(m_window, kProgressMessage, static_cast<WPARAM>(percent), 0);
        });
        if (PostMessageW(m_window, kFinishedMessage, 0, reinterpret_cast<LPARAM>(finished.get())))
            finished.release();
    });
}

void Window::checkRelease()
{
    if (m_checker.joinable())
        m_checker.join();
    m_release = Release::Asking;
    m_status.value = 0;
    refresh();
    m_checker = std::thread([this] {
        auto answer = std::make_unique<ReleaseCheck>(checkLatestRelease());
        if (PostMessageW(m_window, kReleaseMessage, 0, reinterpret_cast<LPARAM>(answer.get())))
            answer.release();
    });
}

// Leaves the click time to be seen.
void Window::closeSoon()
{
    m_closing = true;
    SetTimer(m_window, kCloseTimer, m_still ? 1 : 260, nullptr);
}

void Window::press(Id id, D2D1_POINT_2F at)
{
    if (const auto look = m_looks.find(id); look != m_looks.end()) {
        look->second.ripple = at;
        look->second.rippleAge = 0;
    }
}

void Window::activate(Id id)
{
    if (m_closing)
        return;
    switch (id) {
    case Minimize:
        ShowWindow(m_window, SW_MINIMIZE);
        break;
    case Close:
        SendMessageW(m_window, WM_CLOSE, 0, 0);
        break;
    case Primary:
        if (m_page == Page::Done) {
            launch(m_hosts.back().support / L"AfterFX.exe");
            closeSoon();
        } else if (m_page == Page::Uninstalled) {
            closeSoon();
        } else {
            start(m_page == Page::ConfirmUninstall || (m_page == Page::Failed && m_uninstalling));
        }
        break;
    case Second:
        if (m_page == Page::ConfirmUninstall) {
            if (m_options.hasPayload && !m_options.uninstall)
                setPage(Page::Welcome);
            else
                closeSoon();
        } else {
            launch(m_options.layout.executable());
            closeSoon();
        }
        break;
    case Help:
        m_tip = !m_tip;
        break;
    case Check:
        if (m_release == Release::Newer && !m_installed.empty()) { // SpatialAe downloads it itself
            launch(m_options.layout.executable(), L"--check-for-updates");
            closeSoon();
        } else {
            checkRelease();
        }
        break;
    case Remove:
        setPage(Page::ConfirmUninstall);
        break;
    }
    if (IsWindow(m_window))
        refresh();
}

LRESULT Window::handle(UINT message, WPARAM w, LPARAM l)
{
    switch (message) {
    case WM_PAINT:
        ValidateRect(m_window, nullptr); // first: a frame asks for the next one
        paint();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_NCCALCSIZE:
        if (w)
            return 0; // no frame of Windows' own
        break;
    case WM_NCHITTEST: { // the banner moves the window
        POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        ScreenToClient(m_window, &p);
        const D2D1_POINT_2F at{static_cast<float>(p.x) / m_scale, static_cast<float>(p.y) / m_scale};
        return at.y < kHero && hit(at) == Id{} ? HTCAPTION : HTCLIENT;
    }
    case WM_NCLBUTTONDBLCLK:
        return 0; // no maximizing
    case WM_DPICHANGED: {
        m_scale = static_cast<float>(HIWORD(w)) / 96.0f;
        const auto *r = reinterpret_cast<const RECT *>(l);
        dropTarget();
        SetWindowPos(m_window, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        refresh();
        return 0;
    }
    case WM_SIZE:
        if (m_target)
            m_target->Resize(D2D1::SizeU(LOWORD(l), HIWORD(l)));
        return 0;
    case WM_NCMOUSEMOVE:
    case WM_MOUSELEAVE:
        m_tracking = m_tracking && message != WM_MOUSELEAVE;
        if (m_hover != Id{}) {
            m_hover = {};
            refresh();
        }
        break;
    case WM_MOUSEMOVE: {
        if (!m_tracking) {
            TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, m_window, 0};
            m_tracking = TrackMouseEvent(&t);
        }
        const D2D1_POINT_2F at = point(l);
        const bool moved = at.x != m_cursor.x || at.y != m_cursor.y; // Windows also reports a pointer at rest
        m_cursor = at;
        const Id now = hit(at);
        if (now != m_hover || (moved && now != Id{})) {
            m_hover = now;
            refresh();
        }
        SetCursor(LoadCursorW(nullptr, now > Close ? IDC_HAND : IDC_ARROW));
        return 0;
    }
    case WM_LBUTTONDOWN:
        m_focus = {};
        m_pressed = hit(point(l));
        press(m_pressed, point(l));
        SetCapture(m_window);
        refresh();
        return 0;
    case WM_LBUTTONUP: {
        ReleaseCapture();
        const Id released = hit(point(l));
        const Id pressed = std::exchange(m_pressed, Id{});
        refresh();
        if (released == pressed && released != Id{})
            activate(released);
        return 0;
    }
    case WM_KEYDOWN: {
        const std::vector<Control> all = controls();
        if (w == VK_TAB) {
            // From the first button on; the window's own two come last.
            auto at = std::find_if(all.begin(), all.end(), [this](const Control &c) { return c.id == m_focus; });
            const std::size_t n = all.size();
            const std::size_t now = at == all.end() ? (n > 2 ? 1 : n - 1) : static_cast<std::size_t>(at - all.begin());
            m_focus = all[GetKeyState(VK_SHIFT) < 0 ? (now + n - 1) % n : (now + 1) % n].id;
            refresh();
        } else if (w == VK_ESCAPE) {
            SendMessageW(m_window, WM_CLOSE, 0, 0);
        } else if ((w == VK_RETURN || w == VK_SPACE) && !(l & (1 << 30))) {
            if (m_focus != Id{}) {
                if (const auto look = m_looks.find(m_focus); look != m_looks.end()) {
                    const D2D1_RECT_F b = look->second.control.at;
                    press(m_focus, {(b.left + b.right) / 2, (b.top + b.bottom) / 2});
                    look->second.scale.velocity = -1.2f;
                }
                activate(m_focus);
            }
            else if (w == VK_RETURN && m_page == Page::Welcome)
                activate(Primary);
        }
        return 0;
    }
    case kProgressMessage: {
        m_percent = static_cast<int>(w);
        const std::lock_guard lock(m_mutex);
        m_doing = m_doingNext;
        refresh();
        return 0;
    }
    case kFinishedMessage: {
        const std::unique_ptr<Finished> f(reinterpret_cast<Finished *>(l));
        m_percent = f->result.ok ? 100 : m_percent;
        setPage(!f->result.ok ? Page::Failed : m_uninstalling ? Page::Uninstalled : Page::Done);
        m_message = f->result.message;
        m_installed = installedVersion(m_options.layout);
        m_hosts = findAfterEffects(m_options.layout);
        if (m_page == Page::Done) {
            allowUnsignedPanel(m_options.layout);
            if (m_options.update) { // back to where the user was
                launch(m_options.layout.executable());
                DestroyWindow(m_window);
                return 0;
            }
        }
        refresh();
        return 0;
    }
    case kReleaseMessage: {
        const std::unique_ptr<ReleaseCheck> r(reinterpret_cast<ReleaseCheck *>(l));
        m_status.value = 0;
        m_newer = r->newer;
        m_release = !r->reached ? Release::Unknown : r->newer.empty() ? Release::Current : Release::Newer;
        refresh();
        return 0;
    }
    case WM_TIMER:
        if (w == kCloseTimer) {
            KillTimer(m_window, kCloseTimer);
            DestroyWindow(m_window);
        }
        return 0;
    case WM_CLOSE:
        if (m_page != Page::Working) // files are being written
            DestroyWindow(m_window);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(m_window, message, w, l);
}

LRESULT CALLBACK Window::proc(HWND window, UINT message, WPARAM w, LPARAM l)
{
    if (message == WM_NCCREATE) {
        auto *self = static_cast<Window *>(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams);
        self->m_window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto *self = reinterpret_cast<Window *>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->handle(message, w, l) : DefWindowProcW(window, message, w, l);
}

int Window::run()
{
    createDeviceIndependent();
    BOOL animations = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
    m_still = !animations;
    m_hosts = findAfterEffects(m_options.layout);
    m_installed = installedVersion(m_options.layout);
    if (m_options.uninstall || !m_options.hasPayload)
        m_page = Page::ConfirmUninstall;

    WNDCLASSEXW c{};
    c.cbSize = sizeof(c);
    c.style = CS_HREDRAW | CS_VREDRAW | CS_DROPSHADOW;
    c.lpfnWndProc = proc;
    c.hInstance = m_instance;
    c.hIcon = LoadIconW(m_instance, L"IDI_ICON1");
    c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    c.lpszClassName = L"SpatialAeSetup";
    RegisterClassExW(&c);

    m_scale = static_cast<float>(GetDpiForSystem()) / 96.0f;
    RECT area;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    // Smaller on a small screen rather than cut off.
    m_scale = std::min(m_scale, static_cast<float>(area.bottom - area.top) / (kHeight + 10));
    const int width = static_cast<int>(kWidth * m_scale), height = static_cast<int>(kHeight * m_scale);
    if (!CreateWindowExW(WS_EX_APPWINDOW, c.lpszClassName, m_options.uninstall ? L"Uninstall SpatialAe" : L"SpatialAe Setup",
                         WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU, area.left + (area.right - area.left - width) / 2,
                         area.top + (area.bottom - area.top - height) / 2, width, height, nullptr, nullptr, m_instance, this))
        return 1;
    const DWORD round = 2; // DWMWCP_ROUND, on Windows 11
    DwmSetWindowAttribute(m_window, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &round, sizeof(round));
    ShowWindow(m_window, SW_SHOWNORMAL);
    SetForegroundWindow(m_window);
    if (m_options.update)
        start(false);
    else if (m_page == Page::Welcome)
        checkRelease();

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (m_worker.joinable())
        m_worker.join();
    if (m_checker.joinable())
        m_checker.join();
    return m_page == Page::Failed ? 1 : 0;
}

} // namespace

int runWindow(HINSTANCE instance, WindowOptions options)
{
    Window window(instance, std::move(options));
    return window.run();
}

} // namespace spatialae::setup
