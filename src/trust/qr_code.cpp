#include "trust/qr_code.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>

namespace pigeon {

namespace {

struct VersionSpecM {
    int version;
    int total_codewords;
    int ec_per_block;
    int g1_blocks;
    int g1_data_cw;
    int g2_blocks;
    int g2_data_cw;

    [[nodiscard]] constexpr int TotalDataCodewords() const noexcept {
        return g1_blocks * g1_data_cw + g2_blocks * g2_data_cw;
    }
};

constexpr std::array<VersionSpecM, 10> kVersionsM{{
    {1, 26, 10, 1, 16, 0, 0},
    {2, 44, 16, 1, 28, 0, 0},
    {3, 70, 26, 1, 44, 0, 0},
    {4, 100, 18, 2, 32, 0, 0},
    {5, 134, 24, 2, 43, 0, 0},
    {6, 172, 16, 4, 27, 0, 0},
    {7, 196, 18, 4, 31, 0, 0},
    {8, 242, 22, 2, 38, 2, 39},
    {9, 292, 22, 3, 36, 2, 37},
    {10, 346, 26, 4, 43, 1, 44},
}};

[[nodiscard]] constexpr std::uint8_t GfMul(std::uint8_t x, std::uint8_t y) noexcept {
    int z = 0;
    for (int i = 7; i >= 0; --i) {
        z = (z << 1) ^ ((z >> 7) * 0x11D);
        z ^= ((y >> i) & 1) * x;
    }
    return static_cast<std::uint8_t>(z);
}

[[nodiscard]] std::vector<std::uint8_t> RsDivisor(int degree) {
    std::vector<std::uint8_t> result(static_cast<std::size_t>(degree), 0U);
    result.back() = 1U;
    std::uint8_t root = 1U;
    for (int i = 0; i < degree; ++i) {
        for (int j = 0; j < degree; ++j) {
            result[static_cast<std::size_t>(j)] =
                GfMul(result[static_cast<std::size_t>(j)], root);
            if (j + 1 < degree) {
                result[static_cast<std::size_t>(j)] ^= result[static_cast<std::size_t>(j + 1)];
            }
        }
        root = GfMul(root, 0x02U);
    }
    return result;
}

[[nodiscard]] std::vector<std::uint8_t> RsRemainder(const std::vector<std::uint8_t>& data,
                                                    const std::vector<std::uint8_t>& divisor) {
    std::vector<std::uint8_t> result(divisor.size(), 0U);
    for (const std::uint8_t b : data) {
        const std::uint8_t factor = b ^ result[0];
        std::rotate(result.begin(), result.begin() + 1, result.end());
        result.back() = 0U;
        for (std::size_t i = 0; i < divisor.size(); ++i) {
            result[i] ^= GfMul(divisor[i], factor);
        }
    }
    return result;
}

void AppendBits(std::vector<std::uint8_t>& bit_buf, std::uint32_t val, int len) {
    for (int i = len - 1; i >= 0; --i) {
        bit_buf.push_back(static_cast<std::uint8_t>((val >> i) & 1U));
    }
}

[[nodiscard]] std::vector<int> AlignmentPositions(int version) {
    if (version == 1) {
        return {};
    }
    const int num_align = version / 7 + 2;
    const int step = (version * 8 + num_align * 3 + 5) / (num_align * 4 - 4) * 2;
    std::vector<int> result{6};
    for (int pos = version * 4 + 10; static_cast<int>(result.size()) < num_align; pos -= step) {
        result.insert(result.begin() + 1, pos);
    }
    return result;
}

class QrGrid {
public:
    explicit QrGrid(int version)
        : version_(version), size_(version * 4 + 17),
          modules_(static_cast<std::size_t>(size_ * size_), 0U),
          is_function_(static_cast<std::size_t>(size_ * size_), 0U) {
        DrawFunctionPatterns();
    }

    [[nodiscard]] int Size() const noexcept { return size_; }

    void DrawCodewords(const std::vector<std::uint8_t>& data) {
        std::size_t i = 0;
        for (int right = size_ - 1; right >= 1; right -= 2) {
            if (right == 6) {
                right = 5;
            }
            for (int vert = 0; vert < size_; ++vert) {
                for (int j = 0; j < 2; ++j) {
                    const int x = right - j;
                    const bool upward = ((right + 1) & 2) == 0;
                    const int y = upward ? (size_ - 1 - vert) : vert;
                    if (!IsFunc(x, y) && i < data.size() * 8U) {
                        const bool bit = ((data[i >> 3U] >> (7U - (i & 7U))) & 1U) != 0U;
                        SetModule(x, y, bit);
                        ++i;
                    }
                }
            }
        }
    }

    [[nodiscard]] int ApplyBestMask() {
        int best_mask = 0;
        long best_penalty = std::numeric_limits<long>::max();
        for (int mask = 0; mask < 8; ++mask) {
            ApplyMask(mask);
            DrawFormatBits(mask);
            const long penalty = GetPenaltyScore();
            if (penalty < best_penalty) {
                best_mask = mask;
                best_penalty = penalty;
            }
            ApplyMask(mask);
        }
        ApplyMask(best_mask);
        DrawFormatBits(best_mask);
        return best_mask;
    }

    [[nodiscard]] QrCode ToQrCode() const {
        return QrCode{.size = size_, .modules = modules_};
    }

private:
    [[nodiscard]] std::size_t Idx(int x, int y) const noexcept {
        return static_cast<std::size_t>(y * size_ + x);
    }

    [[nodiscard]] bool GetModule(int x, int y) const noexcept {
        return modules_[Idx(x, y)] != 0U;
    }

    [[nodiscard]] bool IsFunc(int x, int y) const noexcept {
        return is_function_[Idx(x, y)] != 0U;
    }

    void SetModule(int x, int y, bool dark) noexcept {
        modules_[Idx(x, y)] = dark ? 1U : 0U;
    }

    void SetFunctionModule(int x, int y, bool dark) noexcept {
        modules_[Idx(x, y)] = dark ? 1U : 0U;
        is_function_[Idx(x, y)] = 1U;
    }

    void DrawFinderPattern(int x, int y) {
        for (int dy = -4; dy <= 4; ++dy) {
            for (int dx = -4; dx <= 4; ++dx) {
                const int xx = x + dx;
                const int yy = y + dy;
                if (xx >= 0 && xx < size_ && yy >= 0 && yy < size_) {
                    const int dist = std::max(std::abs(dx), std::abs(dy));
                    SetFunctionModule(xx, yy, dist != 2 && dist != 4);
                }
            }
        }
    }

    void DrawAlignmentPattern(int x, int y) {
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                const int dist = std::max(std::abs(dx), std::abs(dy));
                SetFunctionModule(x + dx, y + dy, dist != 1);
            }
        }
    }

    void DrawFormatBits(int mask) {
        // ECC M format bits = 0b00
        const int data = (0 << 3) | mask;
        int rem = data;
        for (int i = 0; i < 10; ++i) {
            rem = (rem << 1) ^ ((rem >> 9) * 0x537);
        }
        const int bits = ((data << 10) | rem) ^ 0x5412;

        for (int i = 0; i <= 5; ++i) {
            SetFunctionModule(8, i, ((bits >> i) & 1) != 0);
        }
        SetFunctionModule(8, 7, ((bits >> 6) & 1) != 0);
        SetFunctionModule(8, 8, ((bits >> 7) & 1) != 0);
        SetFunctionModule(7, 8, ((bits >> 8) & 1) != 0);
        for (int i = 9; i < 15; ++i) {
            SetFunctionModule(14 - i, 8, ((bits >> i) & 1) != 0);
        }

        for (int i = 0; i < 8; ++i) {
            SetFunctionModule(size_ - 1 - i, 8, ((bits >> i) & 1) != 0);
        }
        for (int i = 8; i < 15; ++i) {
            SetFunctionModule(8, size_ - 15 + i, ((bits >> i) & 1) != 0);
        }
        SetFunctionModule(8, size_ - 8, true);
    }

    void DrawVersionBits() {
        if (version_ < 7) {
            return;
        }
        int rem = version_;
        for (int i = 0; i < 12; ++i) {
            rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
        }
        const int bits = (version_ << 12) | rem;
        for (int i = 0; i < 18; ++i) {
            const bool bit = ((bits >> i) & 1) != 0;
            const int a = size_ - 11 + (i % 3);
            const int b = i / 3;
            SetFunctionModule(a, b, bit);
            SetFunctionModule(b, a, bit);
        }
    }

    void DrawFunctionPatterns() {
        for (int i = 0; i < size_; ++i) {
            SetFunctionModule(6, i, i % 2 == 0);
            SetFunctionModule(i, 6, i % 2 == 0);
        }
        DrawFinderPattern(3, 3);
        DrawFinderPattern(size_ - 4, 3);
        DrawFinderPattern(3, size_ - 4);

        const auto align_pos = AlignmentPositions(version_);
        const int num_align = static_cast<int>(align_pos.size());
        for (int i = 0; i < num_align; ++i) {
            for (int j = 0; j < num_align; ++j) {
                const bool corner = (i == 0 && j == 0) || (i == 0 && j == num_align - 1) ||
                                    (i == num_align - 1 && j == 0);
                if (!corner) {
                    DrawAlignmentPattern(align_pos[static_cast<std::size_t>(i)],
                                         align_pos[static_cast<std::size_t>(j)]);
                }
            }
        }
        DrawFormatBits(0);
        DrawVersionBits();
    }

    void ApplyMask(int mask) noexcept {
        for (int y = 0; y < size_; ++y) {
            for (int x = 0; x < size_; ++x) {
                if (IsFunc(x, y)) {
                    continue;
                }
                bool invert = false;
                switch (mask) {
                case 0:
                    invert = ((x + y) % 2) == 0;
                    break;
                case 1:
                    invert = (y % 2) == 0;
                    break;
                case 2:
                    invert = (x % 3) == 0;
                    break;
                case 3:
                    invert = ((x + y) % 3) == 0;
                    break;
                case 4:
                    invert = (((x / 3) + (y / 2)) % 2) == 0;
                    break;
                case 5:
                    invert = ((x * y) % 2 + (x * y) % 3) == 0;
                    break;
                case 6:
                    invert = (((x * y) % 2 + (x * y) % 3) % 2) == 0;
                    break;
                case 7:
                    invert = (((x + y) % 2 + (x * y) % 3) % 2) == 0;
                    break;
                default:
                    break;
                }
                if (invert) {
                    SetModule(x, y, !GetModule(x, y));
                }
            }
        }
    }

    [[nodiscard]] long FinderPenaltyCountPatterns(const std::array<int, 7>& run_history) const noexcept {
        const int n = run_history[1];
        if (n <= 0) {
            return 0;
        }
        const bool core = run_history[2] == n && run_history[3] == n * 3 &&
                          run_history[4] == n && run_history[5] == n;
        if (!core) {
            return 0;
        }
        return ((run_history[0] >= n * 4 && run_history[6] >= n) ? 1L : 0L) +
               ((run_history[6] >= n * 4 && run_history[0] >= n) ? 1L : 0L);
    }

    static void FinderPenaltyAddHistory(int current_run_len, std::array<int, 7>& run_history) noexcept {
        if (run_history[0] == 0) {
            current_run_len += 0;
        }
        for (int i = 6; i >= 1; --i) {
            run_history[static_cast<std::size_t>(i)] = run_history[static_cast<std::size_t>(i - 1)];
        }
        run_history[0] = current_run_len;
    }

    [[nodiscard]] long FinderPenaltyTerminateAndCount(bool current_run_color, int current_run_len,
                                                    std::array<int, 7>& run_history) const noexcept {
        if (current_run_color) {
            FinderPenaltyAddHistory(current_run_len, run_history);
            current_run_len = 0;
        }
        current_run_len += size_;
        FinderPenaltyAddHistory(current_run_len, run_history);
        return FinderPenaltyCountPatterns(run_history);
    }

    [[nodiscard]] long GetPenaltyScore() const noexcept {
        long result = 0;

        for (int y = 0; y < size_; ++y) {
            bool run_color = false;
            int run_x = 0;
            std::array<int, 7> run_history{};
            for (int x = 0; x < size_; ++x) {
                if (GetModule(x, y) == run_color) {
                    ++run_x;
                    if (run_x == 5) {
                        result += 3;
                    } else if (run_x > 5) {
                        result += 1;
                    }
                } else {
                    FinderPenaltyAddHistory(run_x, run_history);
                    if (!run_color) {
                        result += FinderPenaltyCountPatterns(run_history) * 40;
                    }
                    run_color = GetModule(x, y);
                    run_x = 1;
                }
            }
            result += FinderPenaltyTerminateAndCount(run_color, run_x, run_history) * 40;
        }

        for (int x = 0; x < size_; ++x) {
            bool run_color = false;
            int run_y = 0;
            std::array<int, 7> run_history{};
            for (int y = 0; y < size_; ++y) {
                if (GetModule(x, y) == run_color) {
                    ++run_y;
                    if (run_y == 5) {
                        result += 3;
                    } else if (run_y > 5) {
                        result += 1;
                    }
                } else {
                    FinderPenaltyAddHistory(run_y, run_history);
                    if (!run_color) {
                        result += FinderPenaltyCountPatterns(run_history) * 40;
                    }
                    run_color = GetModule(x, y);
                    run_y = 1;
                }
            }
            result += FinderPenaltyTerminateAndCount(run_color, run_y, run_history) * 40;
        }

        for (int y = 0; y < size_ - 1; ++y) {
            for (int x = 0; x < size_ - 1; ++x) {
                const bool c = GetModule(x, y);
                if (c == GetModule(x + 1, y) && c == GetModule(x, y + 1) &&
                    c == GetModule(x + 1, y + 1)) {
                    result += 3;
                }
            }
        }

        int dark = 0;
        for (const std::uint8_t m : modules_) {
            if (m != 0U) {
                ++dark;
            }
        }
        const int total = size_ * size_;
        const int k = (std::abs(dark * 20 - total * 10) + total - 1) / total - 1;
        result += static_cast<long>(std::max(0, k)) * 10;
        return result;
    }

    int version_;
    int size_;
    std::vector<std::uint8_t> modules_;
    std::vector<std::uint8_t> is_function_;
};

} // namespace

Result<QrCode> GenerateQrCode(std::string_view text) {
    if (text.empty()) {
        return MakeError(ErrorCode::InvalidArgument, "QR input text cannot be empty");
    }

    const VersionSpecM* chosen = nullptr;
    for (const auto& spec : kVersionsM) {
        const int count_bits = (spec.version <= 9) ? 8 : 16;
        const std::size_t total_bits = 4U + static_cast<std::size_t>(count_bits) + text.size() * 8U;
        if (total_bits <= static_cast<std::size_t>(spec.TotalDataCodewords()) * 8U) {
            chosen = &spec;
            break;
        }
    }
    if (chosen == nullptr) {
        return MakeError(ErrorCode::OutOfRange, "Text exceeds QR Version 10-M capacity (213 bytes)");
    }

    std::vector<std::uint8_t> bit_buf;
    const int data_cw = chosen->TotalDataCodewords();
    bit_buf.reserve(static_cast<std::size_t>(data_cw) * 8U);

    AppendBits(bit_buf, 0x04U, 4); // Byte mode
    AppendBits(bit_buf, static_cast<std::uint32_t>(text.size()), (chosen->version <= 9) ? 8 : 16);
    for (const unsigned char b : text) {
        AppendBits(bit_buf, b, 8);
    }

    const std::size_t cap_bits = static_cast<std::size_t>(data_cw) * 8U;
    const int term = static_cast<int>(std::min<std::size_t>(4U, cap_bits - bit_buf.size()));
    AppendBits(bit_buf, 0U, term);
    while ((bit_buf.size() % 8U) != 0U) {
        bit_buf.push_back(0U);
    }
    for (std::uint8_t pad = 0xECU; bit_buf.size() < cap_bits; pad ^= 0xECU ^ 0x11U) {
        AppendBits(bit_buf, pad, 8);
    }

    std::vector<std::uint8_t> data_bytes(static_cast<std::size_t>(data_cw), 0U);
    for (std::size_t i = 0; i < bit_buf.size(); ++i) {
        data_bytes[i >> 3U] |= static_cast<std::uint8_t>(bit_buf[i] << (7U - (i & 7U)));
    }

    // Split into RS blocks & interleave
    const int num_blocks = chosen->g1_blocks + chosen->g2_blocks;
    const auto rs_div = RsDivisor(chosen->ec_per_block);
    std::vector<std::vector<std::uint8_t>> data_blocks;
    std::vector<std::vector<std::uint8_t>> ecc_blocks;
    data_blocks.reserve(static_cast<std::size_t>(num_blocks));
    ecc_blocks.reserve(static_cast<std::size_t>(num_blocks));

    std::size_t offset = 0;
    for (int i = 0; i < num_blocks; ++i) {
        const int blk_len = (i < chosen->g1_blocks) ? chosen->g1_data_cw : chosen->g2_data_cw;
        std::vector<std::uint8_t> blk(data_bytes.begin() + static_cast<std::ptrdiff_t>(offset),
                                      data_bytes.begin() +
                                          static_cast<std::ptrdiff_t>(offset + blk_len));
        offset += static_cast<std::size_t>(blk_len);
        ecc_blocks.push_back(RsRemainder(blk, rs_div));
        data_blocks.push_back(std::move(blk));
    }

    std::vector<std::uint8_t> final_cw;
    final_cw.reserve(static_cast<std::size_t>(chosen->total_codewords));
    const int max_data_blk = std::max(chosen->g1_data_cw, chosen->g2_data_cw);
    for (int i = 0; i < max_data_blk; ++i) {
        for (int b = 0; b < num_blocks; ++b) {
            if (i < static_cast<int>(data_blocks[static_cast<std::size_t>(b)].size())) {
                final_cw.push_back(data_blocks[static_cast<std::size_t>(b)][static_cast<std::size_t>(i)]);
            }
        }
    }
    for (int i = 0; i < chosen->ec_per_block; ++i) {
        for (int b = 0; b < num_blocks; ++b) {
            final_cw.push_back(ecc_blocks[static_cast<std::size_t>(b)][static_cast<std::size_t>(i)]);
        }
    }

    QrGrid grid(chosen->version);
    grid.DrawCodewords(final_cw);
    (void)grid.ApplyBestMask();
    return grid.ToQrCode();
}

} // namespace pigeon
