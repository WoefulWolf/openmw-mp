#include "accounts.hpp"

#include <cctype>
#include <stdexcept>

namespace OMWServer
{
    namespace
    {
        constexpr std::string_view header = "account 1";
    }

    bool isValidName(std::string_view name)
    {
        if (name.empty() || name.size() > 24 || !std::isalnum(static_cast<unsigned char>(name.front())))
            return false;
        for (const char c : name)
        {
            const auto u = static_cast<unsigned char>(c);
            if (!std::isalnum(u) && c != ' ' && c != '\'' && c != '-' && c != '_')
                return false;
        }
        return name.back() != ' ';
    }

    std::vector<std::byte> toBytes(std::string_view text)
    {
        const auto* begin = reinterpret_cast<const std::byte*>(text.data());
        return std::vector<std::byte>(begin, begin + text.size());
    }

    std::string toText(std::span<const std::byte> data)
    {
        return std::string(reinterpret_cast<const char*>(data.data()), data.size());
    }

    // One field per line; names cannot hold a line break.
    std::vector<std::byte> encodeAccount(const Account& account)
    {
        std::string text(header);
        text += "\nname=" + account.mName + "\nhash=" + account.mPasswordHash + "\n";
        for (const std::string& character : account.mCharacters)
            text += "character=" + character + "\n";
        return toBytes(text);
    }

    Account decodeAccount(std::span<const std::byte> data)
    {
        const std::string text = toText(data);
        Account account;
        std::size_t start = 0;
        bool first = true;
        while (start < text.size())
        {
            std::size_t end = text.find('\n', start);
            if (end == std::string::npos)
                end = text.size();
            const std::string_view line(text.data() + start, end - start);
            start = end + 1;
            if (first)
            {
                if (line != header)
                    throw std::runtime_error("not an account record");
                first = false;
                continue;
            }
            const std::size_t equals = line.find('=');
            if (equals == std::string_view::npos)
                continue;
            const std::string_view key = line.substr(0, equals);
            const std::string value(line.substr(equals + 1));
            if (key == "name")
                account.mName = value;
            else if (key == "hash")
                account.mPasswordHash = value;
            else if (key == "character")
                account.mCharacters.push_back(value);
        }
        if (first || account.mName.empty() || account.mPasswordHash.empty())
            throw std::runtime_error("the account is incomplete");
        return account;
    }
}
