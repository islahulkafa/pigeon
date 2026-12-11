#pragma once

#include "ui/platform/com_ptr.hpp"

#include <array>
#include <cstdint>
#include <memory>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d12.h>
#include <dxgi1_4.h>

#include "include/core/SkCanvas.h"
#include "include/core/SkRefCnt.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"

namespace pigeon {

class SharedD3D12Context {
public:
    SharedD3D12Context() = default;
    ~SharedD3D12Context() noexcept;

    SharedD3D12Context(const SharedD3D12Context&) = delete;
    SharedD3D12Context& operator=(const SharedD3D12Context&) = delete;

    bool Initialize();
    void Shutdown() noexcept;
    bool Recover();

    void WaitForFence(std::uint64_t val) noexcept;
    void WaitForGpuIdle() noexcept;
    [[nodiscard]] std::uint64_t SignalFence() noexcept;

    [[nodiscard]] bool IsReady() const noexcept { return initialized_ && gr_context_ != nullptr; }
    [[nodiscard]] IDXGIFactory4* Factory() const noexcept { return factory_.Get(); }
    [[nodiscard]] ID3D12CommandQueue* Queue() const noexcept { return queue_.Get(); }
    [[nodiscard]] GrDirectContext* GrContext() const noexcept { return gr_context_.get(); }

private:
    bool initialized_{false};
    ComPtr<IDXGIFactory4> factory_;
    ComPtr<IDXGIAdapter1> adapter_;
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<ID3D12Fence> fence_;
    HANDLE fence_event_{nullptr};
    std::uint64_t next_fence_value_{1};
    sk_sp<GrDirectContext> gr_context_;
};

class D3D12SkiaBackend {
public:
    static constexpr std::uint32_t kBufferCount = 3;

    D3D12SkiaBackend() = default;
    ~D3D12SkiaBackend() noexcept;

    D3D12SkiaBackend(const D3D12SkiaBackend&) = delete;
    D3D12SkiaBackend& operator=(const D3D12SkiaBackend&) = delete;
    D3D12SkiaBackend(D3D12SkiaBackend&&) = delete;
    D3D12SkiaBackend& operator=(D3D12SkiaBackend&&) = delete;

    bool Initialize(HWND hwnd, int width, int height, SharedD3D12Context* shared = nullptr);
    bool Resize(int width, int height);
    void Shutdown() noexcept;

    [[nodiscard]] SkCanvas* BeginFrame();
    bool EndFrame();

    [[nodiscard]] int Width() const noexcept { return width_; }
    [[nodiscard]] int Height() const noexcept { return height_; }
    [[nodiscard]] bool IsReady() const noexcept {
        return initialized_ && shared_ != nullptr && shared_->IsReady();
    }
    [[nodiscard]] SharedD3D12Context* SharedContext() const noexcept { return shared_; }

private:
    bool CreateSwapChainBuffers(int width, int height);
    void ReleaseSwapChainBuffers() noexcept;
    bool RecoverDevice();

    HWND hwnd_{nullptr};
    int width_{0};
    int height_{0};
    bool initialized_{false};

    std::unique_ptr<SharedD3D12Context> owned_shared_;
    SharedD3D12Context* shared_{nullptr};

    ComPtr<IDXGISwapChain3> swap_chain_;
    std::array<std::uint64_t, kBufferCount> frame_fences_{};
    std::array<ComPtr<ID3D12Resource>, kBufferCount> backbuffers_;
    std::array<sk_sp<SkSurface>, kBufferCount> surfaces_;
    std::uint32_t current_frame_index_{0};
};

} // namespace pigeon
