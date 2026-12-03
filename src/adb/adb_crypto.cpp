#include "adb_crypto.h"

#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#if defined(_WIN32)
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace adb {

namespace {

constexpr int kKeyBits = 2048;
constexpr int kRsaNumWords = kKeyBits / 32; // 64

// Newton's-iteration modular inverse mod 2^32 (n must be odd — true for any
// RSA modulus). Standard technique used by AOSP's libcrypto_utils.
uint32_t ModInverse32(uint32_t n) {
    uint32_t x = n;
    for (int i = 0; i < 4; ++i) {
        x *= 2 - n * x;
    }
    return x;
}

std::string Base64Encode(const uint8_t* data, size_t len) {
    int out_len = 4 * ((static_cast<int>(len) + 2) / 3);
    std::string out(out_len, '\0');
    int written = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(out.data()), data,
                                  static_cast<int>(len));
    out.resize(written);
    return out;
}

std::string LocalUserHost() {
    const char* user = std::getenv("USER");
    if (!user) user = std::getenv("USERNAME");
    if (!user) user = "scrcpycam";
    char host[256] = "host";
#if defined(_WIN32)
    DWORD sz = sizeof(host);
    if (!GetComputerNameA(host, &sz) || host[0] == '\0') {
        std::strcpy(host, "host");
    }
#else
    if (gethostname(host, sizeof(host) - 1) != 0 || host[0] == '\0') {
        std::strcpy(host, "host");
    }
#endif
    return std::string(user) + "@" + host;
}

} // namespace

std::string AdbCrypto::DefaultKeyDir() {
    const char* home = std::getenv("HOME");
#if defined(_WIN32)
    if (!home) home = std::getenv("USERPROFILE");
#endif
    if (!home) home = ".";
    return std::string(home) + "/.android";
}

AdbCrypto::~AdbCrypto() {
    if (pkey_) EVP_PKEY_free(pkey_);
}

bool AdbCrypto::LoadOrGenerate(const std::string& key_dir) {
    std::error_code ec;
    fs::create_directories(key_dir, ec);
    const std::string priv_path = key_dir + "/adbkey";
    const std::string pub_path = key_dir + "/adbkey.pub";

    if (fs::exists(priv_path, ec)) {
        if (LoadPrivate(priv_path)) {
            if (!fs::exists(pub_path, ec)) SaveAdbPublicKeyFile(pub_path);
            return true;
        }
    }
    return GenerateAndSave(priv_path, pub_path);
}

bool AdbCrypto::LoadPrivate(const std::string& priv_path) {
    FILE* f = fopen(priv_path.c_str(), "rb");
    if (!f) return false;
    EVP_PKEY* pkey = PEM_read_PrivateKey(f, nullptr, nullptr, nullptr);
    fclose(f);
    if (!pkey) return false;
    if (EVP_PKEY_base_id(pkey) != EVP_PKEY_RSA) {
        EVP_PKEY_free(pkey);
        return false;
    }
    if (pkey_) EVP_PKEY_free(pkey_);
    pkey_ = pkey;
    return true;
}

bool AdbCrypto::GenerateAndSave(const std::string& priv_path, const std::string& pub_path) {
    EVP_PKEY* pkey = EVP_RSA_gen(kKeyBits);
    if (!pkey) return false;

    FILE* f = fopen(priv_path.c_str(), "wb");
    if (!f) {
        EVP_PKEY_free(pkey);
        return false;
    }
    int write_ok = PEM_write_PrivateKey(f, pkey, nullptr, nullptr, 0, nullptr, nullptr);
    fclose(f);
    if (!write_ok) {
        EVP_PKEY_free(pkey);
        return false;
    }
#if !defined(_WIN32)
    chmod(priv_path.c_str(), 0600);
#endif

    if (pkey_) EVP_PKEY_free(pkey_);
    pkey_ = pkey;
    SaveAdbPublicKeyFile(pub_path);
    return true;
}

void AdbCrypto::SaveAdbPublicKeyFile(const std::string& pub_path) const {
    std::ofstream out(pub_path, std::ios::trunc);
    out << EncodePublicKeyForWire() << "\n";
}

std::vector<uint8_t> AdbCrypto::SignToken(const uint8_t* token, size_t token_len) const {
    // adbd's 20-byte AUTH(TOKEN) challenge is signed the same way the real
    // adb client does: PKCS#1 v1.5 RSA signature with SHA-1 DigestInfo prefix
    // prepended to the 20-byte token directly (no extra SHA-1 hash of token).
    if (!pkey_ || !token || token_len == 0) return {};

    EVP_PKEY_CTX* ctx = EVP_PKEY_CTX_new(pkey_, nullptr);
    if (!ctx) return {};

    std::vector<uint8_t> sig;
    if (EVP_PKEY_sign_init(ctx) > 0 &&
        EVP_PKEY_CTX_set_rsa_padding(ctx, RSA_PKCS1_PADDING) > 0 &&
        EVP_PKEY_CTX_set_signature_md(ctx, EVP_sha1()) > 0) {
        size_t sig_len = 0;
        if (EVP_PKEY_sign(ctx, nullptr, &sig_len, token, token_len) > 0 && sig_len > 0) {
            sig.resize(sig_len);
            if (EVP_PKEY_sign(ctx, sig.data(), &sig_len, token, token_len) > 0) {
                sig.resize(sig_len);
            } else {
                sig.clear();
            }
        }
    }
    EVP_PKEY_CTX_free(ctx);
    return sig;
}

std::string AdbCrypto::EncodePublicKeyForWire() const {
    if (!pkey_) return {};

    BIGNUM* n = nullptr;
    BIGNUM* e = nullptr;
    if (!EVP_PKEY_get_bn_param(pkey_, OSSL_PKEY_PARAM_RSA_N, &n) ||
        !EVP_PKEY_get_bn_param(pkey_, OSSL_PKEY_PARAM_RSA_E, &e) || !n || !e) {
        BN_free(n);
        BN_free(e);
        return {};
    }

    BN_CTX* ctx = BN_CTX_new();
    BIGNUM* r = BN_new();
    BIGNUM* rr = BN_new();
    BN_set_bit(r, 32 * kRsaNumWords); // r = 2^(32*64)
    BN_mod_sqr(rr, r, n, ctx);        // rr = r^2 mod n

    auto pack_words = [](const BIGNUM* bn, std::vector<uint32_t>& words) {
        std::vector<uint8_t> buf(kRsaNumWords * 4, 0);
        int bytes = BN_num_bytes(bn);
        if (bytes <= kRsaNumWords * 4) {
            BN_bn2bin(bn, buf.data() + (kRsaNumWords * 4 - bytes));
        }
        for (int i = 0; i < kRsaNumWords; ++i) {
            int off = kRsaNumWords * 4 - 1 - i * 4;
            words[i] = (uint32_t(buf[off - 3]) << 24) | (uint32_t(buf[off - 2]) << 16) |
                       (uint32_t(buf[off - 1]) << 8) | uint32_t(buf[off]);
        }
    };

    std::vector<uint32_t> n_words(kRsaNumWords, 0);
    std::vector<uint32_t> rr_words(kRsaNumWords, 0);
    pack_words(n, n_words);
    pack_words(rr, rr_words);

    uint64_t exp_val = BN_get_word(e);

    BN_free(r);
    BN_free(rr);
    BN_CTX_free(ctx);
    BN_free(n);
    BN_free(e);

    uint32_t n0inv = 0 - ModInverse32(n_words[0]);

#pragma pack(push, 1)
    struct AdbRSAPublicKey {
        uint32_t len;
        uint32_t n0inv;
        uint32_t n[64];
        uint32_t rr[64];
        uint32_t exponent;
    } key{};
#pragma pack(pop)

    key.len = kRsaNumWords;
    key.n0inv = n0inv;
    std::memcpy(key.n, n_words.data(), sizeof(key.n));
    std::memcpy(key.rr, rr_words.data(), sizeof(key.rr));
    key.exponent = static_cast<uint32_t>(exp_val);

    std::string b64 = Base64Encode(reinterpret_cast<const uint8_t*>(&key), sizeof(key));
    return b64 + " " + LocalUserHost();
}

} // namespace adb
