#include "ui/platform/ui_window.hpp"

#include "ui/platform/linux_dbus.hpp"
#include "ui/platform/platform_integration.hpp"
#include "ui/platform/ui_keys.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <string>
#include <unistd.h>
#include <unordered_map>
#include <utility>
#include <vector>

namespace pigeon {
namespace {

std::mutex g_state_mu;
bool g_sdl_initialized = false;
std::uint32_t g_wake_event_type = 0;
std::unordered_map<SDL_WindowID, UiWindow::Impl*> g_windows_by_id;
std::vector<std::function<void()>> g_main_tasks;
UiWindow::Impl* g_main_window = nullptr;
bool g_quit_requested = false;

void PushWakeEvent() noexcept {
    if (g_wake_event_type != 0) {
        SDL_Event ev{};
        ev.type = g_wake_event_type;
        SDL_PushEvent(&ev);
    }
}

void EnqueueMainTask(std::function<void()> fn) {
    {
        std::scoped_lock lock(g_state_mu);
        g_main_tasks.push_back(std::move(fn));
    }
    PushWakeEvent();
}

[[nodiscard]] std::uint32_t MapSdlKey(SDL_Keycode key) noexcept {
    switch (key) {
    case SDLK_BACKSPACE:
        return kKeyBackspace;
    case SDLK_TAB:
        return kKeyTab;
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
        return kKeyReturn;
    case SDLK_ESCAPE:
        return kKeyEscape;
    case SDLK_END:
        return kKeyEnd;
    case SDLK_HOME:
        return kKeyHome;
    case SDLK_LEFT:
        return kKeyLeft;
    case SDLK_UP:
        return kKeyUp;
    case SDLK_RIGHT:
        return kKeyRight;
    case SDLK_DOWN:
        return kKeyDown;
    case SDLK_DELETE:
        return kKeyDelete;
    case SDLK_F5:
        return kKeyF5;
    default:
        if (key >= SDLK_A && key <= SDLK_Z) {
            return static_cast<std::uint32_t>('A' + (key - SDLK_A));
        }
        if (key >= SDLK_0 && key <= SDLK_9) {
            return static_cast<std::uint32_t>('0' + (key - SDLK_0));
        }
        return static_cast<std::uint32_t>(key);
    }
}

void DecodeUtf8Codepoints(const char* utf8, std::vector<std::uint32_t>& out) {
    if (utf8 == nullptr) {
        return;
    }
    const auto* p = reinterpret_cast<const unsigned char*>(utf8);
    while (*p != 0U) {
        std::uint32_t cp = 0;
        if (*p < 0x80U) {
            cp = *p++;
        } else if ((*p & 0xE0U) == 0xC0U && (p[1] & 0xC0U) == 0x80U) {
            cp = ((p[0] & 0x1FU) << 6U) | (p[1] & 0x3FU);
            p += 2;
        } else if ((*p & 0xF0U) == 0xE0U && (p[1] & 0xC0U) == 0x80U &&
                   (p[2] & 0xC0U) == 0x80U) {
            cp = ((p[0] & 0x0FU) << 12U) | ((p[1] & 0x3FU) << 6U) | (p[2] & 0x3FU);
            p += 3;
        } else if ((*p & 0xF8U) == 0xF0U && (p[1] & 0xC0U) == 0x80U &&
                   (p[2] & 0xC0U) == 0x80U && (p[3] & 0xC0U) == 0x80U) {
            cp = ((p[0] & 0x07U) << 18U) | ((p[1] & 0x3FU) << 12U) | ((p[2] & 0x3FU) << 6U) |
                 (p[3] & 0x3FU);
            p += 4;
        } else {
            ++p;
            continue;
        }
        if (cp >= 0x20U) {
            out.push_back(cp);
        }
    }
}

void SpawnDetached(const char* cmd, const std::string& arg) noexcept {
    const pid_t pid = ::fork();
    if (pid == 0) {
        std::string c = cmd;
        std::string a = arg;
        std::array<char*, 3> argv{c.data(), a.data(), nullptr};
        ::execvp(c.c_str(), argv.data());
        ::_exit(127);
    }
}

struct FileDialogContext {
    std::function<void(std::vector<std::filesystem::path>)> on_files;
    std::function<void(std::optional<std::filesystem::path>)> on_folder;
};

void SDLCALL OnSdlFileDialogResult(void* userdata, const char* const* filelist, int) {
    std::unique_ptr<FileDialogContext> ctx(static_cast<FileDialogContext*>(userdata));
    if (!ctx) {
        return;
    }
    std::vector<std::filesystem::path> paths;
    if (filelist != nullptr) {
        for (int i = 0; filelist[i] != nullptr; ++i) {
            const std::string_view sv(filelist[i]);
            if (!sv.empty()) {
                paths.emplace_back(std::u8string(sv.begin(), sv.end()));
            }
        }
    }
    if (ctx->on_files) {
        auto cb = std::move(ctx->on_files);
        EnqueueMainTask([cb = std::move(cb), paths = std::move(paths)]() mutable {
            cb(std::move(paths));
        });
    } else if (ctx->on_folder) {
        auto cb = std::move(ctx->on_folder);
        std::optional<std::filesystem::path> folder;
        if (!paths.empty()) {
            folder = std::move(paths.front());
        }
        EnqueueMainTask([cb = std::move(cb), folder = std::move(folder)]() mutable {
            cb(std::move(folder));
        });
    }
}

} // namespace

struct UiWindow::Impl {
    SDL_Window* window{nullptr};
    SDL_WindowID window_id{0};
    UiWindowCallbacks callbacks{};
    int client_width{0};
    int client_height{0};
    float dpi_scale{1.0F};
    bool minimized{false};
    bool is_main_window{true};
    bool dirty{false};
    std::atomic<bool> wake_pending{false};

    SDL_Cursor* cursor_arrow{nullptr};
    SDL_Cursor* cursor_ibeam{nullptr};
    SDL_Cursor* cursor_sizens{nullptr};

    std::optional<std::chrono::steady_clock::time_point> hover_deadline;
    std::uint32_t cursor_interval_ms{0};
    std::chrono::steady_clock::time_point cursor_next{};

    std::vector<std::filesystem::path> drop_paths;
    std::unique_ptr<LinuxDbusService> dbus;

    void RefreshMetrics() noexcept {
        if (window == nullptr) {
            return;
        }
        int pw = 0;
        int ph = 0;
        (void)SDL_GetWindowSizeInPixels(window, &pw, &ph);
        if (pw > 0 && ph > 0) {
            client_width = pw;
            client_height = ph;
        }
        const float scale = SDL_GetWindowDisplayScale(window);
        dpi_scale = scale >= 1.0F ? scale : 1.0F;
        minimized = (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0ULL;
    }

    void EnsureCursors() noexcept {
        if (cursor_arrow == nullptr) {
            cursor_arrow = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
        }
        if (cursor_ibeam == nullptr) {
            cursor_ibeam = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_TEXT);
        }
        if (cursor_sizens == nullptr) {
            cursor_sizens = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NS_RESIZE);
        }
    }

    void FreeCursors() noexcept {
        if (cursor_arrow != nullptr) {
            SDL_DestroyCursor(cursor_arrow);
            cursor_arrow = nullptr;
        }
        if (cursor_ibeam != nullptr) {
            SDL_DestroyCursor(cursor_ibeam);
            cursor_ibeam = nullptr;
        }
        if (cursor_sizens != nullptr) {
            SDL_DestroyCursor(cursor_sizens);
            cursor_sizens = nullptr;
        }
    }
};

UiWindow::UiWindow() : impl_(std::make_unique<Impl>()) {}
UiWindow::~UiWindow() noexcept { Destroy(); }

bool UiWindow::Create(std::string_view title, int width, int height, UiWindowCallbacks callbacks,
                      UiWindowOptions options) {
    Destroy();

    {
        std::scoped_lock lock(g_state_mu);
        if (!g_sdl_initialized) {
            (void)SDL_SetHint(SDL_HINT_APP_NAME, "Pigeon");
            if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
                return false;
            }
            (void)SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
            (void)SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
            (void)SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
            (void)SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
            (void)SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
            (void)SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
            g_wake_event_type = SDL_RegisterEvents(1);
            g_sdl_initialized = true;
        }
    }

    SDL_WindowFlags flags = SDL_WINDOW_OPENGL | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (options.resizable) {
        flags |= SDL_WINDOW_RESIZABLE;
    }
    if (!options.initially_visible) {
        flags |= SDL_WINDOW_HIDDEN;
    }

    const std::string title_str(title);
    SDL_Window* win = SDL_CreateWindow(title_str.c_str(), width, height, flags);
    if (win == nullptr) {
        return false;
    }
    if (options.owner != nullptr && options.owner->NativeHandle() != nullptr) {
        (void)SDL_SetWindowParent(win, static_cast<SDL_Window*>(options.owner->NativeHandle()));
        (void)SDL_SetWindowModal(win, true);
    }
    (void)SDL_StartTextInput(win);

    impl_->window = win;
    impl_->window_id = SDL_GetWindowID(win);
    impl_->callbacks = std::move(callbacks);
    impl_->is_main_window = options.is_main_window;
    impl_->dirty = options.initially_visible;
    impl_->RefreshMetrics();

    {
        std::scoped_lock lock(g_state_mu);
        g_windows_by_id[impl_->window_id] = impl_.get();
        if (options.is_main_window) {
            g_main_window = impl_.get();
        }
    }

    if (options.is_main_window) {
        SetPlatformIpcHandler([](std::vector<std::string> args) {
            EnqueueMainTask([args = std::move(args)]() mutable {
                if (g_main_window != nullptr && g_main_window->callbacks.on_ipc_args) {
                    g_main_window->callbacks.on_ipc_args(std::move(args));
                }
            });
        });

        impl_->dbus = std::make_unique<LinuxDbusService>();
        LinuxDbusCallbacks dcb{};
        dcb.on_toast_action = [](std::string action_args) {
            EnqueueMainTask([action_args = std::move(action_args)]() mutable {
                if (g_main_window != nullptr && g_main_window->callbacks.on_toast_action) {
                    g_main_window->callbacks.on_toast_action(std::move(action_args));
                }
            });
        };
        dcb.on_tray_activate = []() {
            EnqueueMainTask([]() {
                if (g_main_window != nullptr) {
                    if (g_main_window->window != nullptr) {
                        (void)SDL_ShowWindow(g_main_window->window);
                        (void)SDL_RestoreWindow(g_main_window->window);
                        (void)SDL_RaiseWindow(g_main_window->window);
                    }
                    if (g_main_window->callbacks.on_tray_activate) {
                        g_main_window->callbacks.on_tray_activate();
                    }
                }
            });
        };
        dcb.on_tray_command = [](std::uint32_t cmd) {
            EnqueueMainTask([cmd]() {
                if (g_main_window != nullptr && g_main_window->callbacks.on_tray_command) {
                    g_main_window->callbacks.on_tray_command(cmd);
                }
            });
        };
        dcb.on_theme_changed = []() {
            EnqueueMainTask([]() {
                if (g_main_window != nullptr &&
                    g_main_window->callbacks.on_system_settings_changed) {
                    g_main_window->callbacks.on_system_settings_changed();
                }
            });
        };
        (void)impl_->dbus->Start(std::move(dcb));
    }

    return true;
}

void UiWindow::Destroy() noexcept {
    if (impl_->window == nullptr) {
        return;
    }
    if (impl_->is_main_window) {
        SetPlatformIpcHandler({});
        if (impl_->dbus) {
            impl_->dbus->Stop();
            impl_->dbus.reset();
        }
    }
    auto on_destroyed = std::move(impl_->callbacks.on_destroyed);
    {
        std::scoped_lock lock(g_state_mu);
        g_windows_by_id.erase(impl_->window_id);
        if (g_main_window == impl_.get()) {
            g_main_window = nullptr;
        }
    }
    impl_->FreeCursors();
    SDL_StopTextInput(impl_->window);
    SDL_DestroyWindow(impl_->window);
    impl_->window = nullptr;
    impl_->window_id = 0;
    if (on_destroyed) {
        on_destroyed();
    }
}

int UiWindow::RunMessageLoop() {
    g_quit_requested = false;
    while (!g_quit_requested && impl_->window != nullptr) {
        const auto now = std::chrono::steady_clock::now();
        int timeout_ms = 250;
        {
            std::scoped_lock lock(g_state_mu);
            for (auto& [id, w] : g_windows_by_id) {
                if (w->dirty) {
                    timeout_ms = 0;
                    break;
                }
                if (w->hover_deadline.has_value()) {
                    const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
                                         *w->hover_deadline - now)
                                         .count();
                    timeout_ms = std::min(timeout_ms, static_cast<int>(std::max<long long>(0, rem)));
                }
                if (w->cursor_interval_ms > 0U) {
                    const auto rem =
                        std::chrono::duration_cast<std::chrono::milliseconds>(w->cursor_next - now)
                            .count();
                    timeout_ms = std::min(timeout_ms, static_cast<int>(std::max<long long>(0, rem)));
                }
            }
        }

        SDL_Event ev{};
        if (SDL_WaitEventTimeout(&ev, timeout_ms)) {
            do {
                if (ev.type == SDL_EVENT_QUIT) {
                    if (g_main_window != nullptr && g_main_window->callbacks.on_close_requested &&
                        g_main_window->callbacks.on_close_requested()) {
                        g_main_window->window != nullptr ? (void)SDL_HideWindow(g_main_window->window)
                                                         : void();
                    } else {
                        g_quit_requested = true;
                    }
                    continue;
                }
                if (ev.type == g_wake_event_type) {
                    continue;
                }
                if (ev.type == SDL_EVENT_CLIPBOARD_UPDATE) {
                    if (g_main_window != nullptr && g_main_window->callbacks.on_clipboard_update) {
                        g_main_window->callbacks.on_clipboard_update();
                    }
                    continue;
                }

                SDL_WindowID wid = 0;
                if (ev.type >= SDL_EVENT_WINDOW_FIRST && ev.type <= SDL_EVENT_WINDOW_LAST) {
                    wid = ev.window.windowID;
                } else if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                    wid = ev.motion.windowID;
                } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                           ev.type == SDL_EVENT_MOUSE_BUTTON_UP) {
                    wid = ev.button.windowID;
                } else if (ev.type == SDL_EVENT_MOUSE_WHEEL) {
                    wid = ev.wheel.windowID;
                } else if (ev.type == SDL_EVENT_KEY_DOWN || ev.type == SDL_EVENT_KEY_UP) {
                    wid = ev.key.windowID;
                } else if (ev.type == SDL_EVENT_TEXT_INPUT) {
                    wid = ev.text.windowID;
                } else if (ev.type == SDL_EVENT_DROP_BEGIN || ev.type == SDL_EVENT_DROP_FILE ||
                           ev.type == SDL_EVENT_DROP_POSITION ||
                           ev.type == SDL_EVENT_DROP_COMPLETE) {
                    wid = ev.drop.windowID;
                }

                Impl* target = nullptr;
                {
                    std::scoped_lock lock(g_state_mu);
                    if (auto it = g_windows_by_id.find(wid); it != g_windows_by_id.end()) {
                        target = it->second;
                    }
                }
                if (target == nullptr) {
                    continue;
                }

                switch (ev.type) {
                case SDL_EVENT_WINDOW_RESIZED:
                case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                case SDL_EVENT_WINDOW_MINIMIZED:
                case SDL_EVENT_WINDOW_RESTORED:
                    target->RefreshMetrics();
                    if (target->callbacks.on_resize) {
                        target->callbacks.on_resize(target->client_width, target->client_height,
                                                    target->minimized);
                    }
                    target->dirty = true;
                    break;
                case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
                    target->RefreshMetrics();
                    if (target->callbacks.on_dpi_changed) {
                        target->callbacks.on_dpi_changed(target->dpi_scale);
                    }
                    target->dirty = true;
                    break;
                case SDL_EVENT_WINDOW_EXPOSED:
                    target->dirty = true;
                    break;
                case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                    if (target->callbacks.on_close_requested &&
                        target->callbacks.on_close_requested()) {
                        (void)SDL_HideWindow(target->window);
                    } else if (target->is_main_window) {
                        g_quit_requested = true;
                    } else {
                        auto on_destroyed = std::move(target->callbacks.on_destroyed);
                        {
                            std::scoped_lock lock(g_state_mu);
                            g_windows_by_id.erase(target->window_id);
                        }
                        target->FreeCursors();
                        SDL_StopTextInput(target->window);
                        SDL_DestroyWindow(target->window);
                        target->window = nullptr;
                        target->window_id = 0;
                        if (on_destroyed) {
                            on_destroyed();
                        }
                    }
                    break;
                case SDL_EVENT_MOUSE_MOTION:
                    if (target->callbacks.on_mouse_move) {
                        target->callbacks.on_mouse_move(ev.motion.x * target->dpi_scale,
                                                        ev.motion.y * target->dpi_scale);
                    }
                    break;
                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                case SDL_EVENT_MOUSE_BUTTON_UP: {
                    MouseButton btn = MouseButton::Left;
                    if (ev.button.button == SDL_BUTTON_RIGHT) {
                        btn = MouseButton::Right;
                    } else if (ev.button.button == SDL_BUTTON_MIDDLE) {
                        btn = MouseButton::Middle;
                    }
                    const SDL_Keymod mods = SDL_GetModState();
                    const bool ctrl = (mods & SDL_KMOD_CTRL) != 0U;
                    const bool shift = (mods & SDL_KMOD_SHIFT) != 0U;
                    if (target->callbacks.on_mouse_button) {
                        target->callbacks.on_mouse_button(btn, ev.button.down,
                                                          ev.button.x * target->dpi_scale,
                                                          ev.button.y * target->dpi_scale, ctrl,
                                                          shift);
                    }
                    break;
                }
                case SDL_EVENT_MOUSE_WHEEL: {
                    const SDL_Keymod mods = SDL_GetModState();
                    const bool ctrl = (mods & SDL_KMOD_CTRL) != 0U;
                    if (target->callbacks.on_mouse_wheel) {
                        target->callbacks.on_mouse_wheel(ev.wheel.y,
                                                         ev.wheel.mouse_x * target->dpi_scale,
                                                         ev.wheel.mouse_y * target->dpi_scale,
                                                         ctrl);
                    }
                    break;
                }
                case SDL_EVENT_KEY_DOWN:
                case SDL_EVENT_KEY_UP: {
                    const bool down = ev.key.down;
                    const bool ctrl = (ev.key.mod & SDL_KMOD_CTRL) != 0U;
                    const bool shift = (ev.key.mod & SDL_KMOD_SHIFT) != 0U;
                    const bool alt = (ev.key.mod & SDL_KMOD_ALT) != 0U;
                    if (target->callbacks.on_key) {
                        target->callbacks.on_key(MapSdlKey(ev.key.key), down, ctrl, shift, alt);
                    }
                    break;
                }
                case SDL_EVENT_TEXT_INPUT:
                    if (target->callbacks.on_char) {
                        std::vector<std::uint32_t> cps;
                        DecodeUtf8Codepoints(ev.text.text, cps);
                        for (const std::uint32_t cp : cps) {
                            target->callbacks.on_char(cp);
                        }
                    }
                    break;
                case SDL_EVENT_DROP_BEGIN:
                    target->drop_paths.clear();
                    break;
                case SDL_EVENT_DROP_FILE:
                    if (ev.drop.data != nullptr) {
                        const std::string_view sv(ev.drop.data);
                        if (!sv.empty()) {
                            target->drop_paths.emplace_back(std::u8string(sv.begin(), sv.end()));
                        }
                    }
                    if (target->callbacks.on_drag_state) {
                        target->callbacks.on_drag_state(true, "Drop to send",
                                                        ev.drop.x * target->dpi_scale,
                                                        ev.drop.y * target->dpi_scale);
                    }
                    break;
                case SDL_EVENT_DROP_POSITION:
                    if (target->callbacks.on_drag_state) {
                        target->callbacks.on_drag_state(true, "Drop to send",
                                                        ev.drop.x * target->dpi_scale,
                                                        ev.drop.y * target->dpi_scale);
                    }
                    break;
                case SDL_EVENT_DROP_COMPLETE:
                    if (target->callbacks.on_drag_state) {
                        target->callbacks.on_drag_state(false, {}, 0.0F, 0.0F);
                    }
                    if (!target->drop_paths.empty() && target->callbacks.on_drop_files) {
                        auto dropped = std::move(target->drop_paths);
                        target->drop_paths.clear();
                        target->callbacks.on_drop_files(std::move(dropped),
                                                        ev.drop.x * target->dpi_scale,
                                                        ev.drop.y * target->dpi_scale);
                    }
                    break;
                default:
                    break;
                }
            } while (SDL_PollEvent(&ev));
        }

        // Drain queued main-thread callbacks
        std::vector<std::function<void()>> tasks;
        {
            std::scoped_lock lock(g_state_mu);
            tasks.swap(g_main_tasks);
        }
        for (auto& t : tasks) {
            if (t) {
                t();
            }
        }

        // Wake & timer callbacks
        std::vector<Impl*> snapshot_wins;
        {
            std::scoped_lock lock(g_state_mu);
            snapshot_wins.reserve(g_windows_by_id.size());
            for (auto& [id, w] : g_windows_by_id) {
                snapshot_wins.push_back(w);
            }
        }
        const auto tick_now = std::chrono::steady_clock::now();
        for (Impl* w : snapshot_wins) {
            if (w->wake_pending.exchange(false, std::memory_order_acq_rel) && w->callbacks.on_wake) {
                w->callbacks.on_wake();
            }
            if (w->hover_deadline.has_value() && tick_now >= *w->hover_deadline) {
                w->hover_deadline.reset();
                w->dirty = true;
            }
            if (w->cursor_interval_ms > 0U && tick_now >= w->cursor_next) {
                w->cursor_next = tick_now + std::chrono::milliseconds(w->cursor_interval_ms);
                if (w->callbacks.on_cursor_tick) {
                    w->callbacks.on_cursor_tick();
                }
            }
            if (w->dirty && w->window != nullptr &&
                (SDL_GetWindowFlags(w->window) & SDL_WINDOW_HIDDEN) == 0ULL && !w->minimized) {
                w->dirty = false;
                if (w->callbacks.on_paint) {
                    w->callbacks.on_paint();
                }
            }
        }
    }
    return 0;
}

void UiWindow::RequestRedraw() noexcept {
    impl_->dirty = true;
    PushWakeEvent();
}

void UiWindow::PostWake() noexcept {
    if (!impl_->wake_pending.exchange(true, std::memory_order_acq_rel)) {
        PushWakeEvent();
    }
}

void UiWindow::ScheduleHoverTimer(std::uint32_t delay_ms) noexcept {
    impl_->hover_deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(delay_ms);
}

void UiWindow::CancelHoverTimer() noexcept { impl_->hover_deadline.reset(); }

void UiWindow::ResetCursorTimer(std::uint32_t interval_ms) noexcept {
    impl_->cursor_interval_ms = interval_ms;
    impl_->cursor_next =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(interval_ms);
}

void UiWindow::StopCursorTimer() noexcept { impl_->cursor_interval_ms = 0; }

void UiWindow::SetDarkTitleBar(bool) noexcept {}

void UiWindow::SetCursorShape(CursorShape shape) noexcept {
    impl_->EnsureCursors();
    switch (shape) {
    case CursorShape::IBeam:
        (void)SDL_SetCursor(impl_->cursor_ibeam);
        break;
    case CursorShape::SizeNS:
        (void)SDL_SetCursor(impl_->cursor_sizens);
        break;
    case CursorShape::Arrow:
    default:
        (void)SDL_SetCursor(impl_->cursor_arrow);
        break;
    }
}

WindowPlacementState UiWindow::GetPlacementState() const noexcept {
    WindowPlacementState st{};
    if (impl_->window == nullptr) {
        return st;
    }
    SDL_GetWindowPosition(impl_->window, &st.x, &st.y);
    SDL_GetWindowSize(impl_->window, &st.width, &st.height);
    st.maximized = (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_MAXIMIZED) != 0ULL;
    return st;
}

void UiWindow::RestorePlacementState(const WindowPlacementState& state) noexcept {
    if (impl_->window == nullptr) {
        return;
    }
    if (state.width > 0 && state.height > 0) {
        (void)SDL_SetWindowSize(impl_->window, state.width, state.height);
    }
    if (state.maximized) {
        (void)SDL_MaximizeWindow(impl_->window);
    }
    impl_->RefreshMetrics();
}

void UiWindow::MinimizeToTray() noexcept {
    if (impl_->window != nullptr) {
        (void)SDL_HideWindow(impl_->window);
    }
}

void UiWindow::ShowAndRestore() noexcept {
    if (impl_->window != nullptr) {
        (void)SDL_ShowWindow(impl_->window);
        (void)SDL_RestoreWindow(impl_->window);
        (void)SDL_RaiseWindow(impl_->window);
        impl_->RefreshMetrics();
        RequestRedraw();
    }
}

void UiWindow::ShowToast(const ToastSpec& spec) noexcept {
    if (impl_->dbus) {
        impl_->dbus->ShowToast(spec);
    }
}

void UiWindow::DismissToast(std::string_view tag) noexcept {
    if (impl_->dbus) {
        impl_->dbus->DismissToast(tag);
    }
}

void UiWindow::ShowTrayBalloon(std::string_view title, std::string_view message) noexcept {
    ShowToast(ToastSpec{.tag = "tray",
                        .title = std::string(title),
                        .body = std::string(message),
                        .launch_args = {},
                        .silent = true,
                        .buttons = {}});
}

void UiWindow::SetTrayDiscoverableChecked(bool checked) noexcept {
    if (impl_->dbus) {
        impl_->dbus->SetTrayDiscoverableChecked(checked);
    }
}

void UiWindow::SetTaskbarProgress(TaskbarProgressMode, std::uint64_t, std::uint64_t) noexcept {}

void UiWindow::SetPreventSleep(bool active) noexcept {
    if (active) {
        (void)SDL_DisableScreenSaver();
    } else {
        (void)SDL_EnableScreenSaver();
    }
    if (impl_->dbus) {
        impl_->dbus->SetPreventSleep(active);
    }
}

void UiWindow::RequestQuit() noexcept {
    g_quit_requested = true;
    PushWakeEvent();
}

bool UiWindow::IsCreated() const noexcept { return impl_->window != nullptr; }
void* UiWindow::NativeHandle() const noexcept { return impl_->window; }
int UiWindow::ClientWidth() const noexcept { return impl_->client_width; }
int UiWindow::ClientHeight() const noexcept { return impl_->client_height; }
float UiWindow::DpiScale() const noexcept { return impl_->dpi_scale; }
bool UiWindow::IsMinimized() const noexcept { return impl_->minimized; }

bool UiWindow::IsForeground() const noexcept {
    if (impl_->window == nullptr) {
        return false;
    }
    const SDL_WindowFlags f = SDL_GetWindowFlags(impl_->window);
    return (f & SDL_WINDOW_HIDDEN) == 0ULL && (f & SDL_WINDOW_MINIMIZED) == 0ULL &&
           (f & SDL_WINDOW_INPUT_FOCUS) != 0ULL;
}

void UiWindow::PickFilesAsync(std::function<void(std::vector<std::filesystem::path>)> on_done) {
    auto ctx = std::make_unique<FileDialogContext>();
    ctx->on_files = std::move(on_done);
    SDL_ShowOpenFileDialog(OnSdlFileDialogResult, ctx.release(), impl_->window, nullptr, 0, nullptr,
                           true);
}

void UiWindow::PickFolderAsync(
    std::string_view, std::function<void(std::optional<std::filesystem::path>)> on_done) {
    auto ctx = std::make_unique<FileDialogContext>();
    ctx->on_folder = std::move(on_done);
    SDL_ShowOpenFolderDialog(OnSdlFileDialogResult, ctx.release(), impl_->window, nullptr, false);
}

std::string UiWindow::GetClipboardText() const {
    char* text = SDL_GetClipboardText();
    if (text == nullptr) {
        return {};
    }
    std::string out(text);
    SDL_free(text);
    return out;
}

bool UiWindow::IsClipboardSensitive() const noexcept { return false; }

void UiWindow::SetClipboardText(std::string_view utf8) const {
    const std::string z(utf8);
    (void)SDL_SetClipboardText(z.c_str());
}

void UiWindow::OpenFileDefault(const std::filesystem::path& path) const {
    SpawnDetached("xdg-open", path.string());
}

void UiWindow::RevealInFileManager(const std::filesystem::path& path) const {
    if (!LinuxDbusService::RevealInFileManager(path)) {
        const auto parent = path.has_parent_path() ? path.parent_path() : path;
        OpenFileDefault(parent);
    }
}

void UiWindow::OpenUrlDefault(std::string_view url) const {
    SpawnDetached("xdg-open", std::string(url));
}

} // namespace pigeon
