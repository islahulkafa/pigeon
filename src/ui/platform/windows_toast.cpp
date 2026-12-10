#include "ui/platform/windows_toast.hpp"

#include "ui/platform/com_ptr.hpp"

#include <atomic>
#include <filesystem>
#include <roapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <propvarutil.h>
#include <propkey.h>
#include <windows.data.xml.dom.h>
#include <windows.ui.notifications.h>
#include <winstring.h>

namespace pigeon {
namespace {

template <typename T> [[nodiscard]] const IID& WinRtIid() noexcept {
    return (__extension__ __uuidof(T));
}

using ABI::Windows::Data::Xml::Dom::IXmlDocument;
using ABI::Windows::Data::Xml::Dom::IXmlDocumentIO;
using ABI::Windows::UI::Notifications::IToastActivatedEventArgs;
using ABI::Windows::UI::Notifications::IToastDismissedEventArgs;
using ABI::Windows::UI::Notifications::IToastFailedEventArgs;
using ABI::Windows::UI::Notifications::IToastNotification;
using ABI::Windows::UI::Notifications::IToastNotification2;
using ABI::Windows::UI::Notifications::IToastNotificationFactory;
using ABI::Windows::UI::Notifications::IToastNotificationHistory;
using ABI::Windows::UI::Notifications::IToastNotificationManagerStatics;
using ABI::Windows::UI::Notifications::IToastNotificationManagerStatics2;
using ABI::Windows::UI::Notifications::IToastNotifier;
using ABI::Windows::UI::Notifications::ToastDismissalReason;

using ToastActivatedHandler =
    __FITypedEventHandler_2_Windows__CUI__CNotifications__CToastNotification_IInspectable;
using ToastDismissedHandler =
    __FITypedEventHandler_2_Windows__CUI__CNotifications__CToastNotification_Windows__CUI__CNotifications__CToastDismissedEventArgs;
using ToastFailedHandler =
    __FITypedEventHandler_2_Windows__CUI__CNotifications__CToastNotification_Windows__CUI__CNotifications__CToastFailedEventArgs;

[[nodiscard]] std::wstring Utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int needed =
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

[[nodiscard]] std::string WideToUtf8(std::wstring_view wide) {
    if (wide.empty()) {
        return {};
    }
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                           nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<std::size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), needed,
                        nullptr, nullptr);
    return out;
}

class HStringHandle {
public:
    HStringHandle() = default;
    explicit HStringHandle(std::wstring_view s) noexcept {
        if (!s.empty()) {
            (void)WindowsCreateString(s.data(), static_cast<UINT32>(s.size()), &str_);
        }
    }
    ~HStringHandle() noexcept { Reset(); }

    HStringHandle(const HStringHandle&) = delete;
    HStringHandle& operator=(const HStringHandle&) = delete;

    void Reset() noexcept {
        if (str_ != nullptr) {
            WindowsDeleteString(str_);
            str_ = nullptr;
        }
    }

    [[nodiscard]] HSTRING Get() const noexcept { return str_; }
    [[nodiscard]] HSTRING* Put() noexcept {
        Reset();
        return &str_;
    }

private:
    HSTRING str_{nullptr};
};

class ActivatedCallback final : public ToastActivatedHandler {
public:
    explicit ActivatedCallback(WindowsToastManager* mgr) noexcept : mgr_(mgr) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (ppv == nullptr) {
            return E_POINTER;
        }
        if (riid == IID_IUnknown || riid == IID_IAgileObject ||
            riid == WinRtIid<ToastActivatedHandler>()) {
            *ppv = static_cast<ToastActivatedHandler*>(this);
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
        const ULONG n = ref_count_.fetch_sub(1U, std::memory_order_acq_rel) - 1U;
        if (n == 0U) {
            delete this;
        }
        return n;
    }

    HRESULT STDMETHODCALLTYPE Invoke(IToastNotification*, IInspectable* args) override {
        if (args == nullptr || mgr_ == nullptr) {
            return S_OK;
        }
        ComPtr<IToastActivatedEventArgs> toast_args;
        if (SUCCEEDED(args->QueryInterface(WinRtIid<IToastActivatedEventArgs>(),
                                           toast_args.PutVoid()))) {
            HStringHandle hargs;
            if (SUCCEEDED(toast_args->get_Arguments(hargs.Put())) && hargs.Get() != nullptr) {
                UINT32 len = 0;
                const wchar_t* raw = WindowsGetStringRawBuffer(hargs.Get(), &len);
                if (raw != nullptr && len > 0U) {
                    mgr_->EnqueueActionFromCallback(WideToUtf8(std::wstring_view(raw, len)));
                }
            }
        }
        return S_OK;
    }

private:
    ~ActivatedCallback() = default;
    std::atomic<ULONG> ref_count_{1};
    WindowsToastManager* mgr_{nullptr};
};

class DismissedCallback final : public ToastDismissedHandler {
public:
    DismissedCallback(WindowsToastManager* mgr, std::string tag) noexcept
        : mgr_(mgr), tag_(std::move(tag)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (ppv == nullptr) {
            return E_POINTER;
        }
        if (riid == IID_IUnknown || riid == IID_IAgileObject ||
            riid == WinRtIid<ToastDismissedHandler>()) {
            *ppv = static_cast<ToastDismissedHandler*>(this);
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
        const ULONG n = ref_count_.fetch_sub(1U, std::memory_order_acq_rel) - 1U;
        if (n == 0U) {
            delete this;
        }
        return n;
    }

    HRESULT STDMETHODCALLTYPE Invoke(IToastNotification*, IToastDismissedEventArgs*) override {
        if (mgr_ != nullptr && !tag_.empty()) {
            mgr_->OnToastClosedFromCallback(tag_);
        }
        return S_OK;
    }

private:
    ~DismissedCallback() = default;
    std::atomic<ULONG> ref_count_{1};
    WindowsToastManager* mgr_{nullptr};
    std::string tag_;
};

class FailedCallback final : public ToastFailedHandler {
public:
    FailedCallback(WindowsToastManager* mgr, std::string tag) noexcept
        : mgr_(mgr), tag_(std::move(tag)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (ppv == nullptr) {
            return E_POINTER;
        }
        if (riid == IID_IUnknown || riid == IID_IAgileObject ||
            riid == WinRtIid<ToastFailedHandler>()) {
            *ppv = static_cast<ToastFailedHandler*>(this);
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
        const ULONG n = ref_count_.fetch_sub(1U, std::memory_order_acq_rel) - 1U;
        if (n == 0U) {
            delete this;
        }
        return n;
    }

    HRESULT STDMETHODCALLTYPE Invoke(IToastNotification*, IToastFailedEventArgs*) override {
        if (mgr_ != nullptr && !tag_.empty()) {
            mgr_->OnToastClosedFromCallback(tag_);
        }
        return S_OK;
    }

private:
    ~FailedCallback() = default;
    std::atomic<ULONG> ref_count_{1};
    WindowsToastManager* mgr_{nullptr};
    std::string tag_;
};

struct ActiveToastEntry {
    ComPtr<IToastNotification> notification;
    EventRegistrationToken activated_tok{};
    EventRegistrationToken dismissed_tok{};
    EventRegistrationToken failed_tok{};
};

} // namespace

void EnsureStartMenuShortcut(std::wstring_view aumid) noexcept {
    wchar_t exe_path[MAX_PATH]{};
    const DWORD exe_len = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    if (exe_len == 0U || exe_len >= MAX_PATH) {
        return;
    }

    PWSTR programs_dir = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Programs, 0, nullptr, &programs_dir)) ||
        programs_dir == nullptr) {
        return;
    }
    const std::filesystem::path lnk_path = std::filesystem::path(programs_dir) / L"Pigeon.lnk";
    CoTaskMemFree(programs_dir);

    std::error_code ec;
    if (std::filesystem::exists(lnk_path, ec)) {
        ComPtr<IShellLinkW> existing_link;
        ComPtr<IPersistFile> existing_pf;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_IShellLinkW, existing_link.PutVoid())) &&
            SUCCEEDED(existing_link->QueryInterface(IID_IPersistFile,
                                                    existing_pf.PutVoid())) &&
            SUCCEEDED(existing_pf->Load(lnk_path.c_str(), STGM_READ))) {
            wchar_t target[MAX_PATH]{};
            bool path_matches = false;
            if (SUCCEEDED(existing_link->GetPath(target, MAX_PATH, nullptr, SLGP_RAWPATH))) {
                path_matches = (_wcsicmp(target, exe_path) == 0);
            }
            bool aumid_matches = false;
            ComPtr<IPropertyStore> existing_ps;
            if (SUCCEEDED(existing_link->QueryInterface(IID_IPropertyStore,
                                                        existing_ps.PutVoid()))) {
                PROPVARIANT pv{};
                PropVariantInit(&pv);
                if (SUCCEEDED(existing_ps->GetValue(PKEY_AppUserModel_ID, &pv)) &&
                    pv.vt == VT_LPWSTR && pv.pwszVal != nullptr) {
                    aumid_matches = (aumid == std::wstring_view(pv.pwszVal));
                }
                PropVariantClear(&pv);
            }
            if (path_matches && aumid_matches) {
                return;
            }
        }
    }

    ComPtr<IShellLinkW> shell_link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IShellLinkW, shell_link.PutVoid()))) {
        return;
    }
    (void)shell_link->SetPath(exe_path);
    (void)shell_link->SetDescription(L"Pigeon");
    (void)shell_link->SetIconLocation(exe_path, 0);

    ComPtr<IPropertyStore> prop_store;
    if (SUCCEEDED(shell_link->QueryInterface(IID_IPropertyStore, prop_store.PutVoid()))) {
        PROPVARIANT pv{};
        PropVariantInit(&pv);
        const std::wstring aumid_str(aumid);
        if (SUCCEEDED(InitPropVariantFromString(aumid_str.c_str(), &pv))) {
            (void)prop_store->SetValue(PKEY_AppUserModel_ID, pv);
            (void)prop_store->Commit();
            PropVariantClear(&pv);
        }
    }

    ComPtr<IPersistFile> persist_file;
    if (SUCCEEDED(shell_link->QueryInterface(IID_IPersistFile, persist_file.PutVoid()))) {
        (void)persist_file->Save(lnk_path.c_str(), TRUE);
    }
}

struct WindowsToastManager::Impl {
    bool ro_initialized{false};
    ComPtr<IToastNotificationManagerStatics> mgr_statics;
    ComPtr<IToastNotifier> notifier;
    ComPtr<IToastNotificationFactory> factory;
    std::mutex active_mu;
    std::unordered_map<std::string, ActiveToastEntry> active_toasts;
};

WindowsToastManager::WindowsToastManager(HWND hwnd, UINT wake_msg, std::wstring aumid)
    : hwnd_(hwnd), wake_msg_(wake_msg), aumid_(std::move(aumid)), impl_(std::make_unique<Impl>()) {}

WindowsToastManager::~WindowsToastManager() noexcept {
    if (impl_) {
        {
            std::scoped_lock lock(impl_->active_mu);
            for (auto& [tag, entry] : impl_->active_toasts) {
                if (entry.notification) {
                    (void)entry.notification->remove_Activated(entry.activated_tok);
                    (void)entry.notification->remove_Dismissed(entry.dismissed_tok);
                    (void)entry.notification->remove_Failed(entry.failed_tok);
                }
            }
            impl_->active_toasts.clear();
        }
        impl_->factory.Reset();
        impl_->notifier.Reset();
        impl_->mgr_statics.Reset();
        if (impl_->ro_initialized) {
            RoUninitialize();
            impl_->ro_initialized = false;
        }
    }
}

bool WindowsToastManager::Initialize() noexcept {
    if (impl_->notifier) {
        return true;
    }
    const HRESULT ro_hr = RoInitialize(RO_INIT_SINGLETHREADED);
    if (SUCCEEDED(ro_hr)) {
        impl_->ro_initialized = true;
    } else if (ro_hr != RPC_E_CHANGED_MODE) {
        return false;
    }

    HStringHandle mgr_class(L"Windows.UI.Notifications.ToastNotificationManager");
    if (FAILED(RoGetActivationFactory(mgr_class.Get(),
                                      WinRtIid<IToastNotificationManagerStatics>(),
                                      impl_->mgr_statics.PutVoid()))) {
        return false;
    }

    HStringHandle aumid_hs(aumid_);
    if (FAILED(impl_->mgr_statics->CreateToastNotifierWithId(aumid_hs.Get(),
                                                             impl_->notifier.Put()))) {
        impl_->mgr_statics.Reset();
        return false;
    }

    HStringHandle toast_class(L"Windows.UI.Notifications.ToastNotification");
    if (FAILED(RoGetActivationFactory(toast_class.Get(), WinRtIid<IToastNotificationFactory>(),
                                      impl_->factory.PutVoid()))) {
        impl_->notifier.Reset();
        impl_->mgr_statics.Reset();
        return false;
    }
    return true;
}

bool WindowsToastManager::Show(const ToastSpec& spec) noexcept {
    if (!Initialize()) {
        return false;
    }

    ComPtr<IXmlDocument> xml_doc;
    HStringHandle xml_class(L"Windows.Data.Xml.Dom.XmlDocument");
    if (FAILED(RoActivateInstance(xml_class.Get(),
                                  reinterpret_cast<IInspectable**>(xml_doc.Put())))) {
        return false;
    }

    ComPtr<IXmlDocumentIO> xml_io;
    if (FAILED(xml_doc->QueryInterface(WinRtIid<IXmlDocumentIO>(), xml_io.PutVoid()))) {
        return false;
    }

    const std::wstring wide_xml = Utf8ToWide(BuildToastXml(spec));
    HStringHandle xml_hs(wide_xml);
    if (FAILED(xml_io->LoadXml(xml_hs.Get()))) {
        return false;
    }

    ComPtr<IToastNotification> notification;
    if (FAILED(impl_->factory->CreateToastNotification(xml_doc.Get(), notification.Put()))) {
        return false;
    }

    if (!spec.tag.empty()) {
        ComPtr<IToastNotification2> notif2;
        if (SUCCEEDED(notification->QueryInterface(WinRtIid<IToastNotification2>(),
                                                   notif2.PutVoid()))) {
            HStringHandle tag_hs(Utf8ToWide(spec.tag));
            HStringHandle grp_hs(L"pigeon");
            (void)notif2->put_Tag(tag_hs.Get());
            (void)notif2->put_Group(grp_hs.Get());
        }
    }

    ActiveToastEntry entry;
    entry.notification = notification;

    ComPtr<ToastActivatedHandler> act_cb;
    *act_cb.Put() = new ActivatedCallback(this);
    (void)notification->add_Activated(act_cb.Get(), &entry.activated_tok);

    ComPtr<ToastDismissedHandler> dis_cb;
    *dis_cb.Put() = new DismissedCallback(this, spec.tag);
    (void)notification->add_Dismissed(dis_cb.Get(), &entry.dismissed_tok);

    ComPtr<ToastFailedHandler> fail_cb;
    *fail_cb.Put() = new FailedCallback(this, spec.tag);
    (void)notification->add_Failed(fail_cb.Get(), &entry.failed_tok);

    if (!spec.tag.empty()) {
        std::scoped_lock lock(impl_->active_mu);
        impl_->active_toasts.insert_or_assign(spec.tag, std::move(entry));
    }

    return SUCCEEDED(impl_->notifier->Show(notification.Get()));
}

void WindowsToastManager::Dismiss(std::string_view tag) noexcept {
    if (tag.empty() || !impl_) {
        return;
    }
    {
        std::scoped_lock lock(impl_->active_mu);
        impl_->active_toasts.erase(std::string(tag));
    }
    if (!impl_->mgr_statics) {
        return;
    }
    ComPtr<IToastNotificationManagerStatics2> statics2;
    if (SUCCEEDED(impl_->mgr_statics->QueryInterface(WinRtIid<IToastNotificationManagerStatics2>(),
                                                     statics2.PutVoid()))) {
        ComPtr<IToastNotificationHistory> history;
        if (SUCCEEDED(statics2->get_History(history.Put())) && history) {
            HStringHandle tag_hs(Utf8ToWide(tag));
            HStringHandle grp_hs(L"pigeon");
            HStringHandle aumid_hs(aumid_);
            (void)history->RemoveGroupedTagWithId(tag_hs.Get(), grp_hs.Get(), aumid_hs.Get());
        }
    }
}

std::vector<std::string> WindowsToastManager::DrainPendingActions() {
    std::scoped_lock lock(action_mu_);
    std::vector<std::string> out;
    out.swap(pending_actions_);
    return out;
}

void WindowsToastManager::EnqueueActionFromCallback(std::string args) {
    {
        std::scoped_lock lock(action_mu_);
        pending_actions_.push_back(std::move(args));
    }
    if (hwnd_ != nullptr && wake_msg_ != 0U) {
        PostMessageW(hwnd_, wake_msg_, 0, 0);
    }
}

void WindowsToastManager::OnToastClosedFromCallback(const std::string& tag) {
    if (!impl_) {
        return;
    }
    std::scoped_lock lock(impl_->active_mu);
    impl_->active_toasts.erase(tag);
}

} // namespace pigeon
