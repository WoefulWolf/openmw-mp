#ifndef OPENMW_SERVER_ACCOUNTS_H
#define OPENMW_SERVER_ACCOUNTS_H

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace OMWServer
{
    /// Stored as kind "account" by lower-case name. Each character's owner is kind "owner",
    /// keyed by the character's lower-case name.
    struct Account
    {
        std::string mName; // As first typed
        std::string mPasswordHash; // Multiplayer::Auth::hashPassword's form
        std::vector<std::string> mCharacters; // As first typed
    };

    constexpr std::size_t maxCharacters = 8;

    /// Account or character name. Up to 24 letters, digits, spaces, ' - and _, starting with
    /// a letter or digit.
    bool isValidName(std::string_view name);

    std::vector<std::byte> encodeAccount(const Account& account);

    /// Throws if the data isn't an account
    Account decodeAccount(std::span<const std::byte> data);

    std::vector<std::byte> toBytes(std::string_view text);
    std::string toText(std::span<const std::byte> data);
}

#endif
