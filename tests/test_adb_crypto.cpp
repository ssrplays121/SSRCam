#include <doctest.h>
#include <filesystem>
#include "adb/adb_crypto.h"

namespace fs = std::filesystem;

TEST_CASE("AdbCrypto key generation, reload, and signing") {
    const fs::path tmp_dir = fs::temp_directory_path() / "ssrcam_test_adb_crypto";
    std::error_code ec;
    fs::remove_all(tmp_dir, ec);

    adb::AdbCrypto crypto;
    REQUIRE(crypto.LoadOrGenerate(tmp_dir.string()));
    CHECK(fs::exists(tmp_dir / "adbkey"));
    CHECK(fs::exists(tmp_dir / "adbkey.pub"));

    const uint8_t token[20] = {1,  2,  3,  4,  5,  6,  7,  8,  9,  10,
                               11, 12, 13, 14, 15, 16, 17, 18, 19, 20};
    auto sig1 = crypto.SignToken(token, sizeof(token));
    CHECK(sig1.size() == 256);

    auto pub_wire1 = crypto.EncodePublicKeyForWire();
    CHECK_FALSE(pub_wire1.empty());
    CHECK(pub_wire1.find('@') != std::string::npos);

    // Reload persisted keypair and verify identical wire key and signature.
    adb::AdbCrypto reloaded;
    REQUIRE(reloaded.LoadOrGenerate(tmp_dir.string()));
    auto sig2 = reloaded.SignToken(token, sizeof(token));
    CHECK(sig1 == sig2);
    CHECK(reloaded.EncodePublicKeyForWire() == pub_wire1);

    fs::remove_all(tmp_dir, ec);
}
