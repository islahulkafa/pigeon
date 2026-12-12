#include "ui/app.hpp"
#include "ui/platform/platform_integration.hpp"

#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <shellapi.h>

namespace {

[[nodiscard]] std::vector<std::string> ParseCommandLineArgs() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::string> args;
    if (argv == nullptr) {
        return args;
    }
    for (int i = 1; i < argc; ++i) {
        const std::wstring_view w(argv[i]);
        const int needed = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                                               nullptr, 0, nullptr, nullptr);
        if (needed > 0) {
            std::string s(static_cast<std::size_t>(needed), '\0');
            WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), needed,
                                nullptr, nullptr);
            args.push_back(std::move(s));
        }
    }
    LocalFree(static_cast<HLOCAL>(argv));
    return args;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    const std::vector<std::string> args = ParseCommandLineArgs();
    pigeon::SingleInstanceGuard instance_guard;
    if (!instance_guard.AcquireOrForward(args)) {
        return 0;
    }

    pigeon::PigeonApp app;
    if (!app.Initialize(args)) {
        return 1;
    }
    return app.Run();
}
#else
int main(int argc, char** argv) {
    std::vector<std::string> args;
    args.reserve(argc > 1 ? static_cast<std::size_t>(argc - 1) : 0U);
    for (int i = 1; i < argc; ++i) {
        args.emplace_back(argv[i]);
    }
    pigeon::SingleInstanceGuard instance_guard;
    if (!instance_guard.AcquireOrForward(args)) {
        return 0;
    }

    pigeon::PigeonApp app;
    if (!app.Initialize(args)) {
        return 1;
    }
    return app.Run();
}
#endif
