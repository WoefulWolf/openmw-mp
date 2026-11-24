#include "password.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

namespace Multiplayer::Auth
{
    namespace
    {
        constexpr std::string_view scheme = "pbkdf2-sha256";
        constexpr int iterations = 100000;
        constexpr std::size_t saltSize = 16;
        constexpr std::size_t hashSize = 32;

        std::string toHex(const std::vector<unsigned char>& bytes)
        {
            constexpr char digits[] = "0123456789abcdef";
            std::string text;
            text.reserve(bytes.size() * 2);
            for (const unsigned char byte : bytes)
            {
                text.push_back(digits[byte >> 4]);
                text.push_back(digits[byte & 0xf]);
            }
            return text;
        }

        bool fromHex(std::string_view text, std::vector<unsigned char>& bytes)
        {
            if (text.size() % 2 != 0)
                return false;
            bytes.clear();
            for (std::size_t i = 0; i < text.size(); i += 2)
            {
                unsigned value = 0;
                const auto [end, error] = std::from_chars(text.data() + i, text.data() + i + 2, value, 16);
                if (error != std::errc() || end != text.data() + i + 2)
                    return false;
                bytes.push_back(static_cast<unsigned char>(value));
            }
            return true;
        }

        std::vector<unsigned char> derive(std::string_view password, const std::vector<unsigned char>& salt, int rounds)
        {
            std::vector<unsigned char> hash(hashSize);
            if (PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()), salt.data(),
                    static_cast<int>(salt.size()), rounds, EVP_sha256(), static_cast<int>(hash.size()), hash.data())
                != 1)
                throw std::runtime_error("password hashing failed");
            return hash;
        }
    }

    std::string hashPassword(std::string_view password)
    {
        std::vector<unsigned char> salt(saltSize);
        if (RAND_bytes(salt.data(), static_cast<int>(salt.size())) != 1)
            throw std::runtime_error("no random bytes for a salt");
        return std::string(scheme) + "$" + std::to_string(iterations) + "$" + toHex(salt) + "$"
            + toHex(derive(password, salt, iterations));
    }

    bool verifyPassword(std::string_view password, std::string_view stored)
    {
        std::array<std::string_view, 4> parts;
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            const std::size_t end = i + 1 < parts.size() ? stored.find('$') : stored.size();
            if (end == std::string_view::npos)
                return false;
            parts[i] = stored.substr(0, end);
            stored.remove_prefix(std::min(stored.size(), end + 1));
        }
        int rounds = 0;
        const auto [end, error] = std::from_chars(parts[1].data(), parts[1].data() + parts[1].size(), rounds);
        std::vector<unsigned char> salt;
        std::vector<unsigned char> expected;
        if (parts[0] != scheme || error != std::errc() || rounds <= 0 || !fromHex(parts[2], salt)
            || !fromHex(parts[3], expected) || expected.size() != hashSize)
            return false;
        const std::vector<unsigned char> actual = derive(password, salt, rounds);
        return CRYPTO_memcmp(actual.data(), expected.data(), hashSize) == 0;
    }
}
