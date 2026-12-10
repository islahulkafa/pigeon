#include <jni.h>

#include "core/device_info.hpp"
#include "protocol/manifest.hpp"
#include "session/session.hpp"
#include "transfer/file_sink.hpp"
#include "transfer/file_source.hpp"

#include <android/log.h>
#include <cstring>
#include <format>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace {

JavaVM* g_vm = nullptr;
std::mutex g_jni_mu;
std::shared_ptr<pigeon::Session> g_session;
jobject g_listener_ref = nullptr;
jmethodID g_on_snapshot_method = nullptr;

std::shared_ptr<pigeon::Session> AcquireSession() {
    std::scoped_lock lock(g_jni_mu);
    return g_session;
}

std::string JStringToUtf8(JNIEnv* env, jstring jstr) {
    if (jstr == nullptr) {
        return {};
    }
    const char* chars = env->GetStringUTFChars(jstr, nullptr);
    if (chars == nullptr) {
        return {};
    }
    std::string out(chars);
    env->ReleaseStringUTFChars(jstr, chars);
    return out;
}

std::optional<pigeon::Fingerprint> HexToFingerprint(std::string_view hex) {
    if (hex.size() != 64U) {
        return std::nullopt;
    }
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') {
            return c - '0';
        }
        if (c >= 'a' && c <= 'f') {
            return 10 + (c - 'a');
        }
        if (c >= 'A' && c <= 'F') {
            return 10 + (c - 'A');
        }
        return -1;
    };
    pigeon::Fingerprint fp{};
    for (std::size_t i = 0; i < 32U; ++i) {
        const int hi = nibble(hex[2U * i]);
        const int lo = nibble(hex[2U * i + 1U]);
        if (hi < 0 || lo < 0) {
            return std::nullopt;
        }
        fp[i] = static_cast<std::uint8_t>((hi << 4) | lo);
    }
    return fp;
}

std::string JsonEscape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8U);
    for (const unsigned char c : s) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (c < 0x20U) {
                out += std::format("\\u{:04x}", c);
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    return out;
}

std::string SerializeSnapshotJson(const pigeon::SessionSnapshot& s) {
    std::ostringstream oss;
    oss << "{";
    oss << "\"deviceName\":\"" << JsonEscape(s.device_name) << "\",";
    oss << "\"fingerprint\":\"" << pigeon::FingerprintToHex(s.self_fingerprint) << "\",";
    oss << "\"tcpPort\":" << s.tcp_port << ",";
    oss << "\"discoverable\":" << (s.discoverable ? "true" : "false") << ",";
    oss << "\"autoAcceptTrusted\":" << (s.auto_accept_trusted ? "true" : "false") << ",";
    oss << "\"autoCopySeq\":" << s.auto_copy_seq << ",";
    oss << "\"autoCopyText\":\"" << JsonEscape(s.auto_copy_text) << "\",";
    oss << "\"running\":" << (s.running ? "true" : "false") << ",";

    oss << "\"peers\":[";
    for (std::size_t i = 0; i < s.peers.size(); ++i) {
        if (i > 0U) {
            oss << ",";
        }
        const auto& p = s.peers[i];
        oss << "{\"fingerprint\":\"" << pigeon::FingerprintToHex(p.fingerprint) << "\","
            << "\"name\":\"" << JsonEscape(p.device_name) << "\","
            << "\"platform\":\"" << pigeon::PlatformName(p.platform) << "\","
            << "\"ip\":\"" << p.endpoint.ip.ToString() << "\","
            << "\"port\":" << p.endpoint.port << ","
            << "\"manual\":" << (p.manual ? "true" : "false") << ","
            << "\"trusted\":" << (p.trusted ? "true" : "false") << "}";
    }
    oss << "],";

    oss << "\"transfers\":[";
    for (std::size_t i = 0; i < s.transfers.size(); ++i) {
        if (i > 0U) {
            oss << ",";
        }
        const auto& t = s.transfers[i];
        oss << "{\"id\":" << t.id << ","
            << "\"direction\":" << static_cast<int>(t.direction) << ","
            << "\"peerName\":\"" << JsonEscape(t.peer_name) << "\","
            << "\"status\":" << static_cast<int>(t.status) << ","
            << "\"currentFile\":\"" << JsonEscape(t.current_file) << "\","
            << "\"fileCount\":" << t.file_count << ","
            << "\"bytesTransferred\":" << t.bytes_transferred << ","
            << "\"totalBytes\":" << t.total_bytes << ","
            << "\"speedBps\":" << static_cast<std::uint64_t>(t.speed_bps) << ","
            << "\"etaSeconds\":" << t.eta_seconds << ","
            << "\"retryAttempt\":" << t.retry_attempt << ","
            << "\"canRetry\":" << (t.can_retry ? "true" : "false") << ","
            << "\"canPause\":" << (t.can_pause ? "true" : "false") << ","
            << "\"canResume\":" << (t.can_resume ? "true" : "false") << ","
            << "\"isText\":" << (t.is_text ? "true" : "false") << ","
            << "\"textContent\":\"" << JsonEscape(t.text_content) << "\","
            << "\"primaryPath\":\"";
        if (!t.saved_paths.empty()) {
            const auto u8 = t.saved_paths.front().u8string();
            oss << JsonEscape(std::string_view(reinterpret_cast<const char*>(u8.data()), u8.size()));
        }
        oss << "\","
            << "\"error\":\"" << JsonEscape(t.error_message) << "\"}";
    }
    oss << "],";

    oss << "\"pendingRequests\":[";
    for (std::size_t i = 0; i < s.pending_requests.size(); ++i) {
        if (i > 0U) {
            oss << ",";
        }
        const auto& r = s.pending_requests[i];
        oss << "{\"requestId\":" << r.request_id << ","
            << "\"isPair\":" << (r.is_pair_request ? "true" : "false") << ","
            << "\"isText\":" << (r.is_text_request ? "true" : "false") << ","
            << "\"trusted\":" << (r.trusted ? "true" : "false") << ","
            << "\"peerName\":\"" << JsonEscape(r.peer_name) << "\","
            << "\"fingerprint\":\"" << pigeon::FingerprintToHex(r.peer_fingerprint) << "\","
            << "\"pairingCode\":\"" << JsonEscape(r.pairing_code) << "\","
            << "\"textContent\":\"" << JsonEscape(r.text_content) << "\","
            << "\"fileCount\":" << r.manifest.FileCount() << ","
            << "\"totalBytes\":" << r.manifest.TotalBytes() << ","
            << "\"files\":[";
        bool first_f = true;
        for (const auto& e : r.manifest.entries) {
            if (e.is_dir) {
                continue;
            }
            if (!first_f) {
                oss << ",";
            }
            first_f = false;
            oss << "{\"path\":\"" << JsonEscape(e.relative_path) << "\",\"size\":" << e.size << "}";
        }
        oss << "]}";
    }
    oss << "],";

    oss << "\"history\":[";
    for (std::size_t i = 0; i < s.history.size(); ++i) {
        if (i > 0U) {
            oss << ",";
        }
        const auto& h = s.history[i];
        oss << "{\"id\":" << h.id << ","
            << "\"direction\":" << static_cast<int>(h.direction) << ","
            << "\"peerName\":\"" << JsonEscape(h.peer_name) << "\","
            << "\"fileCount\":" << h.file_count << ","
            << "\"totalBytes\":" << h.total_bytes << ","
            << "\"status\":" << static_cast<int>(h.status) << ","
            << "\"isText\":" << (h.is_text ? "true" : "false") << ","
            << "\"textContent\":\"" << JsonEscape(h.text_content) << "\","
            << "\"primaryPath\":\"" << JsonEscape(h.primary_path) << "\","
            << "\"error\":\"" << JsonEscape(h.error_message) << "\"}";
    }
    oss << "],";

    oss << "\"trustedDevices\":[";
    for (std::size_t i = 0; i < s.trusted_devices.size(); ++i) {
        if (i > 0U) {
            oss << ",";
        }
        const auto& d = s.trusted_devices[i];
        oss << "{\"fingerprint\":\"" << pigeon::FingerprintToHex(d.fingerprint) << "\","
            << "\"name\":\"" << JsonEscape(d.display_name) << "\"}";
    }
    oss << "]";

    oss << "}";
    return oss.str();
}

void NotifyKotlinSnapshot() {
    if (g_vm == nullptr) {
        return;
    }
    jobject listener = nullptr;
    jmethodID mid = nullptr;
    {
        std::scoped_lock lock(g_jni_mu);
        listener = g_listener_ref;
        mid = g_on_snapshot_method;
    }
    if (listener == nullptr || mid == nullptr) {
        return;
    }

    JNIEnv* env = nullptr;
    bool attached = false;
    if (g_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_EDETACHED) {
        if (g_vm->AttachCurrentThread(&env, nullptr) != JNI_OK) {
            return;
        }
        attached = true;
    }
    if (env != nullptr) {
        env->CallVoidMethod(listener, mid);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (attached) {
        g_vm->DetachCurrentThread();
    }
}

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
    env->DeleteLocalRef(cls);

    std::shared_ptr<pigeon::Session> old_session;
    jobject old_listener = nullptr;
    {
        std::scoped_lock lock(g_jni_mu);
        old_session = std::move(g_session);
        old_listener = g_listener_ref;
        g_listener_ref = new_listener;
        g_on_snapshot_method = on_snap_mid;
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
    {
        std::scoped_lock lock(g_jni_mu);
        to_stop = std::move(g_session);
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
    const std::string json = SerializeSnapshotJson(*snap);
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
    JNIEnv* env, jobject, jstring j_device_name, jboolean j_auto_accept) {
    auto sess = AcquireSession();
    if (!sess) {
        return;
    }
    auto s = sess->Settings();
    s.device_name = JStringToUtf8(env, j_device_name);
    s.auto_accept_trusted = (j_auto_accept == JNI_TRUE);
    (void)sess->UpdateSettings(s);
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
