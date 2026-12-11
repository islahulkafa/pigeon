# Pigeon Architecture

## Module Data Flow

```mermaid
flowchart LR
    WinUI["Windows UI (Win32 + D3D12 + Skia)"] --> Session
    CLI["pigeon_cli"] --> Session
    Kotlin["Android (Kotlin + Compose)"] --> JNI["JNI Bridge (src/jni/)"] --> Session
    Session["Session Coordinator & SessionSnapshot"] --> Discovery["UDP Multicast Discovery + Add-by-IP"]
    Session --> Trust["IdentityStore & TrustStore"]
    Session --> Transfer["Transfer Engine (Sender / Receiver)"]
    Transfer --> Channel["SecureChannel (Noise XX + u16 Framing)"]
    Channel --> Net["NativeSocket & Poller (Winsock2 / POSIX epoll)"]
    Discovery --> Net
    Transfer --> Files["FileSource / FileSink (Path or FD)"]
```

## Components

- **`src/core/` & `src/platform/`**: Typed `Result<T>` (`std::expected<T, Error>` with `source_location`), shared `encoding.hpp` (hex, endian, TSV, UTF-8 path, byte formatting), `file_io.hpp` atomic file I/O, Win32 (`Winsock2`, `WSAPoll`, `CreateFileW`, `GetAdaptersAddresses`) and POSIX (`epoll`, `pread`/`pwrite`, `getifaddrs`) abstractions, and `ThreadPool`.
- **`src/crypto/` & `src/trust/`**: Portable constant-time SHA-256, HMAC-SHA-256, HKDF, ChaCha20-Poly1305, X25519, `Noise_XX_25519_ChaChaPoly_SHA256`, DPAPI/Keystore identity storage, atomic checksummed `TrustStore`, and 6-digit pairing codes.
- **`src/discovery/`**: UDP multicast (`239.255.42.99:47820`) across all active non-loopback IPv4 interfaces plus manual add-by-IP fallback and 15 s peer expiry.
- **`src/protocol/` & `src/transfer/`**: Length-prefixed `SecureChannel`, path traversal & Windows reserved-name sanitizer, `FileSource`/`FileSink` (path and POSIX fd variants), streaming `TransferSender` and `TransferReceiver` with `.part` atomic rename and numeric collision suffixing.
- **`src/session/`**: `Session` coordinates discovery, incoming listener, worker pool, settings, history, and publishes immutable `SessionSnapshot` objects to UI threads without blocking.
- **`src/ui/`**: Headless `pigeon_ui_layout` (`window_layout.hpp`, theme, table model, state) and `pigeon.exe` (Win32 + D3D12 + Skia with shared D3D12 device/queue + modal `SecondaryHost` dialogs).
- **`src/jni/` & `android/`**: Modular JNI bridge (`pigeon_jni.cpp`, `jni_json.cpp`, `jni_env_guard.hpp` -> `libpigeon.so`) and Jetpack Compose Android shell (`PigeonModels.kt`, `SnapshotParser.kt`, `PigeonFormat.kt`, split sheets/screens) using detached file descriptors for SAF and MediaStore I/O.
