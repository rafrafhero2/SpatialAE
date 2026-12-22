// The setup window: one borderless dark window drawn with Direct2D, so that
// the setup needs nothing but Windows.

#include "Window.h"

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
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace spatialae::setup {

namespace {

constexpr float kWidth = 600, kHeight = 640, kHero = 200;
constexpr UINT kProgressMessage = WM_APP + 1, kFinishedMessage = WM_APP + 2, kReleaseMessage = WM_APP + 3;

// The app's colours (ui/qml/Theme/Theme.qml).
constexpr UINT32 kSurface = 0x1d1d1d, kSunken = 0x111318, kRaised = 0x303030, kHover = 0x3c3c3c, kText = 0xf0f0f0,
                 kSecondary = 0xb0b0b0, kDim = 0x8a8a8a, kAccent = 0x2d8ceb, kAccentHover = 0x4096f3,
                 kAccentPressed = 0x066ce7, kSuccess = 0x3fb97a, kWarning = 0xe0a63a, kError = 0xe5534b;

D2D1_COLOR_F color(UINT32 rgb, float alpha = 1.0f) { return D2D1::ColorF(rgb, alpha); }

enum Id { Minimize = 1, Close, Primary, Second, Help, Check, Remove };

struct Control
{
    Id id;
    D2D1_RECT_F at;
    std::wstring text;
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
    void paint();
    void text(const std::wstring &s, D2D1_RECT_F at, float size, UINT32 rgb, DWRITE_FONT_WEIGHT weight,
              DWRITE_TEXT_ALIGNMENT align, bool wrap = false);
    void pill(const Control &c, bool primary);
    void hero();
    void statusCard();
    [[nodiscard]] std::vector<Control> controls() const;
    [[nodiscard]] Id hit(D2D1_POINT_2F p) const;
    [[nodiscard]] D2D1_POINT_2F point(LPARAM l) const;
    void activate(Id id);
    void start(bool uninstall);
    void checkRelease();
    void launch(const std::filesystem::path &program, const wchar_t *arguments = L"");
    void refresh() { InvalidateRect(m_window, nullptr, FALSE); }
    [[nodiscard]] ID2D1SolidColorBrush *brush(D2D1_COLOR_F c)
    {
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
    ComPtr<ID2D1SolidColorBrush> m_brush;
    ComPtr<ID2D1Bitmap> m_logo;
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
    return m_brush != nullptr;
}

void Window::text(const std::wstring &s, D2D1_RECT_F at, float size, UINT32 rgb, DWRITE_FONT_WEIGHT weight,
                  DWRITE_TEXT_ALIGNMENT align, bool wrap)
{
    ComPtr<IDWriteTextFormat> format;
    if (FAILED(m_dwrite->CreateTextFormat(L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                          size, L"en-us", &format)))
        return;
    format->SetTextAlignment(align);
    format->SetParagraphAlignment(wrap ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR : DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    format->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    m_target->DrawTextW(s.c_str(), static_cast<UINT32>(s.size()), format.Get(), at, brush(color(rgb)));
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
    m_target->FillRectangle(area, brush(color(kSunken)));
    // The logo itself, large and blurred, as the background's light.
    ComPtr<ID2D1DeviceContext> context;
    ComPtr<ID2D1Effect> blur;
    if (m_logo && SUCCEEDED(m_target.As(&context)) && SUCCEEDED(context->CreateEffect(CLSID_D2D1GaussianBlur, &blur))) {
        const D2D1_SIZE_F size = m_logo->GetSize();
        blur->SetInput(0, m_logo.Get());
        blur->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, size.width / 9);
        m_target->PushAxisAlignedClip(area, D2D1_ANTIALIAS_MODE_ALIASED);
        for (const float x : {kWidth * 0.24f, kWidth * 0.76f}) {
            const float scale = 460 / size.width;
            m_target->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) *
                                   D2D1::Matrix3x2F::Translation(x - 230, kHero / 2 - 230));
            context->DrawImage(blur.Get());
        }
        m_target->SetTransform(D2D1::Matrix3x2F::Identity());
        m_target->FillRectangle(area, brush(color(kSunken, 0.68f)));
        m_target->PopAxisAlignedClip();
    }
    ComPtr<ID2D1GradientStopCollection> stops;
    ComPtr<ID2D1LinearGradientBrush> fade;
    const D2D1_GRADIENT_STOP fadeStops[]{{0.0f, color(kSurface, 0.0f)}, {1.0f, color(kSurface)}};
    if (SUCCEEDED(m_target->CreateGradientStopCollection(fadeStops, 2, &stops)) &&
        SUCCEEDED(m_target->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0, kHero - 90}, {0, kHero}),
                                                      stops.Get(), &fade)))
        m_target->FillRectangle({0, kHero - 90, kWidth, kHero}, fade.Get());
    if (m_logo)
        m_target->DrawBitmap(m_logo.Get(), D2D1_RECT_F{kWidth / 2 - 52, 34, kWidth / 2 + 52, 138}, 1.0f,
                             D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    text(L"SpatialAe", {0, 146, kWidth, 180}, 22, kText, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
}

void Window::pill(const Control &c, bool primary)
{
    const float radius = (c.at.bottom - c.at.top) / 2;
    const D2D1_ROUNDED_RECT shape{c.at, radius, radius};
    const bool hover = m_hover == c.id, pressed = m_pressed == c.id && hover;
    if (primary) {
        m_target->FillRoundedRectangle(shape, brush(color(pressed ? kAccentPressed : hover ? kAccentHover : kAccent)));
    } else {
        m_target->FillRoundedRectangle(shape, brush(color(0xffffff, pressed ? 0.14f : hover ? 0.10f : 0.05f)));
        m_target->DrawRoundedRectangle(shape, brush(color(0xffffff, 0.18f)), 1.0f);
    }
    if (m_focus == c.id) {
        const D2D1_RECT_F ring{c.at.left - 3, c.at.top - 3, c.at.right + 3, c.at.bottom + 3};
        m_target->DrawRoundedRectangle({ring, radius + 3, radius + 3}, brush(color(kAccentHover)), 1.5f);
    }
    text(c.text, c.at, c.id == Check ? 13.0f : 15.0f, kText, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
}

void Window::statusCard()
{
    const D2D1_RECT_F card{40, 490, kWidth - 40, 554};
    m_target->FillRoundedRectangle({card, 12, 12}, brush(color(kSunken)));
    m_target->DrawRoundedRectangle({card, 12, 12}, brush(color(kRaised)), 1.0f);
    std::wstring state;
    UINT32 dot = kDim;
    switch (m_release) {
    case Release::Asking: state = L"Checking for updates\u2026"; break;
    case Release::Current: state = L"Up to date"; dot = kSuccess; break;
    case Release::Newer:
        state = L"Version " + m_newer + (m_installed.empty() ? L" is out; SpatialAe offers it after installing" : L" is available");
        dot = kWarning;
        break;
    case Release::Unknown: state = L"GitHub could not be reached"; break;
    }
    m_target->FillEllipse({{66, 522}, 5, 5}, brush(color(dot)));
    text(state, {86, 498, kWidth - 180, 524}, 14, kText, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    text((m_installed.empty() ? L"This setup: version " + thisVersion()
                              : L"Installed: version " + m_installed) + L"  \u00b7  GPL-3.0",
         {86, 522, kWidth - 180, 546}, 12, kDim, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
}

void Window::paint()
{
    if (!createTarget())
        return;
    m_target->BeginDraw();
    m_target->Clear(color(kSurface));
    hero();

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
        m_target->FillRoundedRectangle({bar, 4, 4}, brush(color(kRaised)));
        const float width = std::max(8.0f, 300.0f * static_cast<float>(m_percent) / 100.0f);
        m_target->FillRoundedRectangle({{bar.left, bar.top, bar.left + width, bar.bottom}, 4, 4}, brush(color(kAccent)));
        text(std::to_wstring(m_percent) + L" %", {bar.left, 350, bar.right, 372}, 13, kDim, DWRITE_FONT_WEIGHT_NORMAL,
             DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    if (m_tip && (m_page == Page::Welcome || m_page == Page::Done))
        text(L"In After Effects:  Window  \u2192  Extensions  \u2192  SpatialAe", {30, 428, kWidth - 30, 456}, 14, kAccentHover,
             DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    if (m_page == Page::Welcome || m_page == Page::Done)
        statusCard();

    for (const Control &c : controls()) {
        const bool hover = m_hover == c.id;
        const float x = (c.at.left + c.at.right) / 2, y = (c.at.top + c.at.bottom) / 2;
        if (c.id == Minimize || c.id == Close) {
            const bool off = c.id == Close && m_page == Page::Working;
            if ((hover || m_focus == c.id) && !off)
                m_target->FillRectangle(c.at, brush(c.id == Close ? color(kError) : color(kHover)));
            ID2D1SolidColorBrush *pen = brush(color(kText, off ? 0.3f : 0.9f));
            if (c.id == Minimize) {
                m_target->DrawLine({x - 5, y}, {x + 5, y}, pen, 1.2f);
            } else {
                m_target->DrawLine({x - 5, y - 5}, {x + 5, y + 5}, pen, 1.2f);
                m_target->DrawLine({x - 5, y + 5}, {x + 5, y - 5}, pen, 1.2f);
            }
        } else if (c.id == Remove) {
            text(c.text, c.at, 13, hover || m_focus == Remove ? kText : kDim, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);
            if (hover || m_focus == Remove)
                m_target->DrawLine({c.at.left + 22, c.at.bottom - 3}, {c.at.right - 22, c.at.bottom - 3}, brush(color(kDim)), 1.0f);
        } else {
            pill(c, c.id == Primary || (c.id == Second && m_page == Page::Done));
        }
    }
    m_target->DrawRectangle({0.5f, 0.5f, kWidth - 0.5f, kHeight - 0.5f}, brush(color(0xffffff, 0.08f)), 1.0f);
    if (m_target->EndDraw() == D2DERR_RECREATE_TARGET) {
        m_logo.Reset();
        m_brush.Reset();
        m_target.Reset();
        refresh();
    }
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
    m_uninstalling = uninstall;
    m_page = Page::Working;
    m_percent = 0;
    m_doing = L"Windows may ask for permission.";
    m_focus = {};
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
    refresh();
    m_checker = std::thread([this] {
        auto answer = std::make_unique<ReleaseCheck>(checkLatestRelease());
        if (PostMessageW(m_window, kReleaseMessage, 0, reinterpret_cast<LPARAM>(answer.get())))
            answer.release();
    });
}

void Window::activate(Id id)
{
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
            DestroyWindow(m_window);
        } else if (m_page == Page::Uninstalled) {
            DestroyWindow(m_window);
        } else {
            start(m_page == Page::ConfirmUninstall || (m_page == Page::Failed && m_uninstalling));
        }
        break;
    case Second:
        if (m_page == Page::ConfirmUninstall) {
            if (m_options.hasPayload && !m_options.uninstall)
                m_page = Page::Welcome;
            else
                DestroyWindow(m_window);
        } else {
            launch(m_options.layout.executable());
            DestroyWindow(m_window);
        }
        break;
    case Help:
        m_tip = !m_tip;
        break;
    case Check:
        if (m_release == Release::Newer && !m_installed.empty()) { // SpatialAe downloads it itself
            launch(m_options.layout.executable(), L"--check-for-updates");
            DestroyWindow(m_window);
        } else {
            checkRelease();
        }
        break;
    case Remove:
        m_page = Page::ConfirmUninstall;
        break;
    }
    if (IsWindow(m_window))
        refresh();
}

LRESULT Window::handle(UINT message, WPARAM w, LPARAM l)
{
    switch (message) {
    case WM_PAINT:
        paint();
        ValidateRect(m_window, nullptr);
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
        m_logo.Reset();
        m_brush.Reset();
        m_target.Reset();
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
        const Id now = hit(point(l));
        if (now != m_hover) {
            m_hover = now;
            refresh();
        }
        SetCursor(LoadCursorW(nullptr, now > Close ? IDC_HAND : IDC_ARROW));
        return 0;
    }
    case WM_LBUTTONDOWN:
        m_focus = {};
        m_pressed = hit(point(l));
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
            if (m_focus != Id{})
                activate(m_focus);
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
        m_message = f->result.message;
        m_installed = installedVersion(m_options.layout);
        m_page = !f->result.ok ? Page::Failed : m_uninstalling ? Page::Uninstalled : Page::Done;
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
        m_newer = r->newer;
        m_release = !r->reached ? Release::Unknown : r->newer.empty() ? Release::Current : Release::Newer;
        refresh();
        return 0;
    }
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
