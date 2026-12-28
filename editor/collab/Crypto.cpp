#include "editor/collab/Crypto.hpp"

#ifdef _WIN32
    #define WIN32_LEAN_AND_MEAN
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
    #include <bcrypt.h>
#endif

namespace velvet {

#ifdef _WIN32

namespace {
PUCHAR In(const void* p) { return static_cast<PUCHAR>(const_cast<void*>(p)); } // CNG does not change its inputs
}

bool RandomBytes(void* out, size_t size) {
    return BCRYPT_SUCCESS(BCryptGenRandom(nullptr, static_cast<PUCHAR>(out), static_cast<ULONG>(size), BCRYPT_USE_SYSTEM_PREFERRED_RNG));
}

bool KeyFromCode(const std::string& code, CryptoKey& out) {
    static constexpr char kSalt[] = "StudioVelvet Team Create v2";
    constexpr ULONGLONG kRounds = 300000;
    return BCRYPT_SUCCESS(BCryptDeriveKeyPBKDF2(BCRYPT_HMAC_SHA256_ALG_HANDLE, In(code.data()), static_cast<ULONG>(code.size()),
                                                In(kSalt), sizeof(kSalt) - 1, kRounds, out.data(), static_cast<ULONG>(out.size()), 0));
}

CryptoKey DeriveKey(const CryptoKey& key, const std::string& purpose, std::span<const uint8_t> context) {
    Bytes input(purpose.begin(), purpose.end());
    input.push_back(0);
    input.insert(input.end(), context.begin(), context.end());
    CryptoKey out{};
    if (!BCRYPT_SUCCESS(BCryptHash(BCRYPT_HMAC_SHA256_ALG_HANDLE, In(key.data()), static_cast<ULONG>(key.size()),
                                   input.data(), static_cast<ULONG>(input.size()), out.data(), static_cast<ULONG>(out.size())))) {
        RandomBytes(out.data(), out.size()); // Never continue with a known key: nothing will decrypt instead
    }
    return out;
}

Cipher::Cipher(const CryptoKey& key) {
    BCRYPT_KEY_HANDLE handle = nullptr;
    if (BCRYPT_SUCCESS(BCryptGenerateSymmetricKey(BCRYPT_AES_GCM_ALG_HANDLE, &handle, nullptr, 0, In(key.data()), static_cast<ULONG>(key.size()), 0))) m_key = handle;
}

Cipher::~Cipher() { if (m_key) BCryptDestroyKey(m_key); }

bool Cipher::Seal(const Nonce& nonce, std::span<const uint8_t> plain, Bytes& out) const {
    if (!m_key) return false;
    const size_t at = out.size();
    out.resize(at + plain.size() + kTagSize);
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = In(nonce.data());
    info.cbNonce = static_cast<ULONG>(nonce.size());
    info.pbTag = out.data() + at + plain.size();
    info.cbTag = kTagSize;
    ULONG written = 0;
    const bool ok = BCRYPT_SUCCESS(BCryptEncrypt(m_key, In(plain.data()), static_cast<ULONG>(plain.size()), &info, nullptr, 0,
                                                 out.data() + at, static_cast<ULONG>(plain.size()), &written, 0));
    if (!ok) out.resize(at);
    return ok;
}

std::optional<Bytes> Cipher::Open(const Nonce& nonce, std::span<const uint8_t> sealed) const {
    if (!m_key || sealed.size() < kTagSize) return std::nullopt;
    Bytes plain(sealed.size() - kTagSize);
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = In(nonce.data());
    info.cbNonce = static_cast<ULONG>(nonce.size());
    info.pbTag = In(sealed.data() + plain.size());
    info.cbTag = kTagSize;
    ULONG written = 0;
    if (!BCRYPT_SUCCESS(BCryptDecrypt(m_key, In(sealed.data()), static_cast<ULONG>(plain.size()), &info, nullptr, 0,
                                      plain.data(), static_cast<ULONG>(plain.size()), &written, 0))) return std::nullopt;
    return plain;
}

#else // Online sessions are Windows-only for now. OnlineTransport reports it.

bool RandomBytes(void*, size_t) { return false; }
bool KeyFromCode(const std::string&, CryptoKey&) { return false; }
CryptoKey DeriveKey(const CryptoKey&, const std::string&, std::span<const uint8_t>) { return {}; }
Cipher::Cipher(const CryptoKey&) {}
Cipher::~Cipher() = default;
bool Cipher::Seal(const Nonce&, std::span<const uint8_t>, Bytes&) const { return false; }
std::optional<Bytes> Cipher::Open(const Nonce&, std::span<const uint8_t>) const { return std::nullopt; }

#endif

} // namespace velvet
