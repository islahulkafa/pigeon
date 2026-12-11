#include <gtest/gtest.h>

#include "protocol/message_codec.hpp"

#include <vector>

namespace {

TEST(MessageCodecTest, RoundTripsAllMessages) {
    pigeon::TransferManifest manifest;
    manifest.sender_name = "Alice-PC";
    manifest.entries = {
        pigeon::ManifestEntry{.relative_path = "docs", .size = 0, .is_dir = true},
        pigeon::ManifestEntry{.relative_path = "docs/report.pdf", .size = 123456, .is_dir = false},
    };

    const std::vector<pigeon::ProtocolMessage> messages = {
        pigeon::OfferMessage{.manifest = manifest},
        pigeon::AcceptMessage{},
        pigeon::AcceptMessage{.resume_hints = {pigeon::ResumeHint{
                                  .file_index = 1,
                                  .offset = 65536,
                                  .prefix_sha256 = pigeon::ComputeSha256(std::span<const std::uint8_t>{})}}},
        pigeon::DeclineMessage{.reason = "busy"},
        pigeon::FileDataMessage{.file_index = 2, .data = {1, 2, 3, 4}},
        pigeon::FileEndMessage{.file_index = 2, .sha256 = pigeon::ComputeSha256(std::span<const std::uint8_t>{})},
        pigeon::DoneMessage{},
        pigeon::CancelMessage{.reason = "user aborted"},
        pigeon::PairProposalMessage{.device_name = "Pixel"},
        pigeon::PairConfirmMessage{.accepted = true},
        pigeon::TextOfferMessage{.sender_name = "Pixel", .text = "https://example.com/hello"},
        pigeon::FileResumeMessage{.file_index = 1, .start_offset = 65536},
    };

    auto empty_accept = pigeon::EncodeMessage(pigeon::AcceptMessage{});
    ASSERT_TRUE(empty_accept.has_value());
    EXPECT_EQ(empty_accept->size(), 1U);

    for (const auto& msg : messages) {
        auto enc = pigeon::EncodeMessage(msg);
        ASSERT_TRUE(enc.has_value()) << enc.error().ToString();
        auto dec = pigeon::DecodeMessage(*enc);
        ASSERT_TRUE(dec.has_value()) << dec.error().ToString();
        EXPECT_EQ(*dec, msg);
    }
}

TEST(MessageCodecTest, RejectsOversizedAndMalformed) {
    pigeon::FileDataMessage huge{.file_index = 0,
                                 .data = std::vector<std::uint8_t>(pigeon::kMaxFileChunkBytes + 1U)};
    EXPECT_FALSE(pigeon::EncodeMessage(huge).has_value());

    // Empty frame
    EXPECT_FALSE(pigeon::DecodeMessage({}).has_value());

    // Malicious path in Offer
    pigeon::OfferMessage evil;
    evil.manifest.sender_name = "Mallory";
    evil.manifest.entries.push_back(
        pigeon::ManifestEntry{.relative_path = "../evil.txt", .size = 1, .is_dir = false});
    auto enc = pigeon::EncodeMessage(evil);
    ASSERT_TRUE(enc.has_value());
    EXPECT_FALSE(pigeon::DecodeMessage(*enc).has_value());

    pigeon::TextOfferMessage empty_txt{.sender_name = "Alice", .text = ""};
    EXPECT_FALSE(pigeon::EncodeMessage(empty_txt).has_value());

    pigeon::ClipboardSyncMessage clip{
        .sender_name = "Alice",
        .content_sha256 = pigeon::Sha256Digest{0x42U},
        .text = "https://example.com/sync",
    };
    auto clip_enc = pigeon::EncodeMessage(clip);
    ASSERT_TRUE(clip_enc.has_value());
    auto clip_dec = pigeon::DecodeMessage(*clip_enc);
    ASSERT_TRUE(clip_dec.has_value());
    ASSERT_TRUE(std::holds_alternative<pigeon::ClipboardSyncMessage>(*clip_dec));
    EXPECT_EQ(std::get<pigeon::ClipboardSyncMessage>(*clip_dec), clip);

    pigeon::ClipboardSyncMessage empty_clip{.sender_name = "Alice", .text = ""};
    EXPECT_FALSE(pigeon::EncodeMessage(empty_clip).has_value());
    pigeon::ClipboardSyncMessage huge_clip{
        .sender_name = "Alice",
        .text = std::string(pigeon::kMaxTextMessageBytes + 1U, 'a'),
    };
    EXPECT_FALSE(pigeon::EncodeMessage(huge_clip).has_value());

    EXPECT_TRUE(pigeon::IsHttpUrl("https://example.com/path?a=1"));
    EXPECT_TRUE(pigeon::IsHttpUrl("  http://192.168.1.10:8080/test\n"));
    EXPECT_FALSE(pigeon::IsHttpUrl("https://example.com two"));
    EXPECT_FALSE(pigeon::IsHttpUrl("javascript:alert(1)"));
    EXPECT_FALSE(pigeon::IsHttpUrl("hello world"));
}

} // namespace
