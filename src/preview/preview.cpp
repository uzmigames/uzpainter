#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#endif
#include "preview/preview.h"

#include "platform_window.h"
#include "input.h"
#include "render/engine_thread.h"

#ifdef _WIN32
#include <windows.h>
#else
#include "platform/linux/x11_api.h"
#include "platform/linux/posix_text.h"

#include <poll.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace uzp::preview {

namespace {

/// The panel at the window's right edge, in pixels.
constexpr int kPanelWidth = 300;
/// The largest side the viewport renders at; the window stretches the image beyond it.
constexpr uint32_t kMaxRenderSide = 1024;
#ifdef _WIN32
/// The window property that holds its `BackBuffer` (the vendored window procedure keeps
/// `GWLP_USERDATA` for itself).
constexpr wchar_t kBackBufferProperty[] = L"UzPainterPreviewBackBuffer";
#endif
/// What a frame without a project shows: the project was closed.
constexpr const char* kNoProject = "no project is open";
/// The names of `MaterialSlot`, in its order.
constexpr std::array<std::string_view, 5> kSlotNames{"BaseColor", "Metalness", "Roughness", "Normal", "Occlusion"};

#ifdef _WIN32
void FillText(HDC dc, RECT rect, const std::string& text, COLORREF colour) {
    SetTextColor(dc, colour);
    DrawTextA(dc, text.c_str(), static_cast<int>(text.size()), &rect, DT_LEFT | DT_TOP | DT_WORDBREAK);
}

/// The window's back buffer (double buffering, decision 227). A whole frame (the image or the
/// message, then the panel and its text) is composed off screen into a bitmap the size of the
/// client area, and WM_PAINT presents it with one BitBlt, so the window never shows a cleared or
/// half-drawn frame. Nothing erases the window: the vendored class's black background brush is
/// removed and WM_ERASEBKGND is answered without erasing. The vendored window procedure is
/// subclassed, not edited (it is verbatim, thirdparty/uzengine-render-core/MANIFEST.json). Every
/// call runs on the window's thread.
class BackBuffer {
public:
    /// Draws a whole frame of `width` x `height` into `dc`.
    using Composer = std::function<void(HDC dc, int width, int height)>;

    BackBuffer(HWND hwnd, Composer compose, std::atomic<std::uint64_t>& presents)
        : m_hwnd(hwnd), m_compose(std::move(compose)), m_presents(presents), m_dc(CreateCompatibleDC(nullptr)) {
        SetClassLongPtrW(hwnd, GCLP_HBRBACKGROUND, 0);
        SetPropW(hwnd, kBackBufferProperty, this);
        m_original = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&BackBuffer::Procedure)));
    }

    ~BackBuffer() {
        SetWindowLongPtrW(m_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(m_original));
        RemovePropW(m_hwnd, kBackBufferProperty);
        if (m_dc) {
            if (m_bitmap) SelectObject(m_dc, m_initialBitmap);
            DeleteDC(m_dc);
        }
        if (m_bitmap) DeleteObject(m_bitmap);
    }

    BackBuffer(const BackBuffer&) = delete;
    BackBuffer& operator=(const BackBuffer&) = delete;

    /// Composes a new frame at the client size and presents it; nothing while the client area is
    /// empty (minimised).
    void Refresh() {
        RECT client{};
        GetClientRect(m_hwnd, &client);
        if (!Compose(client.right, client.bottom)) return;
        InvalidateRect(m_hwnd, nullptr, FALSE);
        UpdateWindow(m_hwnd);
    }

private:
    static LRESULT CALLBACK Procedure(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
        auto* self = static_cast<BackBuffer*>(GetPropW(hwnd, kBackBufferProperty));
        switch (message) {
            case WM_ERASEBKGND: return 1;  // the frame covers the whole client area
            case WM_PAINT: self->Present(); return 0;
            case WM_SIZE: {
                const LRESULT result = CallWindowProcW(self->m_original, hwnd, message, wparam, lparam);
                // Presented inside the size change, so the compositor never shows the new size
                // holding the old frame.
                if (wparam != SIZE_MINIMIZED) RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
                return result;
            }
            default: return CallWindowProcW(self->m_original, hwnd, message, wparam, lparam);
        }
    }

    /// Composes a frame of `width` x `height`; false for an empty client area.
    bool Compose(int width, int height) {
        if (!m_dc || width <= 0 || height <= 0) return false;
        if (width != m_width || height != m_height) {
            HDC window = GetDC(m_hwnd);
            if (!window) return false;
            HBITMAP bitmap = CreateCompatibleBitmap(window, width, height);
            ReleaseDC(m_hwnd, window);
            if (!bitmap) return false;
            HGDIOBJ previous = SelectObject(m_dc, bitmap);
            if (m_bitmap) {
                DeleteObject(m_bitmap);
            } else {
                m_initialBitmap = previous;
            }
            m_bitmap = bitmap;
            m_width = width;
            m_height = height;
        }
        m_compose(m_dc, width, height);
        return true;
    }

    /// WM_PAINT: one BitBlt of the whole frame. At a client size the frame was not composed at (a
    /// resize, also a live one while the preview loop waits inside the modal size loop) the last
    /// image is composed again first, stretched, so the window never shows an erase.
    void Present() {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(m_hwnd, &paint);
        RECT client{};
        GetClientRect(m_hwnd, &client);
        if (dc && ((client.right == m_width && client.bottom == m_height && m_bitmap) ||
                   Compose(client.right, client.bottom))) {
            BitBlt(dc, 0, 0, m_width, m_height, m_dc, 0, 0, SRCCOPY);
            ++m_presents;
        }
        EndPaint(m_hwnd, &paint);
    }

    HWND m_hwnd;
    Composer m_compose;
    std::atomic<std::uint64_t>& m_presents;
    WNDPROC m_original = nullptr;
    HDC m_dc;
    HBITMAP m_bitmap = nullptr;
    HGDIOBJ m_initialBitmap = nullptr;
    int m_width = 0;
    int m_height = 0;
};
#else
struct Rect {
    int left, top, right, bottom;
};
using Colour = std::uint32_t;  // 0xRRGGBB, a texel of the 24-bit visuals

/// The pixels a frame is composed in, rows top first.
class Canvas {
public:
    void Resize(int width, int height) {
        m_width = width;
        m_height = height;
        pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    }
    void Fill(const Rect& rect, Colour colour) {
        for (int y = std::max(rect.top, 0); y < std::min(rect.bottom, m_height); ++y) {
            for (int x = std::max(rect.left, 0); x < std::min(rect.right, m_width); ++x) At(x, y) = colour;
        }
    }
    /// `image` (BGRA, `width` x `height`) stretched over `rect`, between its texels where it grows.
    void Image(const Rect& rect, const std::vector<uint8_t>& image, uint32_t width, uint32_t height) {
        const int across = rect.right - rect.left, down = rect.bottom - rect.top;
        for (int y = 0; y < down; ++y) {
            const double v = std::max((y + 0.5) * height / down - 0.5, 0.0);
            const auto top = static_cast<std::size_t>(v), below = std::min<std::size_t>(top + 1, height - 1);
            for (int x = 0; x < across; ++x) {
                const double u = std::max((x + 0.5) * width / across - 0.5, 0.0);
                const auto left = static_cast<std::size_t>(u), right = std::min<std::size_t>(left + 1, width - 1);
                Colour texel = 0;
                for (std::size_t c = 3; c-- > 0;) {
                    const auto at = [&](std::size_t row, std::size_t column) { return static_cast<double>(image[(row * width + column) * 4 + c]); };
                    const double fx = u - static_cast<double>(left), fy = v - static_cast<double>(top);
                    const double value = (at(top, left) * (1 - fx) + at(top, right) * fx) * (1 - fy) +
                                         (at(below, left) * (1 - fx) + at(below, right) * fx) * fy;
                    texel = texel << 8 | static_cast<Colour>(value + 0.5);
                }
                At(rect.left + x, rect.top + y) = texel;
            }
        }
    }
    /// `text` in `rect`, its lines broken at `\n` and between words.
    void Text(const Rect& rect, const std::string& text, Colour colour) {
        if (!m_font) return;
        int baseline = rect.top + m_font->Ascent();
        const std::u32string all = core::posix::CodePoints(text);
        for (std::size_t from = 0; from <= all.size() && baseline < rect.bottom;) {
            std::size_t end = std::min(all.find(U'\n', from), all.size());
            std::size_t next = end + 1;
            while (m_font->Width(std::u32string_view(all).substr(from, end - from)) > rect.right - rect.left) {
                const std::size_t space = end > from ? all.rfind(U' ', end - 1) : std::u32string::npos;
                if (space == std::u32string::npos || space <= from) break;  // one word wider than the rectangle is cut
                end = space;
                next = space + 1;
            }
            m_font->Draw(std::u32string_view(all).substr(from, end - from), rect.left, baseline, [&](int x, int y, std::uint8_t cover) {
                if (x < rect.left || y < rect.top || x >= std::min(rect.right, m_width) || y >= std::min(rect.bottom, m_height)) return;
                Colour& texel = At(x, y);
                Colour mixed = 0;
                for (int shift = 16; shift >= 0; shift -= 8) {
                    const int paper = texel >> shift & 0xFF, ink = colour >> shift & 0xFF;
                    mixed |= static_cast<Colour>(paper + (ink - paper) * cover / 255) << shift;
                }
                texel = mixed;
            });
            from = next;
            baseline += m_font->Ascent() + m_font->Descent();
        }
    }

    std::vector<Colour> pixels;

private:
    Colour& At(int x, int y) { return pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(m_width) + static_cast<std::size_t>(x)]; }

    /// Without a font of the system the window shows the image alone.
    static std::optional<core::posix::Font> SystemFont() {
        try {
            return std::optional<core::posix::Font>(std::in_place, 14u);
        } catch (const std::runtime_error& error) {
            std::fprintf(stderr, "UzPainter preview: %s\n", error.what());
            return std::nullopt;
        }
    }

    std::optional<core::posix::Font> m_font = SystemFont();
    int m_width = 0;
    int m_height = 0;
};

/// The window's back buffer on X11. A whole frame is composed in memory and becomes the window's background pixmap: the
/// X server draws that itself wherever the window is uncovered, so no frame is ever cleared or half drawn.
class BackBuffer {
public:
    /// Draws a whole frame of `width` x `height` into `canvas`.
    using Composer = std::function<void(Canvas& canvas, int width, int height)>;

    BackBuffer(const uz::PlatformWindow& window, Composer compose, std::atomic<std::uint64_t>& presents)
        : m_window(window), m_compose(std::move(compose)), m_presents(presents), m_x11(*uz::LoadX11()),
          m_display(static_cast<Display*>(window.GetNativeDisplayHandle())), m_native(reinterpret_cast<::Window>(window.GetNativeHandle())),
          m_context(m_x11.CreateGC(m_display, m_native, 0, nullptr)) {}
    ~BackBuffer() { m_x11.FreeGC(m_display, m_context); }
    BackBuffer(const BackBuffer&) = delete;
    BackBuffer& operator=(const BackBuffer&) = delete;

    /// Composes a new frame at the window's size and presents it.
    void Refresh() {
        const int width = m_window.GetWidth(), height = m_window.GetHeight();
        if (width <= 0 || height <= 0) return;
        m_canvas.Resize(width, height);
        m_compose(m_canvas, width, height);
        const int screen = DefaultScreen(m_display);
        const auto depth = static_cast<unsigned>(DefaultDepth(m_display, screen));
        XImage* image = m_x11.CreateImage(m_display, DefaultVisual(m_display, screen), depth, ZPixmap, 0,
                                          reinterpret_cast<char*>(m_canvas.pixels.data()), static_cast<unsigned>(width),
                                          static_cast<unsigned>(height), 32, width * 4);
        if (!image) return;
        const Pixmap frame = m_x11.CreatePixmap(m_display, m_native, static_cast<unsigned>(width), static_cast<unsigned>(height), depth);
        m_x11.PutImage(m_display, frame, m_context, image, 0, 0, 0, 0, static_cast<unsigned>(width), static_cast<unsigned>(height));
        m_x11.SetWindowBackgroundPixmap(m_display, m_native, frame);
        m_x11.ClearWindow(m_display, m_native);
        m_x11.FreePixmap(m_display, frame);  // the window keeps it
        m_x11.Flush(m_display);
        image->data = nullptr;  // the canvas owns the pixels
        XDestroyImage(image);
        ++m_presents;
    }

    /// Returns after `milliseconds`, or as soon as the X server sends an event.
    void WaitForInput(int milliseconds) {
        if (m_x11.Pending(m_display) > 0) return;
        pollfd wait{ConnectionNumber(m_display), POLLIN, 0};
        ::poll(&wait, 1, milliseconds);
    }

private:
    const uz::PlatformWindow& m_window;
    Composer m_compose;
    std::atomic<std::uint64_t>& m_presents;
    const uz::X11Api& m_x11;
    Display* m_display;
    ::Window m_native;
    GC m_context;
    Canvas m_canvas;
};
#endif

}  // namespace

std::optional<MaterialSlot> SlotOf(core::ChannelType channel) {
    using core::ChannelType;
    switch (channel) {
        case ChannelType::BaseColor: return MaterialSlot::BaseColor;
        case ChannelType::BaseMetalness:
        case ChannelType::Metallic: return MaterialSlot::Metalness;
        case ChannelType::SpecularRoughness:
        case ChannelType::Roughness: return MaterialSlot::Roughness;
        case ChannelType::Normal: return MaterialSlot::Normal;
        default: return std::nullopt;
    }
}

void PreviewFeed::Update(std::int64_t revision, std::shared_ptr<const core::Project> project,
                         std::shared_ptr<const mesh::TexturingMesh> mesh, const ResourceReader& read) {
    m_state.revision = revision;
    // A project that names no environment is lit by the installation's default (decision 212).
    const std::string named = project ? project->display.environment.resource.value_or("") : "";
    const bool isDefault = project && named.empty();
    const std::string hash = isDefault ? std::string(kDefaultEnvironmentSha256) : named;
    // Bytes are kept while the hash stays; an environment that could not be read is read again.
    if (hash != m_state.environmentHash || isDefault != m_state.environmentDefault ||
        !m_state.environmentError.empty()) {
        m_state.environmentHash = hash;
        m_state.environmentDefault = isDefault;
        m_state.environmentBytes.reset();
        m_state.environmentError.clear();
        if (isDefault) {
            std::expected<std::shared_ptr<const std::string>, std::string> shipped = DefaultEnvironment();
            if (shipped) {
                m_state.environmentBytes = *shipped;
            } else {
                m_state.environmentError = shipped.error();
            }
        } else if (!hash.empty()) {
            std::optional<std::string> bytes;
            try {
                bytes = read(hash);
            } catch (const std::exception& error) {
                m_state.environmentError = "the environment sha256 " + hash + " cannot be read: " + error.what();
            }
            if (bytes) {
                m_state.environmentBytes = std::make_shared<const std::string>(std::move(*bytes));
            } else if (m_state.environmentError.empty()) {
                m_state.environmentError = "missing environment: the project holds no bytes for sha256 " + hash +
                                           " (RES-03: no substitute)";
            }
        }
    }
    m_state.project = std::move(project);
    m_state.mesh = std::move(mesh);
    m_state.maps.clear();
    m_state.evaluationError.clear();
}

void PreviewFeed::Record(core::Id set, MaterialSlot slot, EvaluatedMap map) {
    m_state.maps[{set, slot}] = std::move(map);
}

void PreviewFeed::RecordFailure(const std::string& failure) {
    m_state.evaluationError += (m_state.evaluationError.empty() ? "" : "\n") + failure;
}

void PreviewFeed::Publish() { m_frames.Publish(std::make_shared<const PreviewFrame>(m_state)); }

PreviewHost::PreviewHost(PreviewOptions options, std::shared_ptr<PreviewFeed> feed)
    : m_options(std::move(options)), m_feed(std::move(feed)) {
    m_thread = std::thread([this] { Run(); });
}

PreviewHost::~PreviewHost() {
    m_stop = true;
    m_stall = false;
    if (m_thread.joinable()) m_thread.join();
}

void PreviewHost::Stall(bool stalled) { m_stall = stalled; }

PreviewStatus PreviewHost::Status() const {
    PreviewStatus status;
    status.windowOpen = m_windowOpen;
    status.stalled = m_stalled;
    status.framesPublished = m_feed->Frames().Published();
    status.framesTaken = m_taken;
    status.framesRendered = m_rendered;
    status.presents = m_presents;
    status.cameraFits = m_cameraFits;
    std::lock_guard lock(m_errorMutex);
    status.revisionShown = m_revisionShown;
    status.lastError = m_lastError;
    status.mapsShown = m_mapsShown;
    status.display = m_display;
    return status;
}

void PreviewHost::WaitClosed() {
    if (m_thread.joinable()) m_thread.join();
}

void PreviewHost::Run() {
    const auto setError = [this](std::string error) {
        std::lock_guard lock(m_errorMutex);
        m_lastError = std::move(error);
    };
    // What the window shows: the image of a revision with its maps, or a message (-1, none).
    const auto setShown = [this](std::int64_t revision, std::vector<std::string> maps) {
        std::lock_guard lock(m_errorMutex);
        m_mapsShown = std::move(maps);
        m_revisionShown = revision;
    };

    render::EngineOptions engineOptions;
    engineOptions.device.backend = m_options.backend;
    engineOptions.requestDeadline = m_options.deadline;
    render::Engine engine(engineOptions);

    uz::InputSystem input;
    input.Init();
    uz::PlatformWindow window;
    window.SetInputSystem(&input);
    uz::WindowDesc desc;
    desc.title = m_options.title.c_str();
    desc.width = 960;
    desc.height = 600;
    if (!window.Create(desc)) {
        setError(kWindowNotCreated);
        engine.Stop();
        m_closed = true;
        return;
    }
#ifdef _WIN32
    HWND hwnd = static_cast<HWND>(window.GetNativeHandle());
#endif

    std::shared_ptr<const PreviewFrame> current;
    std::shared_ptr<const PreviewFrame> sceneOf;  // the frame `scene` was built from
    ViewportScene scene;
    // The scene's camera-independent inputs on the GPU, kept across the renders of one revision.
    ResidentInputs resident;
    LightingCache lightingCache;
    // The project's mesh the camera was fitted to. The worker derives a new TexturingMesh for every
    // evaluation; one of the same mesh keeps the user's orbit.
    std::optional<core::MeshReference> cameraMesh;
    bool cameraFitted = false;
    OrbitCamera camera;
    std::string message = "waiting for the first evaluation";
    std::string display = "-";  // the panel's display line, of the taken frame's project
    std::vector<uint8_t> pixels;  // BGRA, rows top first
    uint32_t imageWidth = 0;
    uint32_t imageHeight = 0;
    bool dirty = true;
    auto lastRender = std::chrono::steady_clock::now() - m_options.period;

    const auto prepare = [&]() -> std::optional<std::string> {
        if (!current) return std::string("waiting for the first evaluation");
        if (!current->project) return std::string(kNoProject);
        if (sceneOf == current) return std::nullopt;
        std::expected<ViewportScene, std::string> next = SceneOf(*current, lightingCache);
        if (!next) return next.error();
        scene = std::move(*next);
        resident.Invalidate();
        sceneOf = current;
        if (!cameraFitted || cameraMesh != current->project->mesh) {
            camera = FitCamera(*scene.mesh);
            cameraMesh = current->project->mesh;
            cameraFitted = true;
            ++m_cameraFits;
        }
        return std::nullopt;
    };

    const auto renderFrame = [&]() {
#ifdef _WIN32
        RECT client{};
        GetClientRect(hwnd, &client);
        const int viewWidth = std::max(1, static_cast<int>(client.right) - kPanelWidth);
        const int viewHeight = std::max(1, static_cast<int>(client.bottom));
#else
        const int viewWidth = std::max(1, window.GetWidth() - kPanelWidth);
        const int viewHeight = std::max(1, window.GetHeight());
#endif
        if (std::optional<std::string> problem = prepare()) {
            message = *problem;
            pixels.clear();
            imageWidth = imageHeight = 0;
            // No project open is a state, not an error.
            if (current) setError(current->project ? message : std::string());
            setShown(-1, {});
            return;
        }
        const double scale = std::min(1.0, static_cast<double>(kMaxRenderSide) / std::max(viewWidth, viewHeight));
        const uint32_t width = std::max(1u, static_cast<uint32_t>(viewWidth * scale));
        const uint32_t height = std::max(1u, static_cast<uint32_t>(viewHeight * scale));
        render::Result<ViewportImage> image =
            engine
                .Submit(current,
                        [&](render::EngineContext& context, const PreviewFrame&) {
                            return RenderViewport(context, scene, camera, width, height, &resident);
                        })
                .get();
        if (!image) {
            message = image.error().Describe();
            pixels.clear();
            imageWidth = imageHeight = 0;
            setError(message);
            setShown(-1, {});
            return;
        }
        imageWidth = image->width;
        imageHeight = image->height;
        pixels.resize(size_t{imageWidth} * imageHeight * 4);
        for (size_t i = 0; i < size_t{imageWidth} * imageHeight; ++i) {
            pixels[i * 4 + 0] = DisplayCode8(image->display[i * 4 + 2]);
            pixels[i * 4 + 1] = DisplayCode8(image->display[i * 4 + 1]);
            pixels[i * 4 + 2] = DisplayCode8(image->display[i * 4 + 0]);
            pixels[i * 4 + 3] = 255;
        }
        message.clear();
        setError("");
        ++m_rendered;
        std::vector<std::string> maps;
        for (const auto& [key, map] : current->maps) {
            const auto set = std::find_if(current->project->texture_sets.begin(), current->project->texture_sets.end(),
                                          [&](const core::TextureSet& s) { return s.id == key.first; });
            maps.push_back((set == current->project->texture_sets.end() ? std::to_string(key.first) : set->name) + "/" +
                           std::string(kSlotNames[static_cast<size_t>(key.second)]));
        }
        setShown(current->revision, std::move(maps));
    };

    const auto panelStatus = [&] {
        return std::string("painter_viewport - read-only preview, not parity evidence (decision 018)\n\n") +
               "display: " + display + "\n\n" +
               (!current ? std::string("no evaluation yet")
                         : current->project ? "revision " + std::to_string(current->revision) : std::string(kNoProject)) +
               "\n\nleft drag: orbit    wheel: zoom\n\n";
    };

    // One whole frame of the window, drawn into the back buffer.
#ifdef _WIN32
    const auto compose = [&](HDC dc, int width, int height) {
        const int viewWidth = std::max(1, width - kPanelWidth);
        RECT view{0, 0, viewWidth, height};
        if (!pixels.empty()) {
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biWidth = static_cast<LONG>(imageWidth);
            info.bmiHeader.biHeight = -static_cast<LONG>(imageHeight);  // rows top first
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            info.bmiHeader.biCompression = BI_RGB;
            SetStretchBltMode(dc, HALFTONE);
            SetBrushOrgEx(dc, 0, 0, nullptr);  // required after selecting HALFTONE
            StretchDIBits(dc, 0, 0, viewWidth, height, 0, 0, static_cast<int>(imageWidth),
                          static_cast<int>(imageHeight), pixels.data(), &info, DIB_RGB_COLORS, SRCCOPY);
        } else {
            HBRUSH brush = CreateSolidBrush(RGB(32, 32, 32));
            FillRect(dc, &view, brush);
            DeleteObject(brush);
            SetBkMode(dc, TRANSPARENT);
            RECT text{16, 16, viewWidth - 16, height - 16};
            FillText(dc, text, message, RGB(230, 160, 120));
        }
        RECT panel{viewWidth, 0, width, height};
        HBRUSH brush = CreateSolidBrush(RGB(24, 24, 28));
        FillRect(dc, &panel, brush);
        DeleteObject(brush);
        SetBkMode(dc, TRANSPARENT);
        FillText(dc, RECT{viewWidth + 12, 12, width - 12, height / 2}, panelStatus(), RGB(200, 200, 200));
        FillText(dc, RECT{viewWidth + 12, height / 2, width - 12, height - 12}, kIrayUnavailable, RGB(220, 190, 90));
    };
#else
    const auto compose = [&](Canvas& canvas, int width, int height) {
        const int viewWidth = std::max(1, width - kPanelWidth);
        const Rect view{0, 0, viewWidth, height};
        if (!pixels.empty()) {
            canvas.Image(view, pixels, imageWidth, imageHeight);
        } else {
            canvas.Fill(view, 0x202020);
            canvas.Text(Rect{16, 16, viewWidth - 16, height - 16}, message, 0xE6A078);
        }
        canvas.Fill(Rect{viewWidth, 0, width, height}, 0x18181C);
        canvas.Text(Rect{viewWidth + 12, 12, width - 12, height / 2}, panelStatus(), 0xC8C8C8);
        canvas.Text(Rect{viewWidth + 12, height / 2, width - 12, height - 12}, kIrayUnavailable, 0xDCBE5A);
    };
#endif

    // Subclassed before the window is first shown, so no frame of it is ever erased.
    std::optional<BackBuffer> backBuffer;
#ifdef _WIN32
    backBuffer.emplace(hwnd, compose, m_presents);
#else
    backBuffer.emplace(window, compose, m_presents);
#endif
    bool composed = false;  // the back buffer holds the frame of the current state
    window.Show();
    m_windowOpen = true;

    while (!m_stop && window.PumpMessages()) {
        input.PrepareFrame();
        if (std::optional<std::shared_ptr<const PreviewFrame>> taken = m_feed->Frames().Take()) {
            current = std::move(*taken);
            ++m_taken;
            dirty = true;
            composed = false;  // the panel names the frame's revision and display configuration
            display = current->project ? DisplayLabel(DisplayOf(*current->project)) : std::string("-");
            std::lock_guard lock(m_errorMutex);
            m_display = display;
        }
        // Test hook (item 3.2): the thread blocks here, holding `current`.
        while (m_stall && !m_stop) {
            m_stalled = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        m_stalled = false;
        if (input.IsMouseDown(uz::MouseButton::Left) && (input.GetMouseDeltaX() != 0.0f || input.GetMouseDeltaY() != 0.0f)) {
            camera.yawDegrees -= input.GetMouseDeltaX() * 0.4;
            camera.pitchDegrees = std::clamp(camera.pitchDegrees + input.GetMouseDeltaY() * 0.4, -89.0, 89.0);
            dirty = true;
        }
        if (input.GetScrollDelta() != 0.0f) {
            camera.distance *= std::pow(0.9, static_cast<double>(input.GetScrollDelta()));
            dirty = true;
        }
        input.EndFrame();
        if (window.WasResized()) {
            window.ClearResizedFlag();
            dirty = true;
#ifndef _WIN32
            composed = false;  // the last image, stretched, until the next render; WM_SIZE does it on Windows
#endif
        }
        const auto now = std::chrono::steady_clock::now();
        if (!window.IsMinimized()) {
            if (dirty && now - lastRender >= m_options.period) {
                renderFrame();
                dirty = false;
                lastRender = now;
                composed = false;
            }
            // Only a changed frame is composed and presented; WM_PAINT presents it again whenever
            // Windows asks.
            if (!composed) {
                backBuffer->Refresh();
                composed = true;
            }
        }
        // At most 15 ms until the next pass, and none once a message arrives: a resize sent from
        // another thread is answered, and painted, at once.
#ifdef _WIN32
        MsgWaitForMultipleObjectsEx(0, nullptr, 15, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
#else
        backBuffer->WaitForInput(15);
#endif
    }
    m_windowOpen = false;
    m_closed = true;
    backBuffer.reset();
    window.Destroy();
    input.Shutdown();
    // The resident inputs are this engine's GPU buffers: released on its thread before it stops.
    bool released = !sceneOf;
    if (sceneOf) {
        released = engine
                       .Submit(sceneOf,
                               [&](render::EngineContext&, const PreviewFrame&) -> render::Result<bool> {
                                   resident.Release();
                                   return true;
                               })
                       .get()
                       .has_value();
    }
    if (!released) resident.Abandon();
    engine.Stop();
}

}  // namespace uzp::preview
