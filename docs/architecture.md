# Pigeon Architecture

## Module Data Flow

```mermaid
flowchart LR
    WinUI["Windows UI (Win32 + D3D12 + Skia + Yoga)"] --> Session
    CLI["pigeon_cli"] --> Session
    Kotlin["Android (Kotlin + Compose)"] --> JNI["JNI Bridge (pigeon_jni.cpp)"] --> Session
    Session["Session Coordinator & SessionSnapshot"] --> Discovery["UDP Multicast Discovery + Add-by-IP"]
    Session --> Trust["IdentityStore & TrustStore"]
    Session --> Transfer["Transfer Engine (Sender / Receiver)"]
    Transfer --> Channel["SecureChannel (Noise XX + u16 Framing)"]
    Channel --> Net["NativeSocket & Poller (Winsock2 / POSIX epoll)"]
    Discovery --> Net
    Transfer --> Files["FileSource / FileSink (Path or FD)"]
```

## Components

- **`src/core/` & `src/platform/`**: Typed `Result<T>` (`std::expected<T, Error>` with `source_location`), Win32 (`Winsock2`, `WSAPoll`, `CreateFileW`, `GetAdaptersAddresses`) and POSIX (`epoll`, `pread`/`pwrite`, `getifaddrs`) abstractions, and `ThreadPool`.
- **`src/crypto/` & `src/trust/`**: Portable constant-time SHA-256, HMAC-SHA-256, HKDF, ChaCha20-Poly1305, X25519, `Noise_XX_25519_ChaChaPoly_SHA256`, DPAPI/Keystore identity storage, atomic checksummed `TrustStore`, and 6-digit pairing codes.
- **`src/discovery/`**: UDP multicast (`239.255.42.99:47820`) across all active non-loopback IPv4 interfaces plus manual add-by-IP fallback and 15 s peer expiry.
- **`src/protocol/` & `src/transfer/`**: Length-prefixed `SecureChannel`, path traversal & Windows reserved-name sanitizer, `FileSource`/`FileSink` (path and POSIX fd variants), streaming `TransferSender` and `TransferReceiver` with `.part` atomic rename and numeric collision suffixing.
- **`src/session/`**: `Session` coordinates discovery, incoming listener, worker pool, settings, history, and publishes immutable `SessionSnapshot` objects to UI threads without blocking.
- **`src/ui/`**: Headless `pigeon_ui_layout` (Yoga, theme, table model, state) and `pigeon.exe` (Win32 + D3D12 + Skia + modal `SecondaryHost` dialogs).
- **`src/jni/` & `android/`**: JNI bridge (`libpigeon.so`) and Jetpack Compose Android shell using detached file descriptors for SAF and MediaStore I/O.
