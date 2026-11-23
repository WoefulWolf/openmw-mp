// Headless test client without the engine: joins, runs one way and reports what it sees.
// openmw-testclient [--connect 127.0.0.1:25565] [--name Bot] [--seconds 20] [--yaw 0.5]
//                   [--content builtin.omwscripts,Morrowind.esm,Tribunal.esm,Bloodmoon.esm]

#include <chrono>
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <cstdlib>
#include <optional>
#include <sstream>
#include <string>
#include <thread>

#include <components/multiplayer/net/transport.hpp>
#include <components/multiplayer/protocol/messages.hpp>

namespace Net = Multiplayer::Net;
namespace Protocol = Multiplayer::Protocol;

int main(int argc, char** argv)
{
    std::string address = "127.0.0.1:25565";
    std::string name = "Bot";
    std::string content = "builtin.omwscripts,Morrowind.esm,Tribunal.esm,Bloodmoon.esm";
    double seconds = 20;
    float yaw = 0.5f;
    double jumpEvery = 0; // seconds between jumps, 0 for none
    bool dropper = false; // stand still, drop the first stack, then use the next
    bool picker = false; // stand still and pick up what others drop
    for (int i = 1; i + 1 < argc; i += 2)
    {
        const std::string key = argv[i];
        const std::string value = argv[i + 1];
        if (key == "--connect")
            address = value;
        else if (key == "--name")
            name = value;
        else if (key == "--content")
            content = value;
        else if (key == "--seconds")
            seconds = std::atof(value.c_str());
        else if (key == "--yaw")
            yaw = static_cast<float>(std::atof(value.c_str()));
        else if (key == "--jump-every")
            jumpEvery = std::atof(value.c_str());
        else if (key == "--drop")
            dropper = value == "1";
        else if (key == "--pick")
            picker = value == "1";
    }

    std::string error;
    auto endpoint = Net::Endpoint::connect(address, error);
    if (!endpoint)
    {
        std::printf("%s: %s\n", name.c_str(), error.c_str());
        return 1;
    }

    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    auto nextInput = start;
    auto nextReport = start + std::chrono::seconds(2);
    Net::ConnectionId connection = 0;
    bool joined = false;
    Protocol::Welcome welcome;
    Protocol::Snapshot last;
    std::uint32_t sequence = 0;
    std::size_t snapshots = 0;
    std::size_t staleAcks = 0;
    std::uint8_t jumps = 0;
    auto nextJump = start + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(jumpEvery + 2));
    // Height gained within a second of each jump, proving the server performed it
    std::optional<Clock::time_point> jumpStarted;
    float jumpBaseZ = 0;
    float jumpPeak = 0;
    std::size_t jumpsSeen = 0;
    bool dropped = false;
    bool used = false;
    std::size_t inventoryStacks = 0;
    std::vector<Net::Event> events;

    while (Clock::now() - start < std::chrono::duration<double>(seconds))
    {
        events.clear();
        endpoint->poll(events);
        for (const Net::Event& event : events)
        {
            if (event.mType == Net::Event::Type::Connected)
            {
                connection = event.mConnection;
                Protocol::Hello hello;
                hello.mName = name;
                std::stringstream list(content);
                for (std::string file; std::getline(list, file, ',');)
                    hello.mContentFiles.push_back(file);
                endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(hello)), Net::Delivery::Reliable);
            }
            else if (event.mType == Net::Event::Type::Disconnected)
            {
                std::printf("%s: disconnected: %s\n", name.c_str(), event.mReason.c_str());
                return joined ? 0 : 1;
            }
            else
            {
                const Protocol::ServerMessage message = Protocol::decodeServer(event.mData);
                if (const auto* w = std::get_if<Protocol::Welcome>(&message))
                {
                    welcome = *w;
                    joined = true;
                    std::printf("%s: joined as player %u at (%.0f, %.0f, %.0f)\n", name.c_str(), w->mPlayerId,
                        w->mPosition.mX, w->mPosition.mY, w->mPosition.mZ);
                }
                else if (const auto* r = std::get_if<Protocol::Reject>(&message))
                {
                    std::printf("%s: rejected: %s\n", name.c_str(), r->mReason.c_str());
                    return 1;
                }
                else if (const auto* j = std::get_if<Protocol::PlayerJoined>(&message))
                    std::printf("%s: sees %s (player %u) join\n", name.c_str(), j->mName.c_str(), j->mPlayerId);
                else if (const auto* inv = std::get_if<Protocol::InventoryState>(&message))
                {
                    std::size_t equipped = 0;
                    for (const Protocol::InventoryItem& item : inv->mItems)
                        equipped += item.mSlot >= 0 ? 1 : 0;
                    std::printf("%s: inventory has %zu stacks, %zu equipped\n", name.c_str(), inv->mItems.size(), equipped);
                    inventoryStacks = inv->mItems.size();
                    if (dropper && !dropped && !inv->mItems.empty())
                    {
                        Protocol::Drop drop;
                        drop.mRecord = inv->mItems.front().mRecord;
                        drop.mCount = 1;
                        drop.mPosition = last.mPosition;
                        drop.mLocalObject = { 1, -1 };
                        endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(drop)), Net::Delivery::Reliable);
                        std::printf("%s: drops %s\n", name.c_str(), drop.mRecord.c_str());
                        dropped = true;
                    }
                    else if (dropper && dropped && !used && !inv->mItems.empty())
                    {
                        for (const Protocol::InventoryItem& item : inv->mItems)
                        {
                            if (item.mSlot >= 0)
                                continue;
                            endpoint->send(connection,
                                Protocol::encode(Protocol::ClientMessage(Protocol::UseItem{ item.mRecord })),
                                Net::Delivery::Reliable);
                            std::printf("%s: uses %s\n", name.c_str(), item.mRecord.c_str());
                            break;
                        }
                        used = true;
                    }
                }
                else if (const auto* gone = std::get_if<Protocol::ObjectsRemoved>(&message))
                    std::printf("%s: told %zu objects are gone\n", name.c_str(), gone->mObjects.size());
                else if (const auto* placed = std::get_if<Protocol::ObjectPlaced>(&message))
                {
                    std::printf("%s: sees %s placed (%s)\n", name.c_str(), placed->mRecord.c_str(),
                        placed->mYours ? "its own" : "someone else's");
                    if (picker && !placed->mYours)
                    {
                        endpoint->send(connection,
                            Protocol::encode(Protocol::ClientMessage(Protocol::Activate{ placed->mRefNum })),
                            Net::Delivery::Reliable);
                        std::printf("%s: picks it up\n", name.c_str());
                    }
                }
                else if (const auto* l = std::get_if<Protocol::PlayerLeft>(&message))
                    std::printf("%s: sees player %u leave\n", name.c_str(), l->mPlayerId);
                else if (const auto* s = std::get_if<Protocol::Snapshot>(&message))
                {
                    if (s->mAckedInput + 10 < sequence)
                        ++staleAcks;
                    last = *s;
                    ++snapshots;
                    if (jumpStarted)
                    {
                        jumpPeak = std::max(jumpPeak, s->mPosition.mZ - jumpBaseZ);
                        if (Clock::now() - *jumpStarted > std::chrono::seconds(1))
                        {
                            if (jumpPeak > 20)
                                ++jumpsSeen;
                            std::printf("%s: jump peaked %.0f units above the take-off\n", name.c_str(), jumpPeak);
                            jumpStarted.reset();
                        }
                    }
                }
            }
        }

        const auto now = Clock::now();
        if (joined && now >= nextInput)
        {
            Protocol::Input input;
            input.mSequence = ++sequence;
            input.mYaw = yaw;
            input.mForward = (dropper || picker) ? 0.f : 1.f;
            input.mFlags = Protocol::Input::sRun;
            if (jumpEvery > 0 && now >= nextJump && !jumpStarted)
            {
                ++jumps;
                jumpStarted = now;
                jumpBaseZ = last.mPosition.mZ;
                jumpPeak = 0;
                nextJump = now + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(jumpEvery));
            }
            input.mJumps = jumps;
            endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(input)), Net::Delivery::Unreliable);
            nextInput += std::chrono::milliseconds(33);
        }
        if (joined && now >= nextReport)
        {
            const float moved = std::hypot(last.mPosition.mX - welcome.mPosition.mX, last.mPosition.mY - welcome.mPosition.mY);
            std::printf("%s: tick %u at (%.0f, %.0f, %.0f), moved %.0f, %zu players and %zu actors in view, "
                        "%zu snapshots, ping %d ms\n",
                name.c_str(), last.mTick, last.mPosition.mX, last.mPosition.mY, last.mPosition.mZ, moved,
                last.mPlayers.size(), last.mActors.size(), snapshots, endpoint->ping(connection));
            nextReport += std::chrono::seconds(2);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }

    const float moved = std::hypot(last.mPosition.mX - welcome.mPosition.mX, last.mPosition.mY - welcome.mPosition.mY);
    const double rate = static_cast<double>(snapshots) / seconds;
    std::printf("%s: SUMMARY joined %s, moved %.0f units, %zu snapshots (%.1f a second), %zu late acks, "
                "%zu of %u jumps lifted the body\n",
        name.c_str(), joined ? "yes" : "no", moved, snapshots, rate, staleAcks, jumpsSeen, static_cast<unsigned>(jumps));
    return joined && (moved > 100 || dropper || picker) ? 0 : 1;
}
