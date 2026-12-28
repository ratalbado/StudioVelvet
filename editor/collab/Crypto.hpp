#pragma once

// Encryption for online Team Create sessions, using what Windows already has (CNG).

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>

#include "editor/collab/ByteStream.hpp"

namespace velvet {

using CryptoKey = std::array<uint8_t, 32>;

bool RandomBytes(void* out, size_t size);
// Slow on purpose, so nobody can try out all codes
bool KeyFromCode(const std::string& code, CryptoKey& out);
CryptoKey DeriveKey(const CryptoKey& key, const std::string& purpose, std::span<const uint8_t> context = {});

// AES-256-GCM: hides the content, and Open() fails if anything was changed.
// The same number must never be used twice with one key.
class Cipher {
public:
    explicit Cipher(const CryptoKey& key);
    ~Cipher();
    Cipher(const Cipher&) = delete;
    Cipher& operator=(const Cipher&) = delete;

    using Nonce = std::array<uint8_t, 12>;
    static constexpr size_t kTagSize = 16;

    bool Seal(const Nonce& nonce, std::span<const uint8_t> plain, Bytes& out) const; // Appends to out
    std::optional<Bytes> Open(const Nonce& nonce, std::span<const uint8_t> sealed) const;

private:
    void* m_key = nullptr;
};

} // namespace velvet
