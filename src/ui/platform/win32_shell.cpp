#include "ui/platform/win32_window.hpp"

#include "ui/platform/com_ptr.hpp"
#include "ui/platform/win32_utf.hpp"

#include <cstring>
#include <ole2.h>
#include <shellapi.h>
#include <shobjidl.h>

namespace pigeon {

std::vector<std::filesystem::path> ExtractDropPaths(HDROP hdrop) {
    const UINT count = DragQueryFileW(hdrop, 0xFFFFFFFFU, nullptr, 0);
    std::vector<std::filesystem::path> paths;
    paths.reserve(count);
    for (UINT i = 0; i < count; ++i) {
        const UINT len = DragQueryFileW(hdrop, i, nullptr, 0);
        std::wstring buf(len + 1U, L'\0');
        DragQueryFileW(hdrop, i, buf.data(), len + 1U);
        buf.resize(len);
        paths.emplace_back(std::move(buf));
    }
    return paths;
}

namespace {

class PigeonDropTarget final : public IDropTarget {
public:
    PigeonDropTarget(
        HWND hwnd,
        std::function<void(std::vector<std::filesystem::path>, float, float)>& on_files,
        std::function<void(bool, std::string, float, float)>& on_drag_state) noexcept
        : hwnd_(hwnd), on_files_(on_files), on_drag_state_(on_drag_state) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (ppv == nullptr) {
            return E_POINTER;
        }
        if (riid == IID_IUnknown || riid == IID_IDropTarget) {
            *ppv = static_cast<IDropTarget*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return ref_count_.fetch_add(1U, std::memory_order_relaxed) + 1U;
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG next = ref_count_.fetch_sub(1U, std::memory_order_acq_rel) - 1U;
        if (next == 0U) {
            delete this;
        }
        return next;
    }

    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data_obj, DWORD, POINTL pt,
                                        DWORD* pdw_effect) override {
        if (pdw_effect == nullptr || data_obj == nullptr) {
            return E_INVALIDARG;
        }
        FORMATETC fmt_drop{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        if (data_obj->QueryGetData(&fmt_drop) == S_OK) {
            accept_ = true;
            *pdw_effect = DROPEFFECT_COPY;
            POINT cpt{pt.x, pt.y};
            ScreenToClient(hwnd_, &cpt);
            last_x_ = cpt.x;
            last_y_ = cpt.y;
            if (on_drag_state_) {
                on_drag_state_(true, "Drop onto a device", static_cast<float>(cpt.x),
                               static_cast<float>(cpt.y));
            }
        } else {
            accept_ = false;
            *pdw_effect = DROPEFFECT_NONE;
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL pt, DWORD* pdw_effect) override {
        if (pdw_effect == nullptr) {
            return E_INVALIDARG;
        }
        *pdw_effect = accept_ ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        if (accept_ && on_drag_state_) {
            POINT cpt{pt.x, pt.y};
            ScreenToClient(hwnd_, &cpt);
            if (cpt.x != last_x_ || cpt.y != last_y_) {
                last_x_ = cpt.x;
                last_y_ = cpt.y;
                on_drag_state_(true, "Drop onto a device", static_cast<float>(cpt.x),
                               static_cast<float>(cpt.y));
            }
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DragLeave() override {
        accept_ = false;
        if (on_drag_state_) {
            on_drag_state_(false, {}, 0.0F, 0.0F);
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data_obj, DWORD, POINTL pt,
                                   DWORD* pdw_effect) override {
        accept_ = false;
        POINT cpt{pt.x, pt.y};
        ScreenToClient(hwnd_, &cpt);
        if (on_drag_state_) {
            on_drag_state_(false, {}, static_cast<float>(cpt.x), static_cast<float>(cpt.y));
        }
        if (data_obj == nullptr || pdw_effect == nullptr) {
            return E_INVALIDARG;
        }

        FORMATETC fmt_drop{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        if (data_obj->QueryGetData(&fmt_drop) == S_OK) {
            STGMEDIUM stg{};
            if (SUCCEEDED(data_obj->GetData(&fmt_drop, &stg)) && stg.hGlobal != nullptr) {
                std::vector<std::filesystem::path> paths;
                if (const auto hdrop = static_cast<HDROP>(GlobalLock(stg.hGlobal));
                    hdrop != nullptr) {
                    paths = ExtractDropPaths(hdrop);
                    GlobalUnlock(stg.hGlobal);
                }
                ReleaseStgMedium(&stg);
                if (!paths.empty() && on_files_) {
                    on_files_(std::move(paths), static_cast<float>(cpt.x),
                              static_cast<float>(cpt.y));
                    *pdw_effect = DROPEFFECT_COPY;
                    return S_OK;
                }
            }
        }
        *pdw_effect = DROPEFFECT_NONE;
        return S_OK;
    }

private:
    std::atomic<ULONG> ref_count_{1};
    HWND hwnd_{nullptr};
    bool accept_{false};
    LONG last_x_{0};
    LONG last_y_{0};
    std::function<void(std::vector<std::filesystem::path>, float, float)>& on_files_;
    std::function<void(bool, std::string, float, float)>& on_drag_state_;
};

} // namespace

IDropTarget* CreatePigeonDropTarget(
    HWND hwnd,
    std::function<void(std::vector<std::filesystem::path>, float, float)>& on_files,
    std::function<void(bool, std::string, float, float)>& on_drag_state) {
    return new PigeonDropTarget(hwnd, on_files, on_drag_state);
}

void Win32Window::SetTaskbarProgress(TaskbarProgressMode mode, std::uint64_t completed,
                                     std::uint64_t total) noexcept {
    if (taskbar_list_ == nullptr || hwnd_ == nullptr) {
        return;
    }
    const TBPFLAG flag = (mode == TaskbarProgressMode::Normal) ? TBPF_NORMAL : TBPF_NOPROGRESS;
    if (mode == TaskbarProgressMode::Normal && total > 0ULL) {
        (void)taskbar_list_->SetProgressValue(hwnd_, completed, total);
    }
    (void)taskbar_list_->SetProgressState(hwnd_, flag);
}

std::vector<std::filesystem::path> Win32Window::OpenFilesDialog(HWND owner) {
    std::vector<std::filesystem::path> out;
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_IFileOpenDialog,
                                dialog.PutVoid()))) {
        return out;
    }
    DWORD options = 0;
    if (SUCCEEDED(dialog->GetOptions(&options))) {
        dialog->SetOptions(options | FOS_ALLOWMULTISELECT | FOS_FILEMUSTEXIST);
    }
    dialog->SetTitle(L"Select Files");
    if (FAILED(dialog->Show(owner))) {
        return out;
    }
    ComPtr<IShellItemArray> items;
    if (FAILED(dialog->GetResults(items.Put()))) {
        return out;
    }
    DWORD count = 0;
    if (FAILED(items->GetCount(&count))) {
        return out;
    }
    for (DWORD i = 0; i < count; ++i) {
        ComPtr<IShellItem> item;
        if (SUCCEEDED(items->GetItemAt(i, item.Put()))) {
            PWSTR raw_path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &raw_path)) &&
                raw_path != nullptr) {
                out.emplace_back(raw_path);
                CoTaskMemFree(raw_path);
            }
        }
    }
    return out;
}

std::optional<std::filesystem::path> Win32Window::BrowseFolderDialog(HWND owner,
                                                                     const wchar_t* title) {
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_IFileOpenDialog,
                                dialog.PutVoid()))) {
        return std::nullopt;
    }
    DWORD options = 0;
    if (SUCCEEDED(dialog->GetOptions(&options))) {
        dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST);
    }
    dialog->SetTitle(title != nullptr ? title : L"Select Folder");
    if (FAILED(dialog->Show(owner))) {
        return std::nullopt;
    }
    ComPtr<IShellItem> item;
    if (FAILED(dialog->GetResult(item.Put()))) {
        return std::nullopt;
    }
    PWSTR raw_path = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &raw_path)) || raw_path == nullptr) {
        return std::nullopt;
    }
    std::filesystem::path result(raw_path);
    CoTaskMemFree(raw_path);
    return result;
}

bool Win32Window::IsClipboardSensitive(HWND owner) noexcept {
    static const UINT fmt_exclude =
        RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
    static const UINT fmt_viewer_ignore = RegisterClipboardFormatW(L"Clipboard Viewer Ignore");
    static const UINT fmt_history = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
    static const UINT fmt_cloud = RegisterClipboardFormatW(L"CanUploadClipboardContentToCloud");

    if ((fmt_exclude != 0U && IsClipboardFormatAvailable(fmt_exclude) != FALSE) ||
        (fmt_viewer_ignore != 0U && IsClipboardFormatAvailable(fmt_viewer_ignore) != FALSE)) {
        return true;
    }

    auto is_zero_dword_format = [](UINT fmt) -> bool {
        if (fmt == 0U || IsClipboardFormatAvailable(fmt) == FALSE) {
            return false;
        }
        HANDLE h = GetClipboardData(fmt);
        if (h == nullptr) {
            return false;
        }
        bool zero = false;
        if (const auto* ptr = static_cast<const DWORD*>(GlobalLock(h)); ptr != nullptr) {
            zero = (*ptr == 0U);
            GlobalUnlock(h);
        }
        return zero;
    };

    if (!OpenClipboard(owner)) {
        return false;
    }
    const bool sensitive = is_zero_dword_format(fmt_history) || is_zero_dword_format(fmt_cloud);
    CloseClipboard();
    return sensitive;
}

std::string Win32Window::GetClipboardText(HWND owner) {
    if (!OpenClipboard(owner)) {
        return {};
    }
    std::string out;
    if (HANDLE data = GetClipboardData(CF_UNICODETEXT); data != nullptr) {
        if (const auto* wstr = static_cast<const wchar_t*>(GlobalLock(data)); wstr != nullptr) {
            out = WideToUtf8(wstr);
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    return out;
}

void Win32Window::SetClipboardText(HWND owner, std::string_view utf8) {
    if (!OpenClipboard(owner)) {
        return;
    }
    EmptyClipboard();
    const std::wstring wide = Utf8ToWide(utf8);
    const std::size_t bytes = (wide.size() + 1U) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem != nullptr) {
        void* dst = GlobalLock(mem);
        if (dst != nullptr) {
            std::memcpy(dst, wide.c_str(), bytes);
            GlobalUnlock(mem);
            SetClipboardData(CF_UNICODETEXT, mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

void Win32Window::OpenFileDefault(HWND owner, const std::filesystem::path& path) {
    if (path.empty()) {
        return;
    }
    const std::wstring wpath = path.wstring();
    ShellExecuteW(owner, L"open", wpath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void Win32Window::RevealInExplorer(HWND owner, const std::filesystem::path& path) {
    if (path.empty()) {
        return;
    }
    const std::wstring param = L"/select,\"" + path.wstring() + L"\"";
    ShellExecuteW(owner, L"open", L"explorer.exe", param.c_str(), nullptr, SW_SHOWNORMAL);
}

void Win32Window::OpenUrlDefault(HWND owner, std::string_view url) {
    while (!url.empty() &&
           (url.front() == ' ' || url.front() == '\t' || url.front() == '\r' ||
            url.front() == '\n')) {
        url.remove_prefix(1U);
    }
    while (!url.empty() &&
           (url.back() == ' ' || url.back() == '\t' || url.back() == '\r' ||
            url.back() == '\n')) {
        url.remove_suffix(1U);
    }
    if (url.size() < 8U) {
        return;
    }
    const std::wstring wurl = Utf8ToWide(url);
    ShellExecuteW(owner, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

} // namespace pigeon
