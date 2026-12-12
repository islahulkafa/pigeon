# AGENTS.md

## Tech Stack & Environment
- Language: C++23 (`CMAKE_CXX_STANDARD 23`), Clang/LLVM on Windows 10/11 (x64), Linux (desktop GUI, CLI & tests), and Android NDK 29 (Kotlin/Compose shell)
- Build System: CMake 3.22+ with Ninja (`build/`, `build-release/`, `build-asan/`)
- Compiler Flags: `-Wall -Wextra -Wpedantic -Werror` (`/W4 /WX /utf-8` on MSVC)
- Desktop UI & Layout: Win32 + Direct3D 12 (Windows) and SDL3 + OpenGL (Linux), Skia (`SK_GANESH`), headless rect layout (`window_layout.hpp`)
- Testing & Tooling: GoogleTest + CTest (`unit_tests`, `integration_tests`), `.clang-format`, `.clang-tidy`, `android` CLI

| Path | Responsibility |
| :--- | :--- |
| `src/core/`, `src/platform/` | `Result<T>`, version, sockets, pollers, files, network interfaces, thread pool |
| `src/crypto/`, `src/trust/` | SHA-256, HMAC/HKDF, ChaCha20-Poly1305, X25519, Noise XX, identity/trust stores, pairing code |
| `src/discovery/`, `src/protocol/` | UDP multicast discovery, peer registry, manifest, path sanitizer, wire codec, `SecureChannel` |
| `src/transfer/`, `src/session/` | `FileSource`/`FileSink`, `TransferSender`/`TransferReceiver`, `Session`, `SessionSnapshot` |
| `src/ui/`, `src/cli/`, `src/jni/` | Desktop UI (`pigeon`), CLI (`pigeon_cli`), Android JNI bridge (`libpigeon.so`) |
| `android/` | Kotlin + Jetpack Compose shell (minSdk 26) built via `android` CLI and Gradle |
| `tests/unit/`, `tests/integration/` | Unit tests and loopback integration tests |

## Key Commands
- Bootstrap Skia (one-time): `./scripts/bootstrap-skia.ps1` (Windows) or `./scripts/bootstrap-skia.sh` (Linux)
- Configure Debug: `cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug`
- Configure Release: `cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release`
- Configure ASan: `cmake -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DENABLE_ASAN=ON`
- Build & Test (PowerShell): `cmake --build build; if ($LASTEXITCODE -eq 0) { ctest --test-dir build --output-on-failure }; if ($LASTEXITCODE -eq 0) { cmake --build build-release }`
- Build & Test (Bash/Linux): `cmake --build build && ctest --test-dir build --output-on-failure && cmake --build build-release`
- Android Build: `cd android; ./gradlew assembleDebug assembleRelease testDebugUnitTest; cd ..`

## Boundaries
- **Always:**
  - Compile both `build` and `build-release` and pass `ctest --test-dir build --output-on-failure` before reporting completion.
  - Use RAII handles and smart pointers (`std::unique_ptr`, `std::shared_ptr`) for all OS, socket, file, and GPU resources.
  - Keep `src/ui/layout/` decoupled from Skia/Win32 in `pigeon_ui_layout` so unit tests run headless.
  - Register new `.cpp` sources in `src/CMakeLists.txt` or `tests/CMakeLists.txt` explicitly.
- **Never:**
  - Never suppress compiler warnings or remove `-Werror` / `/WX` from `cmake/CompilerWarnings.cmake`.
  - Never introduce `TODO`, `FIXME`, stub handlers, or mock bypasses in production code under `src/`.
  - Never block the UI thread on network or disk I/O; communicate via `SessionSnapshot` and `PostWake()`.
