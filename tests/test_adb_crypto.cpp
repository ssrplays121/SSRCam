#include <doctest.h>
#include <cstdio>
#include <filesystem>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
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

    // Verify the signature mathematically against the persisted RSA public key.
    FILE* f = std::fopen((tmp_dir / "adbkey").string().c_str(), "rb");
    REQUIRE(f != nullptr);
    EVP_PKEY* pkey = PEM_read_PrivateKey(f, nullptr, nullptr, nullptr);
    std::fclose(f);
    REQUIRE(pkey != nullptr);

    EVP_PKEY_CTX* vctx = EVP_PKEY_CTX_new(pkey, nullptr);
    REQUIRE(vctx != nullptr);
    REQUIRE(EVP_PKEY_verify_init(vctx) > 0);
    REQUIRE(EVP_PKEY_CTX_set_rsa_padding(vctx, RSA_PKCS1_PADDING) > 0);
    REQUIRE(EVP_PKEY_CTX_set_signature_md(vctx, EVP_sha1()) > 0);
    CHECK(EVP_PKEY_verify(vctx, sig1.data(), sig1.size(), token, sizeof(token)) == 1);
    EVP_PKEY_CTX_free(vctx);
    EVP_PKEY_free(pkey);

    fs::remove_all(tmp_dir, ec);
}

TEST_CASE("AdbCrypto rejects non-2048-bit RSA key and regenerates") {
    const fs::path tmp_dir = fs::temp_directory_path() / "ssrcam_test_adb_crypto_1024";
    std::error_code ec;
    fs::remove_all(tmp_dir, ec);
    fs::create_directories(tmp_dir, ec);

    EVP_PKEY* weak = EVP_RSA_gen(1024);
    REQUIRE(weak != nullptr);
    FILE* f = std::fopen((tmp_dir / "adbkey").string().c_str(), "wb");
    REQUIRE(f != nullptr);
    REQUIRE(PEM_write_PrivateKey(f, weak, nullptr, nullptr, 0, nullptr, nullptr) == 1);
    std::fclose(f);
    EVP_PKEY_free(weak);

    adb::AdbCrypto crypto;
    REQUIRE(crypto.LoadOrGenerate(tmp_dir.string()));
    const uint8_t token[20] = {5};
    auto sig = crypto.SignToken(token, sizeof(token));
    CHECK(sig.size() == 256); // regenerated as 2048-bit key

    fs::remove_all(tmp_dir, ec);
}
