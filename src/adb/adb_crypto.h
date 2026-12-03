#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <openssl/evp.h>

namespace adb {

// Loads (or generates + persists) the 2048-bit RSA ADB key pair, normally at
// ~/.android/adbkey[.pub] — the same path adb itself uses, so a device the
// user already authorized for `adb` will recognize this client too.
class AdbCrypto {
public:
    AdbCrypto() = default;
    ~AdbCrypto();

    bool LoadOrGenerate(const std::string& key_dir = DefaultKeyDir());

    // Signs the 20-byte auth token adbd sends in the AUTH(TOKEN) message.
    // Returns a 256-byte PKCS#1-padded RSA signature (2048-bit key).
    std::vector<uint8_t> SignToken(const uint8_t* token, size_t token_len) const;

    // Encodes the public key in adb's custom RSAPublicKey wire format,
    // base64'd, with a trailing " user@host" comment — the exact blob
    // adbd expects in an AUTH(RSAPUBLICKEY) message.
    std::string EncodePublicKeyForWire() const;

    static std::string DefaultKeyDir();

private:
    bool GenerateAndSave(const std::string& priv_path, const std::string& pub_path);
    bool LoadPrivate(const std::string& priv_path);
    void SaveAdbPublicKeyFile(const std::string& pub_path) const;

    EVP_PKEY* pkey_ = nullptr;
};

} // namespace adb
