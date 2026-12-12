# Getting Started

## Prerequisites

- Windows 10/11 x64 with Clang/LLVM, CMake 3.22+, Ninja, Python 3, Git
- Linux (x64/arm64) with Clang/LLVM (libstdc++ 14+ / libc++), CMake 3.22+, Ninja, Python 3, Git; for the desktop GUI also `libsdl3-dev`, `libdbus-1-dev`, `libfontconfig-dev`, `libfreetype-dev`, and `libgl-dev`
- Android SDK (`android-36`), NDK `29.0.14206865`, JDK 17, and `android` CLI

## Build Windows Desktop & CLI

```powershell
git submodule update --init --recursive
./scripts/bootstrap-skia.ps1

cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build
ctest --test-dir build --output-on-failure

cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build-release
```

Binaries are written to `build-release/src/pigeon.exe` and `build-release/src/pigeon_cli.exe`.

## Build Linux Desktop, CLI & Tests

```bash
git submodule update --init --recursive
./scripts/bootstrap-skia.sh   # optional; omit for CLI + tests only

cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build
ctest --test-dir build --output-on-failure

cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build-release
```

Binaries are written to `build-release/src/pigeon` (when Skia + SDL3 are available) and `build-release/src/pigeon_cli`. Data and trust files default to `$XDG_DATA_HOME/pigeon` (`~/.local/share/pigeon`), and received files default to `$XDG_DOWNLOAD_DIR/Pigeon` (`~/Downloads/Pigeon`).

## Build & Run Android

```powershell
cd android
.\gradlew.bat assembleDebug testDebugUnitTest
cd ..
android run --apks=android/app/build/outputs/apk/debug/app-debug.apk
```

## Firewall & Client Isolation

- Allow `pigeon.exe` on Private networks when prompted by Windows Defender Firewall (TCP ephemeral listener + UDP port `47820`). On Linux (`ufw`/`firewalld`), allow UDP `47820` and the TCP listener port.
- On networks with AP client isolation or when testing with an Android emulator, use **Add Device by IP** (and `adb forward` if using an emulator).
