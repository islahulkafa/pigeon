#pragma once

#include <jni.h>
#include <unistd.h>

#include <string>
#include <vector>

namespace pigeon::jni {

class JniEnvGuard {
public:
    explicit JniEnvGuard(JavaVM* vm) noexcept : vm_(vm) {
        if (vm_ == nullptr) {
            return;
        }
        const jint status = vm_->GetEnv(reinterpret_cast<void**>(&env_), JNI_VERSION_1_6);
        if (status == JNI_EDETACHED) {
            if (vm_->AttachCurrentThread(&env_, nullptr) == JNI_OK) {
                attached_ = true;
            } else {
                env_ = nullptr;
            }
        } else if (status != JNI_OK) {
            env_ = nullptr;
        }
    }

    ~JniEnvGuard() noexcept {
        if (attached_ && vm_ != nullptr) {
            vm_->DetachCurrentThread();
        }
    }

    JniEnvGuard(const JniEnvGuard&) = delete;
    JniEnvGuard& operator=(const JniEnvGuard&) = delete;

    [[nodiscard]] JNIEnv* Env() const noexcept { return env_; }
    [[nodiscard]] explicit operator bool() const noexcept { return env_ != nullptr; }

private:
    JavaVM* vm_{nullptr};
    JNIEnv* env_{nullptr};
    bool attached_{false};
};

[[nodiscard]] inline std::string JStringToUtf8(JNIEnv* env, jstring jstr) {
    if (env == nullptr || jstr == nullptr) {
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

inline void CloseRemainingFds(const std::vector<jint>& fds, jsize start_index) noexcept {
    for (jsize i = start_index; i < static_cast<jsize>(fds.size()); ++i) {
        if (fds[static_cast<std::size_t>(i)] >= 0) {
            ::close(fds[static_cast<std::size_t>(i)]);
        }
    }
}

} // namespace pigeon::jni
