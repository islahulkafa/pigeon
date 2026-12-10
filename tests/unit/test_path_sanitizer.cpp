#include <gtest/gtest.h>

#include "protocol/path_sanitizer.hpp"

namespace {

TEST(PathSanitizerTest, AcceptsValidRelativePaths) {
    auto a = pigeon::SanitizeRelativePath("photo.jpg");
    ASSERT_TRUE(a.has_value());
    EXPECT_EQ(*a, std::filesystem::path("photo.jpg"));

    auto b = pigeon::SanitizeRelativePath("album/2026/beach.png");
    ASSERT_TRUE(b.has_value());
    EXPECT_EQ(*b, std::filesystem::path("album") / "2026" / "beach.png");
}

TEST(PathSanitizerTest, RejectsTraversalAbsoluteAndReservedNames) {
    EXPECT_FALSE(pigeon::SanitizeRelativePath("").has_value());
    EXPECT_FALSE(pigeon::SanitizeRelativePath("..\\evil.exe").has_value());
    EXPECT_FALSE(pigeon::SanitizeRelativePath("a/../../b").has_value());
    EXPECT_FALSE(pigeon::SanitizeRelativePath("/etc/passwd").has_value());
    EXPECT_FALSE(pigeon::SanitizeRelativePath("\\Windows\\System32").has_value());
    EXPECT_FALSE(pigeon::SanitizeRelativePath("C:\\x.txt").has_value());
    EXPECT_FALSE(pigeon::SanitizeRelativePath("c:relative").has_value());
    EXPECT_FALSE(pigeon::SanitizeRelativePath("CON").has_value());
    EXPECT_FALSE(pigeon::SanitizeRelativePath("dir/con.txt").has_value());
    EXPECT_FALSE(pigeon::SanitizeRelativePath("NUL").has_value());
    EXPECT_FALSE(pigeon::SanitizeRelativePath("COM1").has_value());
    EXPECT_FALSE(pigeon::SanitizeRelativePath("LPT9.log").has_value());
    EXPECT_FALSE(pigeon::SanitizeRelativePath("dir/trailing.").has_value());
    EXPECT_FALSE(pigeon::SanitizeRelativePath("dir/trailing ").has_value());
    EXPECT_FALSE(pigeon::SanitizeRelativePath("a//b").has_value());
    EXPECT_FALSE(pigeon::SanitizeRelativePath("bad:name").has_value());
    EXPECT_FALSE(pigeon::SanitizeRelativePath("bad*name").has_value());
}

} // namespace
