# Pigeon

Cross-platform offline LAN file sharing for Windows and Android. No internet access, accounts, or cloud storage required.

## Highlights

- **Shared C++23 Core**: Discovery, Noise XX encryption, transfer engine, path sanitization, and trust store live once in `pigeon_core` (Clang/LLVM on Windows, Android NDK 29 via JNI on Android).
- **End-to-End Encrypted**: `Noise_XX_25519_ChaChaPoly_SHA256` handshake with per-device static X25519 identity keys, explicit accept prompts, and optional 6-digit pairing codes for trusted auto-accept.
- **Native Windows Desktop UI**: Direct3D 12 + Skia (`SK_GANESH`, `SK_DIRECT3D`) with headless rect layout (`pigeon_ui_layout`), drag-and-drop onto device rows, system tray discoverability, and Dark/Light themes.
- **Native Android App**: Kotlin + Jetpack Compose shell (`minSdk 26`) with Android Share Sheet integration, MediaStore `Downloads/Pigeon` saving, foreground service toggle, and heads-up Accept/Decline notifications.

## Quickstart

```powershell
git submodule update --init --recursive
./scripts/bootstrap-skia.ps1

cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build
ctest --test-dir build --output-on-failure

cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build-release
```

Build and run Android:

```powershell
cd android
.\gradlew.bat assembleDebug assembleRelease testDebugUnitTest
cd ..
android run --apks=android/app/build/outputs/apk/debug/app-debug.apk
```

## Documentation

- [Getting Started](docs/getting-started.md)
- [Architecture](docs/architecture.md)
- [Wire Protocol](docs/protocol.md)
