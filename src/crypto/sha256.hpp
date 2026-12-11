#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace pigeon {

using Sha256Digest = std::array<std::uint8_t, 32>;

struct Sha256State {
    std::array<std::uint32_t, 8> state{};
    std::array<std::uint8_t, 64U> buffer{};
    std::uint8_t buffer_len{0};
    std::uint64_t total_bytes{0};
    [[nodiscard]] bool operator==(const Sha256State&) const = default;
};

class Sha256 {
public:
    static constexpr std::size_t kBlockSize = 64U;
    static constexpr std::size_t kDigestSize = 32U;

    Sha256() noexcept;

    void Update(std::span<const std::uint8_t> data) noexcept;
    void Update(std::span<const std::byte> data) noexcept;
    [[nodiscard]] Sha256Digest Finalize() noexcept;
    [[nodiscard]] Sha256State SaveState() const noexcept;
    [[nodiscard]] bool RestoreState(const Sha256State& saved) noexcept;
    [[nodiscard]] Sha256Digest CurrentDigest() const noexcept;

private:
    void ProcessBlock(const std::uint8_t* block) noexcept;
    void ProcessBlocks(const std::uint8_t* blocks, std::size_t block_count) noexcept;

    std::array<std::uint32_t, 8> state_{};
    std::array<std::uint8_t, kBlockSize> buffer_{};
    std::size_t buffer_len_{0};
    std::uint64_t total_bytes_{0};
};

[[nodiscard]] Sha256Digest ComputeSha256(std::span<const std::uint8_t> data) noexcept;
[[nodiscard]] Sha256Digest ComputeSha256(std::span<const std::byte> data) noexcept;

[[nodiscard]] bool ConstantTimeEqual(std::span<const std::uint8_t> a,
                                     std::span<const std::uint8_t> b) noexcept;

void SecureZero(std::span<std::uint8_t> data) noexcept;

} // namespace pigeon
