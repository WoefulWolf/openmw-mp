#ifndef OPENMW_COMPONENTS_MULTIPLAYER_AUTH_PASSWORD_H
#define OPENMW_COMPONENTS_MULTIPLAYER_AUTH_PASSWORD_H

#include <string>
#include <string_view>

namespace Multiplayer::Auth
{
    /// Returns "pbkdf2-sha256$<iterations>$<salt hex>$<hash hex>".
    /// Slow on purpose, call it off the tick.
    std::string hashPassword(std::string_view password);

    /// As slow as hashPassword
    bool verifyPassword(std::string_view password, std::string_view stored);
}

#endif
