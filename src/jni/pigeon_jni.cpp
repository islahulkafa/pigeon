#include <jni.h>

#include "core/device_info.hpp"
#include "core/encoding.hpp"
#include "jni/jni_env_guard.hpp"
#include "jni/jni_json.hpp"
#include "protocol/manifest.hpp"
#include "session/session.hpp"
#include "transfer/file_sink.hpp"
#include "transfer/file_source.hpp"
#include "web/web_share_server.hpp"

#include <android/log.h>
#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace {

using pigeon::jni::CloseRemainingFds;
using pigeon::jni::JniEnvGuard;
using pigeon::jni::JStringToUtf8;

JavaVM* g_vm = nullptr;
std::mutex g_jni_mu;
std::shared_ptr<pigeon::Session> g_session;
jobject g_listener_ref = nullptr;
jmethodID g_on_snapshot_method = nullptr;
jmethodID g_on_web_share_changed_method = nullptr;
jmethodID g_open_web_upload_sink_method = nullptr;
jmethodID g_commit_web_upload_sink_method = nullptr;
jmethodID g_abort_web_upload_sink_method = nullptr;
std::unique_ptr<pigeon::WebShareServer> g_web_share;

std::shared_ptr<pigeon::Session> AcquireSession() {
    std::scoped_lock lock(g_jni_mu);
    return g_session;
}

std::optional<pigeon::Fingerprint> HexToFingerprint(std::string_view hex) {
    const auto bytes = pigeon::HexDecode(hex);
    if (!bytes || bytes->size() != 32U) {
        return std::nullopt;
    }
    pigeon::Fingerprint fp{};
    std::copy_n(bytes->begin(), 32U, fp.begin());
    return fp;
}

void CallListenerVoid(jmethodID mid) noexcept {
    if (g_vm == nullptr || mid == nullptr) {
        return;
    }
    jobject listener = nullptr;
    {
        std::scoped_lock lock(g_jni_mu);
        listener = g_listener_ref;
    }
    if (listener == nullptr) {
        return;
    }
    JniEnvGuard guard(g_vm);
    if (JNIEnv* env = guard.Env(); env != nullptr) {
        env->CallVoidMethod(listener, mid);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
}

void NotifyKotlinSnapshot() {
    jmethodID mid = nullptr;
    {
        std::scoped_lock lock(g_jni_mu);
        mid = g_on_snapshot_method;
    }
    CallListenerVoid(mid);
}

void NotifyKotlinWebShareChanged() {
    jmethodID mid = nullptr;
    {
        std::scoped_lock lock(g_jni_mu);
        mid = g_on_web_share_changed_method;
    }
    CallListenerVoid(mid);
}

class AndroidWebUploadSink final : public pigeon::FileSink {
public:
    AndroidWebUploadSink(int fd_key, std::unique_ptr<pigeon::FdFileSink> inner) noexcept
        : fd_key_(fd_key), inner_(std::move(inner)) {}

    ~AndroidWebUploadSink() noexcept override {
        if (!finalized_) {
            Abort();
        }
    }

    [[nodiscard]] pigeon::Result<void> Write(std::span<const std::byte> data) override {
        return inner_->Write(data);
    }

    [[nodiscard]] pigeon::Result<std::filesystem::path> Commit() override {
        auto res = inner_->Commit();
        if (res.has_value()) {
            finalized_ = true;
            NotifySinkMethod(g_commit_web_upload_sink_method);
        }
        return res;
    }

    void Abort() noexcept override {
        if (finalized_) {
            return;
        }
        finalized_ = true;
        inner_->Abort();
        NotifySinkMethod(g_abort_web_upload_sink_method);
    }

private:
    void NotifySinkMethod(jmethodID mid) noexcept {
        if (g_vm == nullptr || mid == nullptr) {
            return;
        }
        jobject listener = nullptr;
        {
            std::scoped_lock lock(g_jni_mu);
            listener = g_listener_ref;
        }
        if (listener == nullptr) {
            return;
        }
        JniEnvGuard guard(g_vm);
        if (JNIEnv* env = guard.Env(); env != nullptr) {
            env->CallVoidMethod(listener, mid, static_cast<jint>(fd_key_));
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
        }
    }

    int fd_key_{-1};
    std::unique_ptr<pigeon::FdFileSink> inner_;
    bool finalized_{false};
};

} // namespace

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    g_vm = vm;
    return JNI_VERSION_1_6;
}

extern "C" JNIEXPORT jboolean JNICALL Java_app_pigeon_PigeonBridge_nativeStart(
    JNIEnv* env, jobject thiz, jstring j_data_dir, jstring j_download_dir, jstring j_device_name,
    jboolean j_require_external_sinks) {
    pigeon::SessionSettings s = pigeon::SessionSettings::Default();
    s.data_dir = JStringToUtf8(env, j_data_dir);
    s.download_dir = JStringToUtf8(env, j_download_dir);
    s.device_name = JStringToUtf8(env, j_device_name);
    s.platform = pigeon::DevicePlatform::Android;
    s.stay_discoverable_in_tray = false;
    s.require_external_sinks = (j_require_external_sinks == JNI_TRUE);

    const auto settings_path = s.data_dir / "settings.dat";
    std::error_code ec;
    if (std::filesystem::exists(settings_path, ec)) {
        if (auto loaded = pigeon::LoadSettings(settings_path); loaded.has_value()) {
            if (!loaded->device_name.empty()) {
                s.device_name = loaded->device_name;
            }
            s.auto_accept_trusted = loaded->auto_accept_trusted;
        }
    }

    auto new_session = std::make_shared<pigeon::Session>();
    new_session->SetWakeCallback([]() { NotifyKotlinSnapshot(); });

    jobject new_listener = env->NewGlobalRef(thiz);
    jclass cls = env->GetObjectClass(thiz);
    jmethodID on_snap_mid = env->GetMethodID(cls, "onNativeSnapshotChanged", "()V");
    jmethodID on_ws_mid = env->GetMethodID(cls, "onNativeWebShareChanged", "()V");
    jmethodID open_ws_sink_mid = env->GetMethodID(cls, "openWebUploadSink", "(Ljava/lang/String;)I");
    jmethodID commit_ws_sink_mid = env->GetMethodID(cls, "commitWebUploadSink", "(I)V");
    jmethodID abort_ws_sink_mid = env->GetMethodID(cls, "abortWebUploadSink", "(I)V");
    env->DeleteLocalRef(cls);

    std::shared_ptr<pigeon::Session> old_session;
    jobject old_listener = nullptr;
    {
        std::scoped_lock lock(g_jni_mu);
        old_session = std::move(g_session);
        old_listener = g_listener_ref;
        g_listener_ref = new_listener;
        g_on_snapshot_method = on_snap_mid;
        g_on_web_share_changed_method = on_ws_mid;
        g_open_web_upload_sink_method = open_ws_sink_mid;
        g_commit_web_upload_sink_method = commit_ws_sink_mid;
        g_abort_web_upload_sink_method = abort_ws_sink_mid;
        g_session = new_session;
    }
    if (old_session) {
        old_session->SetWakeCallback({});
        old_session->Stop();
    }
    if (old_listener != nullptr) {
        env->DeleteGlobalRef(old_listener);
    }

    auto res = new_session->Start(s);
    if (!res) {
        __android_log_print(ANDROID_LOG_ERROR, "PigeonJNI", "Session::Start failed: %s",
                            res.error().ToString().c_str());
        std::scoped_lock lock(g_jni_mu);
        if (g_session == new_session) {
            g_session.reset();
        }
        return JNI_FALSE;
    }
    return JNI_TRUE;
}

extern "C" JNIEXPORT void JNICALL Java_app_pigeon_PigeonBridge_nativeStop(JNIEnv* env, jobject) {
    std::shared_ptr<pigeon::Session> to_stop;
    std::unique_ptr<pigeon::WebShareServer> ws_stop;
    {
        std::scoped_lock lock(g_jni_mu);
        to_stop = std::move(g_session);
        ws_stop = std::move(g_web_share);
    }
    if (ws_stop) {
        ws_stop->Stop();
    }
    if (to_stop) {
        to_stop->SetWakeCallback({});
        to_stop->Stop();
    }
    jobject old_listener = nullptr;
    {
        std::scoped_lock lock(g_jni_mu);
        old_listener = g_listener_ref;
        g_listener_ref = nullptr;
        g_on_snapshot_method = nullptr;
        g_on_web_share_changed_method = nullptr;
        g_open_web_upload_sink_method = nullptr;
        g_commit_web_upload_sink_method = nullptr;
        g_abort_web_upload_sink_method = nullptr;
    }
    if (old_listener != nullptr) {
        env->DeleteGlobalRef(old_listener);
    }
}

extern "C" JNIEXPORT jstring JNICALL Java_app_pigeon_PigeonBridge_nativeSnapshotJson(JNIEnv* env,
                                                                                     jobject) {
    auto sess = AcquireSession();
    if (!sess) {
        return env->NewStringUTF("{}");
    }
    auto snap = sess->Snapshot();
    if (!snap) {
        return env->NewStringUTF("{}");
    }
    const std::string json = pigeon::jni::SerializeSnapshotJson(*snap);
    return env->NewStringUTF(json.c_str());
}

extern "C" JNIEXPORT jlong JNICALL Java_app_pigeon_PigeonBridge_nativeSendFds(
    JNIEnv* env, jobject, jstring j_ip, jint j_port, jstring j_fp_hex, jstring j_peer_name,
    jintArray j_fds, jobjectArray j_names, jlongArray j_sizes) {
    auto sess = AcquireSession();
    if (!sess) {
        return -1;
    }

    auto ip = pigeon::IpAddress::Parse(JStringToUtf8(env, j_ip));
    if (!ip) {
        return -1;
    }
    const auto fp_opt = HexToFingerprint(JStringToUtf8(env, j_fp_hex));
    const std::string peer_name = JStringToUtf8(env, j_peer_name);

    const jsize count = env->GetArrayLength(j_fds);
    if (count <= 0 || env->GetArrayLength(j_names) != count ||
        env->GetArrayLength(j_sizes) != count) {
        return -1;
    }

    std::vector<jint> fds(static_cast<std::size_t>(count));
    std::vector<jlong> sizes(static_cast<std::size_t>(count));
    env->GetIntArrayRegion(j_fds, 0, count, fds.data());
    env->GetLongArrayRegion(j_sizes, 0, count, sizes.data());

    pigeon::TransferManifest manifest;
    manifest.sender_name = sess->Settings().device_name;
    std::vector<std::unique_ptr<pigeon::FileSource>> sources;
    sources.reserve(static_cast<std::size_t>(count));

    for (jsize i = 0; i < count; ++i) {
        auto* jname = static_cast<jstring>(env->GetObjectArrayElement(j_names, i));
        const std::string rel_name = JStringToUtf8(env, jname);
        env->DeleteLocalRef(jname);

        auto src = pigeon::FdFileSource::FromOwnedFd(
            fds[static_cast<std::size_t>(i)],
            static_cast<std::uint64_t>(sizes[static_cast<std::size_t>(i)]));
        if (!src) {
            CloseRemainingFds(fds, i + 1);
            return -1;
        }
        manifest.entries.push_back(pigeon::ManifestEntry{
            .relative_path = rel_name,
            .size = src->Size(),
            .is_dir = false,
        });
        sources.push_back(std::make_unique<pigeon::FdFileSource>(std::move(*src)));
    }

    auto res = sess->SendCustomSources(pigeon::Endpoint{*ip, static_cast<std::uint16_t>(j_port)},
                                       fp_opt, peer_name, std::move(manifest), std::move(sources));
    return res.has_value() ? static_cast<jlong>(*res) : -1;
}

extern "C" JNIEXPORT jlong JNICALL Java_app_pigeon_PigeonBridge_nativeSendText(
    JNIEnv* env, jobject, jstring j_ip, jint j_port, jstring j_fp_hex, jstring j_peer_name,
    jstring j_text) {
    auto sess = AcquireSession();
    if (!sess) {
        return -1;
    }
    auto ip = pigeon::IpAddress::Parse(JStringToUtf8(env, j_ip));
    if (!ip) {
        return -1;
    }
    const auto fp_opt = HexToFingerprint(JStringToUtf8(env, j_fp_hex));
    auto res = sess->SendText(pigeon::Endpoint{*ip, static_cast<std::uint16_t>(j_port)}, fp_opt,
                              JStringToUtf8(env, j_peer_name), JStringToUtf8(env, j_text));
    return res.has_value() ? static_cast<jlong>(*res) : -1;
}

extern "C" JNIEXPORT void JNICALL Java_app_pigeon_PigeonBridge_nativeRespondTransfer(
    JNIEnv* env, jobject, jlong j_request_id, jboolean j_accept, jintArray j_sink_fds,
    jobjectArray j_display_paths) {
    auto sess = AcquireSession();
    if (!sess) {
        return;
    }
    if (j_accept != JNI_TRUE) {
        sess->RespondTransfer(static_cast<std::uint64_t>(j_request_id),
                              pigeon::ReceiveDecision::Decline("Declined on Android"));
        return;
    }

    std::vector<std::unique_ptr<pigeon::FileSink>> sinks;
    if (j_sink_fds != nullptr) {
        const jsize count = env->GetArrayLength(j_sink_fds);
        std::vector<jint> fds(static_cast<std::size_t>(count));
        env->GetIntArrayRegion(j_sink_fds, 0, count, fds.data());
        sinks.reserve(static_cast<std::size_t>(count));
        for (jsize i = 0; i < count; ++i) {
            std::string disp;
            if (j_display_paths != nullptr && i < env->GetArrayLength(j_display_paths)) {
                auto* js = static_cast<jstring>(env->GetObjectArrayElement(j_display_paths, i));
                disp = JStringToUtf8(env, js);
                env->DeleteLocalRef(js);
            }
            auto sink = pigeon::FdFileSink::FromOwnedFd(fds[static_cast<std::size_t>(i)], disp);
            if (!sink) {
                CloseRemainingFds(fds, i + 1);
                sess->RespondTransfer(static_cast<std::uint64_t>(j_request_id),
                                      pigeon::ReceiveDecision::Decline("Storage open failed"));
                return;
            }
            sinks.push_back(std::move(*sink));
        }
    }
    sess->RespondTransfer(static_cast<std::uint64_t>(j_request_id),
                          pigeon::ReceiveDecision::Accept(std::move(sinks)));
}

extern "C" JNIEXPORT void JNICALL
Java_app_pigeon_PigeonBridge_nativeCancelTransfer(JNIEnv*, jobject, jlong j_transfer_id) {
    if (auto sess = AcquireSession()) {
        sess->CancelTransfer(static_cast<std::uint64_t>(j_transfer_id));
    }
}

extern "C" JNIEXPORT jboolean JNICALL
Java_app_pigeon_PigeonBridge_nativePauseTransfer(JNIEnv*, jobject, jlong j_transfer_id) {
    if (auto sess = AcquireSession()) {
        return sess->PauseTransfer(static_cast<std::uint64_t>(j_transfer_id)).has_value()
                   ? JNI_TRUE
                   : JNI_FALSE;
    }
    return JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_app_pigeon_PigeonBridge_nativeResumeTransfer(JNIEnv*, jobject, jlong j_transfer_id) {
    if (auto sess = AcquireSession()) {
        return sess->ResumeTransfer(static_cast<std::uint64_t>(j_transfer_id)).has_value()
                   ? JNI_TRUE
                   : JNI_FALSE;
    }
    return JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_app_pigeon_PigeonBridge_nativeRetryTransfer(JNIEnv*, jobject, jlong j_transfer_id) {
    if (auto sess = AcquireSession()) {
        return sess->RetryTransfer(static_cast<std::uint64_t>(j_transfer_id)).has_value()
                   ? JNI_TRUE
                   : JNI_FALSE;
    }
    return JNI_FALSE;
}

extern "C" JNIEXPORT jlong JNICALL Java_app_pigeon_PigeonBridge_nativeRequestPair(
    JNIEnv* env, jobject, jstring j_ip, jint j_port, jstring j_peer_name) {
    auto sess = AcquireSession();
    if (!sess) {
        return -1;
    }
    auto ip = pigeon::IpAddress::Parse(JStringToUtf8(env, j_ip));
    if (!ip) {
        return -1;
    }
    auto res = sess->RequestPair(pigeon::Endpoint{*ip, static_cast<std::uint16_t>(j_port)},
                                 JStringToUtf8(env, j_peer_name));
    return res.has_value() ? static_cast<jlong>(*res) : -1;
}

extern "C" JNIEXPORT jlong JNICALL Java_app_pigeon_PigeonBridge_nativeRequestPairPinned(
    JNIEnv* env, jobject, jstring j_ip, jint j_port, jstring j_peer_name, jstring j_fp_hex) {
    auto sess = AcquireSession();
    if (!sess) {
        return -1;
    }
    auto ip = pigeon::IpAddress::Parse(JStringToUtf8(env, j_ip));
    if (!ip) {
        return -1;
    }
    const auto fp = HexToFingerprint(JStringToUtf8(env, j_fp_hex));
    auto res = sess->RequestPair(pigeon::Endpoint{*ip, static_cast<std::uint16_t>(j_port)},
                                 JStringToUtf8(env, j_peer_name), fp);
    return res.has_value() ? static_cast<jlong>(*res) : -1;
}

extern "C" JNIEXPORT void JNICALL Java_app_pigeon_PigeonBridge_nativeRespondPair(
    JNIEnv*, jobject, jlong j_request_id, jboolean j_accept) {
    if (auto sess = AcquireSession()) {
        sess->RespondPair(static_cast<std::uint64_t>(j_request_id), j_accept == JNI_TRUE);
    }
}

extern "C" JNIEXPORT void JNICALL
Java_app_pigeon_PigeonBridge_nativeRemoveTrusted(JNIEnv* env, jobject, jstring j_fp_hex) {
    auto sess = AcquireSession();
    if (!sess) {
        return;
    }
    if (auto fp = HexToFingerprint(JStringToUtf8(env, j_fp_hex)); fp.has_value()) {
        (void)sess->RemoveTrustedDevice(*fp);
    }
}

extern "C" JNIEXPORT jstring JNICALL Java_app_pigeon_PigeonBridge_nativeAddPeerByIp(
    JNIEnv* env, jobject, jstring j_ip, jint j_port, jstring j_name) {
    auto sess = AcquireSession();
    if (!sess) {
        return env->NewStringUTF("Session not started");
    }
    auto res = sess->AddPeerByIp(JStringToUtf8(env, j_ip), static_cast<std::uint16_t>(j_port),
                                 JStringToUtf8(env, j_name));
    if (!res) {
        return env->NewStringUTF(res.error().message.c_str());
    }
    return env->NewStringUTF("");
}

extern "C" JNIEXPORT jstring JNICALL Java_app_pigeon_PigeonBridge_nativeAddPeerPinned(
    JNIEnv* env, jobject, jstring j_ip, jint j_port, jstring j_name, jstring j_fp_hex) {
    auto sess = AcquireSession();
    if (!sess) {
        return env->NewStringUTF("Session not started");
    }
    const auto fp = HexToFingerprint(JStringToUtf8(env, j_fp_hex));
    auto res = sess->AddPeerByIp(JStringToUtf8(env, j_ip), static_cast<std::uint16_t>(j_port),
                                 JStringToUtf8(env, j_name), fp);
    if (!res) {
        return env->NewStringUTF(res.error().message.c_str());
    }
    return env->NewStringUTF("");
}

extern "C" JNIEXPORT void JNICALL
Java_app_pigeon_PigeonBridge_nativeSetDiscoverable(JNIEnv*, jobject, jboolean j_enabled) {
    if (auto sess = AcquireSession()) {
        sess->SetDiscoverable(j_enabled == JNI_TRUE);
    }
}

extern "C" JNIEXPORT void JNICALL Java_app_pigeon_PigeonBridge_nativeUpdateSettings(
    JNIEnv* env, jobject, jstring j_device_name, jboolean j_auto_accept,
    jboolean j_clipboard_sync, jlong j_send_limit_bps, jlong j_recv_limit_bps) {
    auto sess = AcquireSession();
    if (!sess) {
        return;
    }
    auto s = sess->Settings();
    s.device_name = JStringToUtf8(env, j_device_name);
    s.auto_accept_trusted = (j_auto_accept == JNI_TRUE);
    s.clipboard_sync_enabled = (j_clipboard_sync == JNI_TRUE);
    s.send_speed_limit_bps =
        j_send_limit_bps > 0 ? static_cast<std::uint64_t>(j_send_limit_bps) : 0ULL;
    s.receive_speed_limit_bps =
        j_recv_limit_bps > 0 ? static_cast<std::uint64_t>(j_recv_limit_bps) : 0ULL;
    (void)sess->UpdateSettings(s);
}

extern "C" JNIEXPORT jint JNICALL Java_app_pigeon_PigeonBridge_nativeBroadcastClipboard(
    JNIEnv* env, jobject, jstring j_text) {
    auto sess = AcquireSession();
    if (!sess) {
        return 0;
    }
    return static_cast<jint>(sess->BroadcastClipboard(JStringToUtf8(env, j_text)));
}

extern "C" JNIEXPORT void JNICALL Java_app_pigeon_PigeonBridge_nativeClearPartialCache(JNIEnv*,
                                                                                       jobject) {
    if (auto sess = AcquireSession()) {
        (void)sess->ClearPartialCache();
    }
}

extern "C" JNIEXPORT void JNICALL Java_app_pigeon_PigeonBridge_nativeRefreshDiscovery(JNIEnv*,
                                                                                      jobject) {
    if (auto sess = AcquireSession()) {
        sess->TriggerDiscoveryRefresh();
    }
}

extern "C" JNIEXPORT void JNICALL Java_app_pigeon_PigeonBridge_nativeClearHistory(JNIEnv*,
                                                                                  jobject) {
    if (auto sess = AcquireSession()) {
        sess->ClearHistory();
    }
}

extern "C" JNIEXPORT jboolean JNICALL Java_app_pigeon_PigeonBridge_nativeStartWebShareSend(
    JNIEnv* env, jobject, jintArray j_fds, jobjectArray j_names, jlongArray j_sizes,
    jboolean j_require_pin) {
    auto sess = AcquireSession();
    if (!sess) {
        return JNI_FALSE;
    }
    const jsize count = env->GetArrayLength(j_fds);
    if (count <= 0) {
        return JNI_FALSE;
    }
    jint* fds = env->GetIntArrayElements(j_fds, nullptr);
    jlong* sizes = env->GetLongArrayElements(j_sizes, nullptr);

    pigeon::WebShareConfig cfg;
    cfg.mode = pigeon::WebShareMode::Send;
    cfg.device_name = sess->Settings().device_name;
    cfg.download_dir = sess->Settings().download_dir;
    cfg.require_pin = (j_require_pin == JNI_TRUE);
    cfg.on_status_changed = []() { NotifyKotlinWebShareChanged(); };
    cfg.send_limiter = sess->SendLimiter();
    cfg.receive_limiter = sess->ReceiveLimiter();

    for (jsize i = 0; i < count; ++i) {
        auto jname = static_cast<jstring>(env->GetObjectArrayElement(j_names, i));
        const std::string name = JStringToUtf8(env, jname);
        env->DeleteLocalRef(jname);
        const std::uint64_t sz = sizes[i] > 0 ? static_cast<std::uint64_t>(sizes[i]) : 0U;
        auto src = pigeon::FdFileSource::FromOwnedFd(fds[i], sz);
        if (src.has_value()) {
            cfg.items.push_back(pigeon::WebShareItem{
                .relative_path = name,
                .size = src->Size(),
                .source = std::make_unique<pigeon::FdFileSource>(std::move(*src)),
            });
        }
    }
    env->ReleaseIntArrayElements(j_fds, fds, JNI_ABORT);
    env->ReleaseLongArrayElements(j_sizes, sizes, JNI_ABORT);

    if (cfg.items.empty()) {
        return JNI_FALSE;
    }

    auto srv = std::make_unique<pigeon::WebShareServer>();
    if (!srv->Start(std::move(cfg))) {
        return JNI_FALSE;
    }
    std::unique_ptr<pigeon::WebShareServer> old;
    {
        std::scoped_lock lock(g_jni_mu);
        old = std::move(g_web_share);
        g_web_share = std::move(srv);
    }
    if (old) {
        old->Stop();
    }
    NotifyKotlinWebShareChanged();
    return JNI_TRUE;
}

extern "C" JNIEXPORT jboolean JNICALL Java_app_pigeon_PigeonBridge_nativeStartWebShareReceive(
    JNIEnv*, jobject, jboolean j_require_pin) {
    auto sess = AcquireSession();
    if (!sess) {
        return JNI_FALSE;
    }
    const auto settings = sess->Settings();

    pigeon::WebShareConfig cfg;
    cfg.mode = pigeon::WebShareMode::Receive;
    cfg.device_name = settings.device_name;
    cfg.download_dir = settings.download_dir;
    cfg.require_pin = (j_require_pin == JNI_TRUE);
    cfg.on_status_changed = []() { NotifyKotlinWebShareChanged(); };
    cfg.send_limiter = sess->SendLimiter();
    cfg.receive_limiter = sess->ReceiveLimiter();

    if (settings.require_external_sinks) {
        cfg.custom_sink_factory =
            [](const std::string& filename) -> pigeon::Result<std::unique_ptr<pigeon::FileSink>> {
            if (g_vm == nullptr) {
                return pigeon::MakeError(pigeon::ErrorCode::IoError, "No JVM");
            }
            jobject listener = nullptr;
            jmethodID mid = nullptr;
            {
                std::scoped_lock lock(g_jni_mu);
                listener = g_listener_ref;
                mid = g_open_web_upload_sink_method;
            }
            if (listener == nullptr || mid == nullptr) {
                return pigeon::MakeError(pigeon::ErrorCode::IoError, "No MediaStore sink callback");
            }
            JniEnvGuard guard(g_vm);
            JNIEnv* env = guard.Env();
            if (env == nullptr) {
                return pigeon::MakeError(pigeon::ErrorCode::IoError, "AttachCurrentThread failed");
            }
            jstring jname = env->NewStringUTF(filename.c_str());
            const jint fd = env->CallIntMethod(listener, mid, jname);
            env->DeleteLocalRef(jname);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
            if (fd < 0) {
                return pigeon::MakeError(pigeon::ErrorCode::IoError, "MediaStore open failed");
            }
            auto inner = pigeon::FdFileSink::FromOwnedFd(fd, filename);
            if (!inner) {
                return std::unexpected(inner.error());
            }
            return std::make_unique<AndroidWebUploadSink>(fd, std::move(*inner));
        };
    }

    auto srv = std::make_unique<pigeon::WebShareServer>();
    if (!srv->Start(std::move(cfg))) {
        return JNI_FALSE;
    }
    std::unique_ptr<pigeon::WebShareServer> old;
    {
        std::scoped_lock lock(g_jni_mu);
        old = std::move(g_web_share);
        g_web_share = std::move(srv);
    }
    if (old) {
        old->Stop();
    }
    NotifyKotlinWebShareChanged();
    return JNI_TRUE;
}

extern "C" JNIEXPORT void JNICALL Java_app_pigeon_PigeonBridge_nativeStopWebShare(JNIEnv*,
                                                                                   jobject) {
    std::unique_ptr<pigeon::WebShareServer> old;
    {
        std::scoped_lock lock(g_jni_mu);
        old = std::move(g_web_share);
    }
    if (old) {
        old->Stop();
    }
    NotifyKotlinWebShareChanged();
}

extern "C" JNIEXPORT jstring JNICALL
Java_app_pigeon_PigeonBridge_nativeWebShareStatusJson(JNIEnv* env, jobject) {
    pigeon::WebShareStatus st{};
    {
        std::scoped_lock lock(g_jni_mu);
        if (g_web_share) {
            st = g_web_share->Status();
        }
    }
    return env->NewStringUTF(pigeon::jni::SerializeWebShareStatusJson(st).c_str());
}
