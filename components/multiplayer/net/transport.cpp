#include "transport.hpp"

#include <map>
#include <mutex>
#include <set>

#include <steam/isteamnetworkingsockets.h>
#include <steam/isteamnetworkingutils.h>
#include <steam/steamnetworkingsockets.h>

namespace Multiplayer::Net
{
    namespace
    {
        constexpr int maxMessagesPerPoll = 256;

        // Shared by all endpoints, killed with the last one
        std::mutex sLibraryMutex;
        int sLibraryUsers = 0;

        bool acquireLibrary(std::string& error)
        {
            std::lock_guard lock(sLibraryMutex);
            if (sLibraryUsers == 0)
            {
                SteamNetworkingErrMsg message;
                if (!GameNetworkingSockets_Init(nullptr, message))
                {
                    error = std::string("GameNetworkingSockets_Init failed: ") + message;
                    return false;
                }
                // The default holds every connection at 256 KiB/s; let it rise to what the link takes
                SteamNetworkingUtils()->SetGlobalConfigValueInt32(
                    k_ESteamNetworkingConfig_SendRateMax, 8 * 1024 * 1024);
            }
            ++sLibraryUsers;
            return true;
        }

        void releaseLibrary()
        {
            std::lock_guard lock(sLibraryMutex);
            if (--sLibraryUsers == 0)
                GameNetworkingSockets_Kill();
        }

        class GnsEndpoint;

        // Status callbacks have no user pointer, so route them by connection
        std::map<HSteamNetConnection, GnsEndpoint*> sOwners;
        std::map<HSteamListenSocket, GnsEndpoint*> sListeners;

        class GnsEndpoint final : public Endpoint
        {
        public:
            GnsEndpoint()
                : mSockets(SteamNetworkingSockets())
            {
            }

            ~GnsEndpoint() override
            {
                // Connections still being made too
                for (auto it = sOwners.begin(); it != sOwners.end();)
                {
                    if (it->second != this)
                    {
                        ++it;
                        continue;
                    }
                    mSockets->CloseConnection(it->first, 0, "shutdown", false);
                    it = sOwners.erase(it);
                }
                if (mListenSocket != k_HSteamListenSocket_Invalid)
                {
                    mSockets->CloseListenSocket(mListenSocket);
                    sListeners.erase(mListenSocket);
                }
                if (mPollGroup != k_HSteamNetPollGroup_Invalid)
                    mSockets->DestroyPollGroup(mPollGroup);
                releaseLibrary();
            }

            bool startListening(std::uint16_t port, std::string& error)
            {
                SteamNetworkingIPAddr address;
                address.Clear();
                address.m_port = port;
                SteamNetworkingConfigValue_t option;
                option.SetPtr(k_ESteamNetworkingConfig_Callback_ConnectionStatusChanged,
                    reinterpret_cast<void*>(&GnsEndpoint::onStatusChanged));
                mListenSocket = mSockets->CreateListenSocketIP(address, 1, &option);
                if (mListenSocket == k_HSteamListenSocket_Invalid)
                {
                    error = "Could not listen on port " + std::to_string(port);
                    return false;
                }
                sListeners[mListenSocket] = this;
                mPollGroup = mSockets->CreatePollGroup();
                return true;
            }

            bool startConnecting(const std::string& text, std::string& error)
            {
                SteamNetworkingIPAddr address;
                if (!address.ParseString(text.c_str()))
                {
                    error = "Not an address: " + text;
                    return false;
                }
                SteamNetworkingConfigValue_t option;
                option.SetPtr(k_ESteamNetworkingConfig_Callback_ConnectionStatusChanged,
                    reinterpret_cast<void*>(&GnsEndpoint::onStatusChanged));
                const HSteamNetConnection connection = mSockets->ConnectByIPAddress(address, 1, &option);
                if (connection == k_HSteamNetConnection_Invalid)
                {
                    error = "Could not connect to " + text;
                    return false;
                }
                sOwners[connection] = this;
                return true;
            }

            void poll(std::vector<Event>& events) override
            {
                mEvents = &events;
                mSockets->RunCallbacks();
                mEvents = nullptr;

                SteamNetworkingMessage_t* messages[maxMessagesPerPoll];
                const auto take = [&](int count) {
                    for (int i = 0; i < count; ++i)
                    {
                        const auto* bytes = static_cast<const std::byte*>(messages[i]->m_pData);
                        events.push_back(Event{ Event::Type::Message, messages[i]->m_conn,
                            std::vector<std::byte>(bytes, bytes + messages[i]->m_cbSize), {} });
                        messages[i]->Release();
                    }
                };
                if (mPollGroup != k_HSteamNetPollGroup_Invalid)
                {
                    int count;
                    while ((count = mSockets->ReceiveMessagesOnPollGroup(mPollGroup, messages, maxMessagesPerPoll)) > 0)
                        take(count);
                }
                else
                {
                    for (HSteamNetConnection connection : mConnections)
                    {
                        int count;
                        while ((count = mSockets->ReceiveMessagesOnConnection(connection, messages, maxMessagesPerPoll))
                            > 0)
                            take(count);
                    }
                }
            }

            bool send(ConnectionId connection, std::span<const std::byte> data, Delivery delivery) override
            {
                const int flags = delivery == Delivery::Reliable ? k_nSteamNetworkingSend_Reliable
                                                                 : k_nSteamNetworkingSend_UnreliableNoNagle;
                return mSockets->SendMessageToConnection(
                           connection, data.data(), static_cast<uint32>(data.size()), flags, nullptr)
                    == k_EResultOK;
            }

            void close(ConnectionId connection, const std::string& reason) override
            {
                mSockets->CloseConnection(connection, 0, reason.c_str(), true);
                mConnections.erase(connection);
                sOwners.erase(connection);
            }

            int ping(ConnectionId connection) const override
            {
                SteamNetConnectionRealTimeStatus_t status;
                if (mSockets->GetConnectionRealTimeStatus(connection, &status, 0, nullptr) != k_EResultOK)
                    return -1;
                return status.m_nPing;
            }

            std::size_t unacknowledged(ConnectionId connection) const override
            {
                SteamNetConnectionRealTimeStatus_t status;
                if (mSockets->GetConnectionRealTimeStatus(connection, &status, 0, nullptr) != k_EResultOK)
                    return 0;
                return static_cast<std::size_t>(status.m_cbPendingReliable + status.m_cbSentUnackedReliable);
            }

        private:
            static void onStatusChanged(SteamNetConnectionStatusChangedCallback_t* info)
            {
                GnsEndpoint* owner = nullptr;
                if (const auto it = sOwners.find(info->m_hConn); it != sOwners.end())
                    owner = it->second;
                else if (const auto listener = sListeners.find(info->m_info.m_hListenSocket);
                         listener != sListeners.end())
                    owner = listener->second;
                if (owner != nullptr)
                    owner->handleStatus(*info);
            }

            void handleStatus(const SteamNetConnectionStatusChangedCallback_t& info)
            {
                const HSteamNetConnection connection = info.m_hConn;
                switch (info.m_info.m_eState)
                {
                    case k_ESteamNetworkingConnectionState_Connecting:
                        if (mListenSocket != k_HSteamListenSocket_Invalid
                            && info.m_info.m_hListenSocket == mListenSocket)
                        {
                            sOwners[connection] = this;
                            if (mSockets->AcceptConnection(connection) != k_EResultOK)
                            {
                                mSockets->CloseConnection(connection, 0, "accept failed", false);
                                sOwners.erase(connection);
                                return;
                            }
                            mSockets->SetConnectionPollGroup(connection, mPollGroup);
                        }
                        break;
                    case k_ESteamNetworkingConnectionState_Connected:
                        mConnections.insert(connection);
                        if (mEvents != nullptr)
                            mEvents->push_back(Event{ Event::Type::Connected, connection, {}, {} });
                        break;
                    case k_ESteamNetworkingConnectionState_ClosedByPeer:
                    case k_ESteamNetworkingConnectionState_ProblemDetectedLocally:
                    {
                        const bool wasConnected = mConnections.erase(connection) > 0
                            || info.m_eOldState == k_ESteamNetworkingConnectionState_Connected;
                        mSockets->CloseConnection(connection, 0, nullptr, false);
                        sOwners.erase(connection);
                        if (mEvents != nullptr)
                            mEvents->push_back(Event{ Event::Type::Disconnected, connection, {},
                                info.m_info.m_szEndDebug[0] != '\0' ? info.m_info.m_szEndDebug
                                    : wasConnected                  ? "connection closed"
                                                                    : "could not connect" });
                        break;
                    }
                    default:
                        break;
                }
            }

            ISteamNetworkingSockets* mSockets;
            HSteamListenSocket mListenSocket = k_HSteamListenSocket_Invalid;
            HSteamNetPollGroup mPollGroup = k_HSteamNetPollGroup_Invalid;
            std::set<HSteamNetConnection> mConnections;
            std::vector<Event>* mEvents = nullptr;
        };
    }

    std::unique_ptr<Endpoint> Endpoint::listen(std::uint16_t port, std::string& error)
    {
        if (!acquireLibrary(error))
            return nullptr;
        auto endpoint = std::make_unique<GnsEndpoint>();
        if (!endpoint->startListening(port, error))
            return nullptr;
        return endpoint;
    }

    std::unique_ptr<Endpoint> Endpoint::connect(const std::string& address, std::string& error)
    {
        if (!acquireLibrary(error))
            return nullptr;
        auto endpoint = std::make_unique<GnsEndpoint>();
        if (!endpoint->startConnecting(address, error))
            return nullptr;
        return endpoint;
    }
}
