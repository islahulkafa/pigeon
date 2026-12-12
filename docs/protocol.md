# Pigeon Wire Protocol (v1)

## 1. LAN Discovery (UDP)

- Multicast group: `239.255.42.99`, UDP port `47820`.
- Datagram layout (big-endian):
  - `magic[4]`: `"PGN1"`
  - `version (u8)`: `1`
  - `type (u8)`: `0 = Announce`, `1 = Query`, `2 = Goodbye`
  - `fingerprint[32]`: `SHA-256(static_x25519_public_key)`
  - `tcp_port (u16 BE)`: listening TCP port
  - `platform (u8)`: `0 = Unknown`, `1 = Windows`, `2 = Android`, `3 = CLI`, `4 = Linux`
  - `name_len (u8)`: `0..64`
  - `name[name_len]`: sanitized UTF-8 device name
- Peers announce every 5 s and expire after 15 s without a datagram.

## 2. Encrypted Transport (TCP)

- Initiator connects to peer's TCP port and runs `Noise_XX_25519_ChaChaPoly_SHA256` (3 messages: `-> e`, `<- e, ee, s, es`, `-> s, se`), each framed with a `u16 BE` length prefix.
- Transport frames: `[u16 BE ciphertext_len][ChaCha20-Poly1305 ciphertext || 16-byte tag]`, max 65,535 bytes on wire.

## 3. Inner Messages (`[u8 type][payload]`)

| Type | Name | Payload |
| :--- | :--- | :--- |
| `0x01` | `Offer` | `sender_name` (`u16` len + UTF-8), `entry_count (u32 BE)`, entries `[rel_path, size (u64 BE), is_dir (u8)]` |
| `0x02` | `Accept` | empty, or `hint_count (u32 BE)` + hints `[file_index (u32 BE), offset (u64 BE), prefix_sha256[32]]` |
| `0x03` | `Decline` | `reason` (`u16` len + UTF-8) |
| `0x04` | `FileData` | `file_index (u32 BE)`, chunk bytes (<= 60 KiB) |
| `0x05` | `FileEnd` | `file_index (u32 BE)`, `sha256[32]` |
| `0x06` | `Done` | empty |
| `0x07` | `Cancel` | `reason` (`u16` len + UTF-8) |
| `0x08` | `PairProposal` | `device_name` (`u16` len + UTF-8) |
| `0x09` | `PairConfirm` | `accepted (u8)` (`0` or `1`) |
| `0x0A` | `Continuation` | `is_last (u8)`, chunk bytes (for large manifests) |
| `0x0B` | `TextOffer` | `sender_name` (`u16` len + UTF-8), `text` (`u16` len + UTF-8, 1..60 KiB) |
| `0x0C` | `FileResume` | `file_index (u32 BE)`, `start_offset (u64 BE)` |
| `0x0D` | `ClipboardSync` | `sender_name` (`u16` len + UTF-8), `content_sha256[32]`, `text` (`u16` len + UTF-8, 1..60 KiB) |

## 4. Pairing Code

Both sides compute `HKDF-Expand(handshake_hash, "pigeon-pair-v1", 4)`, interpret as big-endian `u32`, and take `value % 1_000_000` formatted as 6 decimal digits.
