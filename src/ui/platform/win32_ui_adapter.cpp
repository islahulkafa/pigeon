#include "ui/platform/platform_integration.hpp"
#include "ui/platform/skia_backend.hpp"
#include "ui/platform/ui_window.hpp"

#include "ui/platform/d3d12_skia_backend.hpp"
#include "ui/platform/win32_utf.hpp"
#include "ui/platform/win32_window.hpp"
#include "ui/platform/windows_integration.hpp"

namespace pigeon {

struct UiWindow::Impl {
    Win32Window win;
};

UiWindow::UiWindow() : impl_(std::make_unique<Impl>()) {}
UiWindow::~UiWindow() noexcept = default;

bool UiWindow::Create(std::string_view title, int width, int height, UiWindowCallbacks callbacks,
                      UiWindowOptions options) {
    Win32WindowOptions opts{};
    opts.is_main_window = options.is_main_window;
    opts.resizable = options.resizable;
    opts.initially_visible = options.initially_visible;
    opts.owner = options.owner != nullptr ? static_cast<HWND>(options.owner->NativeHandle()) : nullptr;
    return impl_->win.Create(Utf8ToWide(title), width, height, std::move(callbacks), opts);
}

void UiWindow::Destroy() noexcept { impl_->win.Destroy(); }
int UiWindow::RunMessageLoop() { return impl_->win.RunMessageLoop(); }
void UiWindow::RequestRedraw() noexcept { impl_->win.RequestRedraw(); }
void UiWindow::PostWake() noexcept { impl_->win.PostWake(); }
void UiWindow::ScheduleHoverTimer(std::uint32_t delay_ms) noexcept {
    impl_->win.ScheduleHoverTimer(delay_ms);
}
void UiWindow::CancelHoverTimer() noexcept { impl_->win.CancelHoverTimer(); }
void UiWindow::ResetCursorTimer(std::uint32_t interval_ms) noexcept {
    impl_->win.ResetCursorTimer(interval_ms);
}
void UiWindow::StopCursorTimer() noexcept { impl_->win.StopCursorTimer(); }
void UiWindow::SetDarkTitleBar(bool dark) noexcept { impl_->win.SetDarkTitleBar(dark); }
void UiWindow::SetCursorShape(CursorShape shape) noexcept { impl_->win.SetCursorShape(shape); }
WindowPlacementState UiWindow::GetPlacementState() const noexcept {
    return impl_->win.GetPlacementState();
}
void UiWindow::RestorePlacementState(const WindowPlacementState& state) noexcept {
    impl_->win.RestorePlacementState(state);
}
void UiWindow::MinimizeToTray() noexcept { impl_->win.MinimizeToTray(); }
void UiWindow::ShowAndRestore() noexcept { impl_->win.ShowAndRestore(); }
void UiWindow::ShowToast(const ToastSpec& spec) noexcept { impl_->win.ShowToast(spec); }
void UiWindow::DismissToast(std::string_view tag) noexcept { impl_->win.DismissToast(tag); }
void UiWindow::ShowTrayBalloon(std::string_view title, std::string_view message) noexcept {
    impl_->win.ShowTrayBalloon(Utf8ToWide(title), Utf8ToWide(message));
}
void UiWindow::SetTrayDiscoverableChecked(bool checked) noexcept {
    impl_->win.SetTrayDiscoverableChecked(checked);
}
void UiWindow::SetTaskbarProgress(TaskbarProgressMode mode, std::uint64_t completed,
                                  std::uint64_t total) noexcept {
    impl_->win.SetTaskbarProgress(mode, completed, total);
}
void UiWindow::SetPreventSleep(bool active) noexcept { impl_->win.SetPreventSleep(active); }
void UiWindow::RequestQuit() noexcept { impl_->win.RequestQuit(); }

bool UiWindow::IsCreated() const noexcept { return impl_->win.Hwnd() != nullptr; }
void* UiWindow::NativeHandle() const noexcept { return impl_->win.Hwnd(); }
int UiWindow::ClientWidth() const noexcept { return impl_->win.ClientWidth(); }
int UiWindow::ClientHeight() const noexcept { return impl_->win.ClientHeight(); }
float UiWindow::DpiScale() const noexcept { return impl_->win.DpiScale(); }
bool UiWindow::IsMinimized() const noexcept { return impl_->win.IsMinimized(); }
bool UiWindow::IsForeground() const noexcept { return impl_->win.IsForeground(); }

void UiWindow::PickFilesAsync(std::function<void(std::vector<std::filesystem::path>)> on_done) {
    auto res = Win32Window::OpenFilesDialog(impl_->win.Hwnd());
    if (on_done) {
        on_done(std::move(res));
    }
}

void UiWindow::PickFolderAsync(
    std::string_view title, std::function<void(std::optional<std::filesystem::path>)> on_done) {
    const std::wstring wtitle = Utf8ToWide(title);
    auto res = Win32Window::BrowseFolderDialog(impl_->win.Hwnd(),
                                               wtitle.empty() ? L"Select Folder" : wtitle.c_str());
    if (on_done) {
        on_done(std::move(res));
    }
}

std::string UiWindow::GetClipboardText() const {
    return Win32Window::GetClipboardText(impl_->win.Hwnd());
}
bool UiWindow::IsClipboardSensitive() const noexcept {
    return Win32Window::IsClipboardSensitive(impl_->win.Hwnd());
}
void UiWindow::SetClipboardText(std::string_view utf8) const {
    Win32Window::SetClipboardText(impl_->win.Hwnd(), utf8);
}
void UiWindow::OpenFileDefault(const std::filesystem::path& path) const {
    Win32Window::OpenFileDefault(impl_->win.Hwnd(), path);
}
void UiWindow::RevealInFileManager(const std::filesystem::path& path) const {
    Win32Window::RevealInExplorer(impl_->win.Hwnd(), path);
}
void UiWindow::OpenUrlDefault(std::string_view url) const {
    Win32Window::OpenUrlDefault(impl_->win.Hwnd(), url);
}

struct SharedGpuContext::Impl {
    SharedD3D12Context d3d;
};

SharedGpuContext::SharedGpuContext() : impl_(std::make_unique<Impl>()) {}
SharedGpuContext::~SharedGpuContext() noexcept = default;

struct UiSkiaBackend::Impl {
    D3D12SkiaBackend d3d;
    std::unique_ptr<SharedGpuContext> owned_shared;
    SharedGpuContext* shared{nullptr};
};

UiSkiaBackend::UiSkiaBackend() : impl_(std::make_unique<Impl>()) {}
UiSkiaBackend::~UiSkiaBackend() noexcept { Shutdown(); }

bool UiSkiaBackend::Initialize(void* native_handle, int width, int height,
                               SharedGpuContext* shared) {
    if (shared != nullptr) {
        impl_->shared = shared;
    } else {
        impl_->owned_shared = std::make_unique<SharedGpuContext>();
        impl_->shared = impl_->owned_shared.get();
    }
    return impl_->d3d.Initialize(static_cast<HWND>(native_handle), width, height,
                                 &impl_->shared->RawImpl()->d3d);
}

bool UiSkiaBackend::Resize(int width, int height) { return impl_->d3d.Resize(width, height); }
void UiSkiaBackend::Shutdown() noexcept { impl_->d3d.Shutdown(); }
SkCanvas* UiSkiaBackend::BeginFrame() { return impl_->d3d.BeginFrame(); }
bool UiSkiaBackend::EndFrame() { return impl_->d3d.EndFrame(); }
int UiSkiaBackend::Width() const noexcept { return impl_->d3d.Width(); }
int UiSkiaBackend::Height() const noexcept { return impl_->d3d.Height(); }
bool UiSkiaBackend::IsReady() const noexcept { return impl_->d3d.IsReady(); }
SharedGpuContext* UiSkiaBackend::SharedContext() const noexcept { return impl_->shared; }

void SetPlatformIpcHandler(std::function<void(std::vector<std::string>)>) {}

std::string_view StartAtLoginLabel() noexcept { return "Start minimized with Windows"; }
bool IsStartAtLoginEnabled() noexcept { return IsStartWithWindowsEnabled(); }
bool SetStartAtLoginEnabled(bool enabled) noexcept { return SetStartWithWindowsEnabled(enabled); }
bool SupportsContextMenuToggle() noexcept { return true; }
bool IsContextMenuEnabled() noexcept { return IsExplorerContextMenuEnabled(); }
bool SetContextMenuEnabled(bool enabled) noexcept { return SetExplorerContextMenuEnabled(enabled); }

} // namespace pigeon
