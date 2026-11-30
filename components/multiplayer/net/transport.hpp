#ifndef OPENMW_COMPONENTS_MULTIPLAYER_NET_TRANSPORT_H
#define OPENMW_COMPONENTS_MULTIPLAYER_NET_TRANSPORT_H

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace Multiplayer::Net
{
    using ConnectionId = std::uint32_t;

    /// UDP port a server listens on unless told otherwise
    constexpr std::uint16_t defaultPort = 7353;

    enum class Delivery
    {
        Reliable,
        Unreliable, // Latest wins, resent next tick anyway
    };

    struct Event
    {
        enum class Type
        {
            Connected,
            Disconnected,
            Message,
        };

        Type mType;
        ConnectionId mConnection;
        std::vector<std::byte> mData; // Message only
        std::string mReason; // Disconnected only
    };

    /// Socket I/O runs on the library's thread, so poll() is cheap. Not thread-safe.
    class Endpoint
    {
    public:
        static std::unique_ptr<Endpoint> listen(std::uint16_t port, std::string& error);

        /// "host:port", IPv4 or IPv6 literal. Connected follows after the handshake.
        static std::unique_ptr<Endpoint> connect(const std::string& address, std::string& error);

        virtual ~Endpoint() = default;

        /// Appends events since the last poll
        virtual void poll(std::vector<Event>& events) = 0;

        virtual bool send(ConnectionId connection, std::span<const std::byte> data, Delivery delivery) = 0;

        virtual void close(ConnectionId connection, const std::string& reason) = 0;

        /// Round-trip time in milliseconds, or -1 if unknown.
        virtual int ping(ConnectionId connection) const = 0;

        /// Reliable bytes not yet acknowledged by the peer
        virtual std::size_t unacknowledged(ConnectionId connection) const = 0;
    };
}

#endif
