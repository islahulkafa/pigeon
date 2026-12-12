#include "ui/platform/skia_backend.hpp"

#include <SDL3/SDL.h>

#include "include/core/SkColorSpace.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/gl/GrGLAssembleInterface.h"
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"
#include "include/gpu/ganesh/gl/GrGLDirectContext.h"
#include "include/gpu/ganesh/gl/GrGLInterface.h"
#include "include/gpu/ganesh/gl/GrGLTypes.h"

#include <iostream>

namespace pigeon {

namespace {
constexpr unsigned int kGlRgba8 = 0x8058U;
} // namespace

struct SharedGpuContext::Impl {
    SDL_GLContext gl_context{nullptr};
    sk_sp<GrDirectContext> gr_context;

    ~Impl() noexcept { Shutdown(); }

    bool EnsureInitialized(SDL_Window* window) {
        if (window == nullptr) {
            return false;
        }
        if (gl_context == nullptr) {
            gl_context = SDL_GL_CreateContext(window);
            if (gl_context == nullptr) {
                std::cerr << "Pigeon: SDL_GL_CreateContext failed: " << SDL_GetError() << "\n";
                return false;
            }
        }
        if (!SDL_GL_MakeCurrent(window, gl_context)) {
            std::cerr << "Pigeon: SDL_GL_MakeCurrent failed: " << SDL_GetError() << "\n";
            return false;
        }
        (void)SDL_GL_SetSwapInterval(1);
        if (gr_context == nullptr) {
            auto iface = GrGLMakeAssembledInterface(
                nullptr, [](void*, const char* name) -> GrGLFuncPtr {
                    return reinterpret_cast<GrGLFuncPtr>(SDL_GL_GetProcAddress(name));
                });
            if (iface == nullptr) {
                iface = GrGLMakeNativeInterface();
            }
            if (iface == nullptr) {
                std::cerr << "Pigeon: GrGLMakeAssembledInterface failed\n";
                return false;
            }
            gr_context = GrDirectContexts::MakeGL(std::move(iface));
            if (gr_context == nullptr) {
                std::cerr << "Pigeon: GrDirectContexts::MakeGL failed\n";
            }
        }
        return gr_context != nullptr;
    }

    void Shutdown() noexcept {
        if (gr_context != nullptr) {
            gr_context->abandonContext();
            gr_context.reset();
        }
        if (gl_context != nullptr) {
            SDL_GL_DestroyContext(gl_context);
            gl_context = nullptr;
        }
    }
};

SharedGpuContext::SharedGpuContext() : impl_(std::make_unique<Impl>()) {}
SharedGpuContext::~SharedGpuContext() noexcept = default;

struct UiSkiaBackend::Impl {
    SDL_Window* window{nullptr};
    int width{0};
    int height{0};
    bool initialized{false};
    std::unique_ptr<SharedGpuContext> owned_shared;
    SharedGpuContext* shared{nullptr};
    sk_sp<SkSurface> surface;

    bool CreateSurface(int w, int h) {
        if (w <= 0 || h <= 0 || shared == nullptr || shared->RawImpl()->gr_context == nullptr) {
            surface.reset();
            return false;
        }
        GrGLFramebufferInfo fb_info{};
        fb_info.fFBOID = 0;
        fb_info.fFormat = kGlRgba8;
        const auto target = GrBackendRenderTargets::MakeGL(w, h, 0, 8, fb_info);
        surface = SkSurfaces::WrapBackendRenderTarget(
            shared->RawImpl()->gr_context.get(), target, kBottomLeft_GrSurfaceOrigin,
            kRGBA_8888_SkColorType, nullptr, nullptr);
        return surface != nullptr;
    }
};

UiSkiaBackend::UiSkiaBackend() : impl_(std::make_unique<Impl>()) {}
UiSkiaBackend::~UiSkiaBackend() noexcept { Shutdown(); }

bool UiSkiaBackend::Initialize(void* native_handle, int width, int height,
                               SharedGpuContext* shared) {
    Shutdown();
    auto* win = static_cast<SDL_Window*>(native_handle);
    if (win == nullptr) {
        return false;
    }
    if (shared != nullptr) {
        impl_->shared = shared;
    } else {
        impl_->owned_shared = std::make_unique<SharedGpuContext>();
        impl_->shared = impl_->owned_shared.get();
    }
    if (!impl_->shared->RawImpl()->EnsureInitialized(win)) {
        Shutdown();
        return false;
    }
    impl_->window = win;
    int pw = width;
    int ph = height;
    (void)SDL_GetWindowSizeInPixels(win, &pw, &ph);
    impl_->width = pw > 0 ? pw : 1;
    impl_->height = ph > 0 ? ph : 1;
    impl_->initialized = true;
    return true;
}

bool UiSkiaBackend::Resize(int width, int height) {
    if (!impl_->initialized || impl_->window == nullptr) {
        return false;
    }
    int pw = width;
    int ph = height;
    (void)SDL_GetWindowSizeInPixels(impl_->window, &pw, &ph);
    impl_->width = pw > 0 ? pw : 1;
    impl_->height = ph > 0 ? ph : 1;
    impl_->surface.reset();
    return true;
}

void UiSkiaBackend::Shutdown() noexcept {
    impl_->surface.reset();
    impl_->owned_shared.reset();
    impl_->shared = nullptr;
    impl_->window = nullptr;
    impl_->width = 0;
    impl_->height = 0;
    impl_->initialized = false;
}

SkCanvas* UiSkiaBackend::BeginFrame() {
    if (!IsReady() || impl_->window == nullptr) {
        return nullptr;
    }
    if (!SDL_GL_MakeCurrent(impl_->window, impl_->shared->RawImpl()->gl_context)) {
        return nullptr;
    }
    int pw = impl_->width;
    int ph = impl_->height;
    (void)SDL_GetWindowSizeInPixels(impl_->window, &pw, &ph);
    if (pw > 0 && ph > 0 && (pw != impl_->width || ph != impl_->height)) {
        impl_->width = pw;
        impl_->height = ph;
        impl_->surface.reset();
    }
    if (impl_->surface == nullptr && !impl_->CreateSurface(impl_->width, impl_->height)) {
        return nullptr;
    }
    return impl_->surface->getCanvas();
}

bool UiSkiaBackend::EndFrame() {
    if (!IsReady() || impl_->surface == nullptr || impl_->window == nullptr) {
        return false;
    }
    impl_->shared->RawImpl()->gr_context->flushAndSubmit(impl_->surface.get(), GrSyncCpu::kNo);
    return SDL_GL_SwapWindow(impl_->window);
}

int UiSkiaBackend::Width() const noexcept { return impl_->width; }
int UiSkiaBackend::Height() const noexcept { return impl_->height; }
bool UiSkiaBackend::IsReady() const noexcept {
    return impl_->initialized && impl_->shared != nullptr &&
           impl_->shared->RawImpl()->gr_context != nullptr;
}
SharedGpuContext* UiSkiaBackend::SharedContext() const noexcept { return impl_->shared; }

} // namespace pigeon
