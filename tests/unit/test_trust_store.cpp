#include <gtest/gtest.h>

#include "trust/identity_store.hpp"
#include "trust/trust_store.hpp"

#include <filesystem>
#include <fstream>

namespace {

TEST(TrustStoreTest, AtomicPersistenceAndTornWriteRejection) {
    const auto dir = std::filesystem::temp_directory_path() / "pigeon_test_trust";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    const auto path = dir / "trust.dat";
    pigeon::Fingerprint fp{};
    fp.fill(0xAB);

    {
        pigeon::TrustStore store(path);
        ASSERT_TRUE(store.Load().has_value());
        EXPECT_FALSE(store.IsTrusted(fp));
        ASSERT_TRUE(store.AddOrUpdate(fp, "Pixel 9", 1700000000).has_value());
        EXPECT_TRUE(store.IsTrusted(fp));
    }

    // Reload from disk
    {
        pigeon::TrustStore store(path);
        ASSERT_TRUE(store.Load().has_value());
        EXPECT_TRUE(store.IsTrusted(fp));
        auto found = store.Find(fp);
        ASSERT_TRUE(found.has_value());
        EXPECT_EQ(found->display_name, "Pixel 9");
    }

    // Corrupt a byte to simulate torn/damaged file -> checksum fails
    {
        std::fstream fs(path, std::ios::in | std::ios::out | std::ios::binary);
        fs.seekp(10);
        char c = 0;
        fs.read(&c, 1);
        fs.seekp(10);
        c ^= 0x55;
        fs.write(&c, 1);
    }
    {
        pigeon::TrustStore store(path);
        auto load = store.Load();
        ASSERT_FALSE(load.has_value());
        EXPECT_EQ(load.error().code, pigeon::ErrorCode::HashMismatch);
    }

    // IdentityStore round-trip (DPAPI on Windows)
    {
        auto id1 = pigeon::IdentityStore::LoadOrCreate(dir);
        ASSERT_TRUE(id1.has_value()) << id1.error().ToString();
        auto id2 = pigeon::IdentityStore::LoadOrCreate(dir);
        ASSERT_TRUE(id2.has_value()) << id2.error().ToString();
        EXPECT_EQ(id1->fingerprint, id2->fingerprint);
        EXPECT_EQ(id1->keypair.public_key, id2->keypair.public_key);
    }

    std::filesystem::remove_all(dir, ec);
}

} // namespace
