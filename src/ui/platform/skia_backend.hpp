#pragma once

#include <memory>

#include "include/core/SkCanvas.h"

namespace pigeon {

class SharedGpuContext {
public:
    SharedGpuContext();
    ~SharedGpuContext() noexcept;

    SharedGpuContext(const SharedGpuContext&) = delete;
    SharedGpuContext& operator=(const SharedGpuContext&) = delete;

    struct Impl;
    [[nodiscard]] Impl* RawImpl() const noexcept { return impl_.get(); }

private:
    std::unique_ptr<Impl> impl_;
};

class UiSkiaBackend {
public:
    UiSkiaBackend();
    ~UiSkiaBackend() noexcept;

    UiSkiaBackend(const UiSkiaBackend&) = delete;
    UiSkiaBackend& operator=(const UiSkiaBackend&) = delete;
    UiSkiaBackend(UiSkiaBackend&&) = delete;
    UiSkiaBackend& operator=(UiSkiaBackend&&) = delete;

    bool Initialize(void* native_handle, int width, int height, SharedGpuContext* shared = nullptr);
    bool Resize(int width, int height);
    void Shutdown() noexcept;

    [[nodiscard]] SkCanvas* BeginFrame();
    bool EndFrame();

    [[nodiscard]] int Width() const noexcept;
    [[nodiscard]] int Height() const noexcept;
    [[nodiscard]] bool IsReady() const noexcept;
    [[nodiscard]] SharedGpuContext* SharedContext() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace pigeon
