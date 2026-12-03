// Headless test client without the engine: joins, runs one way and reports what it sees.
// openmw-testclient [--connect 127.0.0.1:7353] [--name Bot] [--seconds 20] [--yaw 0.5]
//                   [--content builtin.omwscripts,Morrowind.esm,Tribunal.esm,Bloodmoon.esm]

#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <cstdlib>
#include <map>
#include <optional>
#include <sstream>
#include <set>
#include <string>
#include <thread>

#include <components/misc/strings/algorithm.hpp>
#include <components/multiplayer/net/transport.hpp>
#include <components/multiplayer/protocol/messages.hpp>

namespace Net = Multiplayer::Net;
namespace Protocol = Multiplayer::Protocol;

namespace
{
    // Same as ESM::RefId::serializeText for a string id
    std::string ESMRefText(std::string id)
    {
        std::transform(id.begin(), id.end(), id.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return id;
    }

    // "race RACE,FEMALE,HEAD,HAIR", "class ID", "birth ID", "name NAME", "made NAME,SPEC,A1,A2,M1..M5,m1..m5" or "done"
    Protocol::ChargenChoice chargenChoice(const std::string& spec)
    {
        std::vector<std::string> parts;
        const std::size_t gap = spec.find(' ');
        const std::string kind = spec.substr(0, gap);
        const std::string rest = gap == std::string::npos ? std::string() : spec.substr(gap + 1);
        for (std::size_t at = 0; at <= rest.size() && !rest.empty();)
        {
            const std::size_t comma = rest.find(',', at);
            parts.push_back(rest.substr(at, comma == std::string::npos ? std::string::npos : comma - at));
            if (comma == std::string::npos)
                break;
            at = comma + 1;
        }
        Protocol::ChargenChoice choice;
        if (kind == "race" && parts.size() == 4)
        {
            choice.mKind = Protocol::ChargenChoice::sRace;
            choice.mRace = ESMRefText(parts[0]);
            choice.mFemale = static_cast<std::uint8_t>(std::stoi(parts[1]));
            choice.mHead = ESMRefText(parts[2]);
            choice.mHair = ESMRefText(parts[3]);
        }
        else if ((kind == "class" || kind == "birth") && parts.size() == 1)
        {
            choice.mKind = kind == "class" ? Protocol::ChargenChoice::sClass : Protocol::ChargenChoice::sBirthsign;
            choice.mId = ESMRefText(parts[0]);
        }
        else if (kind == "name" && !rest.empty())
        {
            choice.mKind = Protocol::ChargenChoice::sName;
            choice.mName = rest;
        }
        else if (kind == "made" && parts.size() == 14)
        {
            choice.mKind = Protocol::ChargenChoice::sMadeClass;
            choice.mName = parts[0];
            choice.mSpecialization = std::stoi(parts[1]);
            choice.mAttributes = { ESMRefText(parts[2]), ESMRefText(parts[3]) };
            for (std::size_t i = 4; i < 9; ++i)
                choice.mMajorSkills.push_back(ESMRefText(parts[i]));
            for (std::size_t i = 9; i < 14; ++i)
                choice.mMinorSkills.push_back(ESMRefText(parts[i]));
        }
        else
            choice.mKind = Protocol::ChargenChoice::sDone;
        return choice;
    }
}

int main(int argc, char** argv)
{
    // Flushed once a loop, so a test can read output while it runs; a write per line costs milliseconds on a
    // watched disk and held messages back
    std::setvbuf(stdout, nullptr, _IOFBF, 1 << 16);
    std::string address = "127.0.0.1:" + std::to_string(Multiplayer::Net::defaultPort);
    std::string name = "Bot";
    std::string account; // default: the character's name
    std::string password = "test";
    std::string deleteCharacter;
    std::string content = "builtin.omwscripts,Morrowind.esm,Tribunal.esm,Bloodmoon.esm";
    double seconds = 20;
    float yaw = 0.5f;
    double jumpEvery = 0; // seconds between jumps, 0 for none
    bool dropper = false; // stand still, drop the first stack, then use the next
    bool picker = false; // stand still and pick up what others drop
    int clickEvery = 0; // --click-every MS: an attack press every MS once the steps are done, as spam clicking
    std::optional<std::chrono::steady_clock::time_point> nextClick;
    bool observer = false; // stand still and only report what it is told
    // --drift 1: spread of snapshot positions for actors that barely move
    bool drift = false;
    struct Spread
    {
        float mMin[3] = { 1e9f, 1e9f, 1e9f };
        float mMax[3] = { -1e9f, -1e9f, -1e9f };
        float mLast[3] = { 0, 0, 0 };
        std::size_t mSmallMoves = 0;
        std::size_t mIdles[10] = {};
        std::size_t mSamples = 0;
    };
    std::map<std::uint64_t, Spread> spreads;
    bool talker = false; // --talk: talk to the nearest willing actor, ask a few topics, say goodbye
    std::string questTopic; // --quest-topic: talk to actors in turn until one offers this topic
    std::string chargenAnswers; // --chargen-answers "race ...;class ...;birth ...": each menu answered as it opens
    std::string questChoice; // --quest-choice: then answer the choice that contains this
    // --talk-order: speaker reference numbers separated by ';'. "@line" sends a console line
    // instead, which needs a server with --test-console.
    std::vector<std::string> talkOrder;
    std::optional<std::chrono::steady_clock::time_point> consoleWait;
    std::uint32_t watchActor = 0; // --watch-actor: count the snapshots this content actor is in
    bool watchMade = false; // --watch-actor N:-1: generated references (a story's copies; 0 all), their moves printed
    std::string consoleLine; // --console: run as this character 2 s after joining
    bool consoleSent = false;
    std::optional<Protocol::RefNum> activateTarget; // --activate: a content object (index:file) to use 7 s after joining
    bool activateSent = false;
    std::string takeRecord; // --take: with --activate on a container, take one of this item from it
    bool takeSent = false;
    bool putBack = false; // --put-back 1: after taking, put it back, then open the container again
    // --steps "a|b|...": one every 2.5 s from 6 s after joining. "@line", "use INDEX:FILE",
    // "take|put INDEX:FILE RECORD", "press N", "equip RECORD", "ready", "pick INDEX:FILE",
    // "rest HOURS SLEEP" (SLEEP 0 waits), "drop RECORD [SOUL]", "wait". For INDEX:FILE, "placed:RECORD" is the last
    // object of that record placed (an underscore may stand for a space).
    std::vector<std::string> steps;
    std::size_t nextStep = 0;
    std::optional<std::chrono::steady_clock::time_point> putBackAt;
    std::optional<std::chrono::steady_clock::time_point> reopenAt;
    std::size_t watchSeen = 0;
    bool watchInView = false;
    std::optional<Protocol::Vec3> watchLast; // where the watched actor was last seen
    std::map<std::uint32_t, Protocol::Vec3> watchPrinted; // where each copy's move was last printed
    std::map<std::uint64_t, bool> castingActors; // whether each actor in view was casting at the last snapshot
    float turn = 0; // --turn: heading change in radians a second
    bool trace = false; // --trace: print the position four times a second
    bool juggler = false; // stand still, drop unequipped items and pick up others' drops
    bool fighter = false; // walk up to the nearest NPC or creature and keep swinging at it
    std::string equip; // record ids to use (equip) once joined, comma-separated
    float fightRange = 110.f; // --fight: how close to stand before attacking
    std::uint32_t fightActor = 0; // --fight-actor: by reference index, instead of the nearest
    bool resist = false; // --resist: say goodbye when a guard arrests this character
    std::string answerChoice; // --answer: answer the choice that contains this (any case), else the first
    // --report-walk: units a second; reports its own positions like a real client
    float reportSpeed = 0.f;
    float reportClimb = 0.f; // --report-climb: units a second of rise while walking, like a cheat
    bool reportMagicka = false; // --report-magicka 1: own magicka once a second
    int magickaReported = -1;
    std::string castSpell; // --fight with this spell ready instead of a weapon
    bool fightPlayers = false; // --fight the nearest other player instead of an NPC
    bool tap = false; // --fight with clicks too short for any input to carry
    std::uint8_t attacks = 0;
    std::set<std::string> heardSounds;
    std::size_t mapBytes = 0; // --map-bytes: a made-up map this size to send once joined
    std::string mapMarks; // --map-marks "x,y;x,y": a map in the save's format marking these cells
    std::vector<std::byte> mapIn; // pieces of the map the server sent
    std::map<std::uint32_t, std::vector<std::string>> seenContents; // by container index, as last sent
    std::map<std::string, Protocol::RefNum> placedByRecord; // the last placed of each record, lower case
    bool holdWeapon = false; // "ready": what it has equipped held out
    bool sneaking = false; // "sneak" / "unsneak"
    bool holdMagic = false; // "ready magic": its spell ready
    float aimPitch = 0.f; // "aim": where it looks up or down (radians, positive down)
    long long lastTapCycle = -1;
    for (int i = 1; i + 1 < argc; i += 2)
    {
        const std::string key = argv[i];
        const std::string value = argv[i + 1];
        if (key == "--connect")
            address = value;
        else if (key == "--name")
            name = value;
        else if (key == "--account")
            account = value;
        else if (key == "--password")
            password = value;
        else if (key == "--delete-character")
            deleteCharacter = value;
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
        else if (key == "--click-every")
            clickEvery = std::stoi(value);
        else if (key == "--turn")
            turn = static_cast<float>(std::atof(value.c_str()));
        else if (key == "--trace")
            trace = value == "1";
        else if (key == "--talk")
            talker = value == "1";
        else if (key == "--quest-topic")
            questTopic = value;
        else if (key == "--chargen-answers")
            chargenAnswers = value;
        else if (key == "--quest-choice")
            questChoice = value;
        else if (key == "--talk-order")
        {
            std::stringstream list(value);
            for (std::string step; std::getline(list, step, ';');)
                if (!step.empty())
                    talkOrder.push_back(step);
        }
        else if (key == "--console")
            consoleLine = value;
        else if (key == "--take")
            takeRecord = value;
        else if (key == "--put-back")
            putBack = value == "1";
        else if (key == "--steps")
        {
            std::size_t from = 0;
            while (from <= value.size())
            {
                const std::size_t bar = value.find('|', from);
                const std::string step = value.substr(from, bar == std::string::npos ? std::string::npos : bar - from);
                if (!step.empty())
                    steps.push_back(step);
                if (bar == std::string::npos)
                    break;
                from = bar + 1;
            }
        }
        else if (key == "--activate")
        {
            // index:content file, as the server loaded the content (builtin.omwscripts is file 0)
            const std::size_t colon = value.find(':');
            activateTarget = Protocol::RefNum{ static_cast<std::uint32_t>(std::stoul(value.substr(0, colon))),
                colon == std::string::npos ? 1 : std::stoi(value.substr(colon + 1)) };
        }
        else if (key == "--watch-actor")
        {
            watchActor = static_cast<std::uint32_t>(std::stoul(value));
            watchMade = value.find(":-1") != std::string::npos;
        }
        else if (key == "--observe")
            observer = value == "1";
        else if (key == "--drift")
            drift = value == "1";
        else if (key == "--juggle")
            juggler = picker = value == "1";
        else if (key == "--fight")
            fighter = value == "1";
        else if (key == "--equip")
            equip = value;
        else if (key == "--map-bytes")
            mapBytes = static_cast<std::size_t>(std::strtoull(value.c_str(), nullptr, 10));
        else if (key == "--map-marks")
            mapMarks = value;
        else if (key == "--tap")
            tap = value == "1";
        else if (key == "--fight-players")
            fightPlayers = value == "1";
        else if (key == "--cast")
            castSpell = value;
        else if (key == "--fight-range")
            fightRange = static_cast<float>(std::atof(value.c_str()));
        else if (key == "--resist")
            resist = value != "0";
        else if (key == "--answer")
            answerChoice = value;
        else if (key == "--fight-actor")
            fightActor = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
        else if (key == "--report-walk")
            reportSpeed = static_cast<float>(std::atof(value.c_str()));
        else if (key == "--report-magicka")
            reportMagicka = value == "1";
        else if (key == "--report-climb")
            reportClimb = static_cast<float>(std::atof(value.c_str()));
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
    auto nextTrace = start;
    Net::ConnectionId connection = 0;
    bool joined = false;
    Protocol::Welcome welcome;
    Protocol::Snapshot last;
    std::uint32_t sequence = 0;
    std::size_t snapshots = 0;
    std::size_t staleAcks = 0;
    // --report-walk: reported positions by input, and how the server took them
    std::optional<Protocol::Vec3> reportFrom;
    std::uint8_t reportTeleports = 0;
    std::map<std::uint32_t, Protocol::Vec3> reports;
    std::size_t reportAnswers = 0;
    std::size_t reportClose = 0;
    float reportMaxGap = 0.f;
    std::uint8_t jumps = 0;
    auto nextJump = start + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(jumpEvery + 2));
    // Height gained within a second of each jump, proving the server performed it
    std::optional<Clock::time_point> jumpStarted;
    float jumpBaseZ = 0;
    float jumpPeak = 0;
    std::size_t jumpsSeen = 0;
    bool dropped = false;
    // --fight: the target and what happened to both sides
    std::optional<std::uint64_t> target;
    int targetHealthStart = -1;
    int targetHealthLow = 255;
    bool targetDied = false;
    float ownHealthStart = -1;
    float ownHealthLow = 1e9f;
    int deaths = 0;
    int respawns = 0;
    bool wasDead = false;
    std::size_t ownRecoils = 0, ownKnockdowns = 0;
    std::map<std::uint32_t, std::uint8_t> othersPresses;
    std::size_t othersPressesSeen = 0;
    std::size_t npcEquipment = 0;
    std::uint8_t lastReactions = 0;
    std::size_t soundsHeard = 0, effectsSeen = 0;
    std::size_t targetRun = 0, targetAttack = 0, targetHit = 0, targetDrawn = 0, targetSeen = 0;
    std::optional<Clock::time_point> inReachSince;
    const auto actorKey = [](const Protocol::RefNum& refNum) {
        return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(refNum.mContentFile)) << 32) | refNum.mIndex;
    };
    struct Candidate
    {
        std::uint64_t mKey;
        Protocol::Vec3 mPosition;
        std::uint8_t mHealth;
        bool mDead;
        const Protocol::ActorState* mActor; // null for a player
    };
    const auto candidatesOf = [&](const Protocol::Snapshot& snapshot) {
        std::vector<Candidate> candidates;
        if (fightPlayers)
        {
            for (const Protocol::PlayerState& p : snapshot.mPlayers)
                candidates.push_back({ (0xffffffffull << 32) | p.mPlayerId, p.mPosition, p.mHealth,
                    (p.mFlags & Protocol::Input::sDead) != 0, nullptr });
        }
        else
        {
            for (const Protocol::ActorState& a : snapshot.mActors)
                candidates.push_back({ actorKey(a.mRefNum), a.mPosition, a.mHealth,
                    (a.mFlags & Protocol::ActorState::sDead) != 0, &a });
        }
        return candidates;
    };
    bool used = false;
    std::size_t inventoryStacks = 0;
    std::vector<Protocol::InventoryItem> told; // the inventory as the server last told it
    std::optional<Protocol::ServiceOpen> goods; // the last barter's goods
    bool holdTalk = false; // a service step keeps the conversation open, as its window does
    std::optional<Protocol::RefNum> serviceActor; // whose service window is open
    std::optional<Clock::time_point> dropSent; // --juggle: waiting for the server to answer a drop
    Clock::time_point nextDrop = start;
    std::size_t juggles = 0;
    // --talk: who to talk to, who wouldn't, and how far it's got
    std::optional<Protocol::RefNum> talkTarget;
    std::set<std::uint64_t> wouldNotTalk;
    bool talkSent = false;
    int asked = 0;
    int answered = 0;
    std::size_t responsesHeard = 0;
    std::optional<Protocol::DialogueAction> pendingAction; // --talk: the next step, after a pause
    bool saidGoodbye = false;
    std::set<std::string> askedQuest; // quest topics asked of the current speaker (--quest-topic A,B: in turn)
    std::size_t journalBytes = 0; // the journal's size as last sent
    int orderMisses = 0;
    bool questDone = false;
    std::optional<Clock::time_point> talkAgainAt; // --talk: cut short or refused; try again
    int conversations = 0;
    Clock::time_point pendingAt = start;
    const auto sendDialogue = [&](const Protocol::DialogueAction& action) {
        endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(action)), Net::Delivery::Reliable);
    };
    const auto describe = [](const std::vector<Protocol::InventoryItem>& items) {
        std::string contents;
        for (const Protocol::InventoryItem& item : items)
            contents += (contents.empty() ? "" : ", ") + item.mRecord + " x" + std::to_string(item.mCount);
        return contents.empty() ? std::string("nothing") : contents;
    };
    // Last told state, for a test that kills the server: nothing told may be lost
    const auto reportLast = [&] {
        if (joined)
            std::printf("%s: LAST at (%.1f, %.1f, %.1f) tick %u, health %.0f of %.0f, fatigue %.0f of %.0f, told inventory: %s\n",
                name.c_str(), last.mPosition.mX, last.mPosition.mY, last.mPosition.mZ, last.mTick, last.mStats.mHealth,
                last.mStats.mHealthBase, last.mStats.mFatigue, last.mStats.mFatigueBase, describe(told).c_str());
    };
    std::vector<Net::Event> events;
    const bool timePolls = std::getenv("MP_TESTCLIENT_MESSAGES") != nullptr;
    auto lastPoll = Clock::now();

    while (Clock::now() - start < std::chrono::duration<double>(seconds))
    {
        events.clear();
        const auto pollStart = Clock::now();
        endpoint->poll(events);
        if (timePolls && !events.empty())
            std::printf("%s: POLL %zu events at %.3f s, %.1f ms since the last poll, poll took %.1f ms\n", name.c_str(),
                events.size(), std::chrono::duration<double>(pollStart - start).count(),
                std::chrono::duration<double, std::milli>(pollStart - lastPoll).count(),
                std::chrono::duration<double, std::milli>(Clock::now() - pollStart).count());
        lastPoll = pollStart;
        for (const Net::Event& event : events)
        {
            if (event.mType == Net::Event::Type::Connected)
            {
                connection = event.mConnection;
                Protocol::Hello hello;
                hello.mName = name;
                hello.mAccount = account.empty() ? name : account;
                hello.mPassword = password;
                hello.mDeleteCharacter = deleteCharacter;
                std::stringstream list(content);
                for (std::string file; std::getline(list, file, ',');)
                    hello.mContentFiles.push_back(file);
                endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(hello)), Net::Delivery::Reliable);
            }
            else if (event.mType == Net::Event::Type::Disconnected)
            {
                std::printf("%s: disconnected: %s\n", name.c_str(), event.mReason.c_str());
                reportLast();
                if (watchActor != 0 && !watchMade)
                    std::printf("%s: WATCH actor %u was in %zu of %zu snapshots, last at (%.0f, %.0f)\n", name.c_str(),
                        watchActor, watchSeen, snapshots, watchLast ? watchLast->mX : 0.f, watchLast ? watchLast->mY : 0.f);
                return joined ? 0 : 1;
            }
            else
            {
                const Protocol::ServerMessage message = Protocol::decodeServer(event.mData);
                if (std::getenv("MP_TESTCLIENT_MESSAGES") && !std::holds_alternative<Protocol::Snapshot>(message))
                    std::printf("%s: MESSAGE %zu (%zu bytes) at %.2f s\n", name.c_str(), message.index(), event.mData.size(),
                        std::chrono::duration<double>(Clock::now() - start).count());
                if (const auto* w = std::get_if<Protocol::Welcome>(&message))
                {
                    welcome = *w;
                    joined = true;
                    std::printf("%s: joined as player %u at (%.0f, %.0f, %.0f)\n", name.c_str(), w->mPlayerId,
                        w->mPosition.mX, w->mPosition.mY, w->mPosition.mZ);
                    std::vector<std::byte> map(mapBytes);
                    for (std::size_t i = 0; i < map.size(); ++i)
                        map[i] = static_cast<std::byte>((i * 7 + mapBytes) & 0xff);
                    if (!mapMarks.empty())
                    {
                        // An empty TES3 header record, then a global map record with only its markers
                        map.clear();
                        const auto put = [](std::vector<std::byte>& out, const void* data, std::size_t size) {
                            const auto* bytes = static_cast<const std::byte*>(data);
                            out.insert(out.end(), bytes, bytes + size);
                        };
                        const auto record = [&](const char* name, const std::vector<std::byte>& body) {
                            const std::uint32_t size = static_cast<std::uint32_t>(body.size());
                            const std::uint32_t zero = 0;
                            put(map, name, 4);
                            put(map, &size, 4);
                            put(map, &zero, 4);
                            put(map, &zero, 4);
                            put(map, body.data(), body.size());
                        };
                        std::vector<std::byte> marks;
                        std::istringstream list(mapMarks);
                        std::string cell;
                        while (std::getline(list, cell, ';'))
                        {
                            std::int32_t xy[2] = { 0, 0 };
                            if (std::sscanf(cell.c_str(), "%d,%d", &xy[0], &xy[1]) != 2)
                                continue;
                            const std::uint32_t size = sizeof(xy);
                            put(marks, "MRK_", 4);
                            put(marks, &size, 4);
                            put(marks, xy, sizeof(xy));
                        }
                        record("TES3", {});
                        record("GMAP", marks);
                    }
                    // Paced as the client does
                    for (std::size_t offset = 0; offset < map.size(); offset += Protocol::maxMapPiece)
                    {
                        while (endpoint->unacknowledged(connection) >= Protocol::mapBacklog)
                            std::this_thread::sleep_for(std::chrono::milliseconds(5));
                        const std::size_t end = std::min(map.size(), offset + Protocol::maxMapPiece);
                        endpoint->send(connection,
                            Protocol::encode(Protocol::ClientMessage(Protocol::MapPiece{
                                static_cast<std::uint32_t>(map.size()), static_cast<std::uint32_t>(offset),
                                std::vector<std::byte>(map.begin() + offset, map.begin() + end) })),
                            Net::Delivery::Reliable);
                    }
                    std::uint64_t sum = 0;
                    for (std::size_t i = 0; i < map.size(); ++i)
                        sum = sum * 31 + static_cast<std::uint64_t>(map[i]);
                    if (!map.empty())
                        std::printf("%s: MAP sent %zu bytes, sum %llu\n", name.c_str(), map.size(),
                            static_cast<unsigned long long>(sum));
                }
                else if (const auto* piece = std::get_if<Protocol::MapPiece>(&message))
                {
                    if (piece->mOffset == 0)
                        mapIn.clear();
                    mapIn.insert(mapIn.end(), piece->mData.begin(), piece->mData.end());
                    if (mapIn.size() == piece->mTotal)
                    {
                        std::uint64_t sum = 0;
                        for (std::size_t i = 0; i < mapIn.size(); ++i)
                            sum = sum * 31 + static_cast<std::uint64_t>(mapIn[i]);
                        std::printf("%s: MAP received %zu bytes, sum %llu, before joining: %s\n", name.c_str(),
                            mapIn.size(), static_cast<unsigned long long>(sum), joined ? "no" : "yes");
                    }
                }
                else if (const auto* notice = std::get_if<Protocol::Notice>(&message))
                    std::printf("%s: notice: %s\n", name.c_str(), notice->mText.c_str());
                else if (const auto* restMenu = std::get_if<Protocol::RestMenu>(&message))
                    std::printf("%s: REST MENU bed %u:%d\n", name.c_str(), restMenu->mBed.mIndex, restMenu->mBed.mContentFile);
                else if (const auto* raised = std::get_if<Protocol::SkillRaised>(&message))
                    std::printf("%s: SKILL %s rises to %d%s\n", name.c_str(), raised->mSkill.c_str(), raised->mLevel,
                        raised->mLevelUp ? " (may level up)" : "");
                else if (const auto* outcome = std::get_if<Protocol::CastOutcome>(&message))
                {
                    if (outcome->mAttach == 2)
                        std::printf("%s: CAST OUTCOME player %u %s\n", name.c_str(), outcome->mPlayerId,
                            outcome->mSucceeded ? "works" : "fails");
                    else
                        std::printf("%s: CAST OUTCOME actor %u:%d %s\n", name.c_str(), outcome->mObject.mIndex,
                            outcome->mObject.mContentFile, outcome->mSucceeded ? "works" : "fails");
                }
                else if (std::get_if<Protocol::LevelUpReady>(&message))
                    std::printf("%s: LEVEL UP READY\n", name.c_str());
                else if (const auto* service = std::get_if<Protocol::ServiceOpen>(&message))
                {
                    std::string list;
                    for (const Protocol::InventoryItem& item : service->mGoods)
                        list += " " + item.mRecord + " x" + std::to_string(item.mCount) + ",";
                    std::printf("%s: SERVICE %u from %u, gold %d:%s\n", name.c_str(), service->mService,
                        service->mActor.mIndex, service->mGold, list.c_str());
                    if (service->mService == 1)
                        goods = *service;
                    serviceActor = service->mActor;
                }
                else if (const auto* done = std::get_if<Protocol::ServiceDone>(&message))
                    std::printf("%s: SERVICE %u %s outcome %u\n", name.c_str(), done->mService, done->mId.c_str(),
                        done->mDone);
                else if (const auto* records = std::get_if<Protocol::Records>(&message))
                    std::printf("%s: RECORDS %zu\n", name.c_str(), records->mRecords.size());
                else if (const auto* traded = std::get_if<Protocol::TradeResult>(&message))
                {
                    static const char* const outcomes[] = { "haggled down", "traded", "refused", "stolen goods taken" };
                    std::printf("%s: TRADE %s; its gold now %d\n", name.c_str(),
                        traded->mAccepted < 4 ? outcomes[traded->mAccepted] : "?", traded->mGold);
                }
                else if (const auto* rested = std::get_if<Protocol::Rested>(&message))
                {
                    std::printf("%s: RESTED %u hours\n", name.c_str(), rested->mHours);
                    if (rested->mLevelUp)
                        std::printf("%s: LEVEL UP READY\n", name.c_str());
                }
                else if (const auto* moves = std::get_if<Protocol::ObjectMoves>(&message))
                {
                    for (const Protocol::ObjectMove& move : moves->mObjects)
                        std::printf("%s: MOVED %u:%d at (%.0f, %.0f, %.0f) turned (%.2f, %.2f, %.2f)\n", name.c_str(),
                            move.mRefNum.mIndex, move.mRefNum.mContentFile, move.mPosition.mX, move.mPosition.mY,
                            move.mPosition.mZ, move.mRotation.mX, move.mRotation.mY, move.mRotation.mZ);
                }
                else if (const auto* choice = std::get_if<Protocol::Choice>(&message))
                {
                    std::string buttons;
                    for (const std::string& button : choice->mButtons)
                        buttons += (buttons.empty() ? "" : " | ") + button;
                    std::printf("%s: choice: %s [%s]\n", name.c_str(), choice->mText.c_str(), buttons.c_str());
                }
                else if (const auto* jail = std::get_if<Protocol::JailSentence>(&message))
                {
                    std::string skills;
                    for (const Protocol::JailSentence::Skill& skill : jail->mSkills)
                        skills += (skills.empty() ? "" : ", ") + std::to_string(skill.mSkill) + (skill.mChange > 0 ? "+" : "-")
                            + "=" + std::to_string(skill.mValue);
                    std::printf("%s: JAIL %u days; skills %s\n", name.c_str(), static_cast<unsigned>(jail->mDays),
                        skills.empty() ? "unchanged" : skills.c_str());
                }
                else if (const auto* times = std::get_if<Protocol::ResetTimes>(&message))
                {
                    for (const Protocol::ResetTimes::Cell& cell : times->mCells)
                        std::printf("%s: RESET %s in %u s\n", name.c_str(), cell.mCell.c_str(), cell.mSeconds);
                    for (const Protocol::ResetTimes::Object& object : times->mObjects)
                        std::printf("%s: RESET object %u in %u s\n", name.c_str(), object.mRefNum.mIndex, object.mSeconds);
                }
                else if (const auto* locks = std::get_if<Protocol::LockStates>(&message))
                {
                    std::string list;
                    for (const Protocol::PhaseState::Lock& lock : locks->mLocks)
                        list += " " + std::to_string(lock.mRefNum.mIndex) + "=" + std::to_string(lock.mLevel)
                            + (lock.mLocked ? " locked" : " unlocked") + (lock.mDisarmed ? " disarmed," : ",");
                    std::printf("%s: LOCKS%s\n", name.c_str(), list.c_str());
                }
                else if (const auto* contents = std::get_if<Protocol::ContainerContents>(&message))
                {
                    std::string items;
                    std::vector<std::string>& seen = seenContents[contents->mContainer.mIndex];
                    seen.clear();
                    for (const Protocol::InventoryItem& item : contents->mItems)
                    {
                        items += " " + item.mRecord + " x" + std::to_string(item.mCount) + ",";
                        seen.push_back(item.mRecord);
                    }
                    std::printf("%s: CONTAINER %u%s:%s\n", name.c_str(), contents->mContainer.mIndex,
                        contents->mLocked ? " (locked)" : "", items.empty() ? " empty" : items.c_str());
                    if (putBack && takeSent && !putBackAt && !reopenAt)
                        putBackAt = Clock::now() + std::chrono::milliseconds(1500);
                    if (!takeRecord.empty() && !takeSent && activateTarget
                        && contents->mContainer.mIndex == activateTarget->mIndex)
                    {
                        for (const Protocol::InventoryItem& item : contents->mItems)
                        {
                            if (Misc::StringUtils::ciEqual(item.mRecord, takeRecord))
                            {
                                endpoint->send(connection,
                                    Protocol::encode(Protocol::ClientMessage(
                                        Protocol::ContainerMove{ contents->mContainer, item.mRecord, 1, 1 })),
                                    Net::Delivery::Reliable);
                                std::printf("%s: takes %s\n", name.c_str(), item.mRecord.c_str());
                                takeSent = true;
                            }
                        }
                    }
                }
                else if (const auto* phase = std::get_if<Protocol::PhaseState>(&message))
                {
                    std::string objects;
                    for (const auto& [refNum, enabled] : phase->mObjects)
                        objects += " " + std::to_string(refNum.mIndex) + (enabled ? "+" : "-");
                    for (const Protocol::PhaseState::Lock& lock : phase->mLocks)
                        objects += " lock " + std::to_string(lock.mRefNum.mIndex) + "=" + std::to_string(lock.mLevel)
                            + (lock.mLocked ? " locked" : " unlocked");
                    std::printf("%s: phase:%s\n", name.c_str(), objects.empty() ? " nothing" : objects.c_str());
                }
                else if (const auto* journal = std::get_if<Protocol::JournalState>(&message))
                {
                    std::printf("%s: journal: %zu bytes\n", name.c_str(), journal->mRecords.size());
                    // The story moved on; earlier speakers may have more to say
                    if (!questTopic.empty() && !questDone && journalBytes != 0 && journal->mRecords.size() != journalBytes)
                    {
                        std::printf("%s: QUEST the journal changed; asking around again\n", name.c_str());
                        wouldNotTalk.clear();
                    }
                    journalBytes = journal->mRecords.size();
                }
                else if (const auto* reply = std::get_if<Protocol::DialogueReply>(&message))
                {
                    static const char* const statuses[]
                        = { "greets", "answers", "will not talk", "ends the conversation", "starts talking unasked" };
                    std::printf("%s: speaker %u %s (disposition %d, crime %d, gold %d)\n", name.c_str(),
                        reply->mActor.mIndex, reply->mStatus < 5 ? statuses[reply->mStatus] : "?", reply->mDisposition,
                        reply->mCrimeDisposition, reply->mGold);
                    // --resist says goodbye to an arresting guard
                    if (reply->mStatus == Protocol::DialogueReply::sForced && resist)
                    {
                        Protocol::DialogueAction goodbye;
                        goodbye.mKind = Protocol::DialogueAction::sGoodbye;
                        pendingAction = goodbye;
                        pendingAt = Clock::now() + std::chrono::seconds(2);
                    }
                    // Where the speaker stands and how far it's turned from facing this player
                    for (const Protocol::ActorState& a : last.mActors)
                    {
                        if (actorKey(a.mRefNum) != actorKey(reply->mActor))
                            continue;
                        const float toMe = std::atan2(last.mPosition.mX - a.mPosition.mX, last.mPosition.mY - a.mPosition.mY);
                        const float off = std::abs(std::remainder(toMe - a.mYaw, 6.2831853f)) * 57.29578f;
                        std::printf("%s:   SPEAKER at (%.0f, %.0f), turned %.0f degrees from facing me\n", name.c_str(),
                            a.mPosition.mX, a.mPosition.mY, off);
                    }
                    for (const Protocol::DialogueReply::Response& response : reply->mResponses)
                    {
                        ++responsesHeard;
                        std::printf("%s:   [%s] %.160s\n", name.c_str(), response.mTitle.c_str(), response.mText.c_str());
                    }
                    if (reply->mStatus == Protocol::DialogueReply::sStarted)
                        ++conversations;
                    if (reply->mStatus == Protocol::DialogueReply::sRefused && reply->mResponses.empty())
                    {
                        wouldNotTalk.insert(actorKey(reply->mActor)); // doesn't talk at all
                        talkTarget.reset();
                        talkSent = false;
                    }
                    else if (!questTopic.empty() && reply->mStatus == Protocol::DialogueReply::sEnded && saidGoodbye)
                    {
                        saidGoodbye = false;
                        askedQuest.clear();
                        talkSent = false;
                        if (!talkOrder.empty())
                            talkOrder.erase(talkOrder.begin());
                        if (questDone)
                            talker = false; // finished, stand there
                        else
                            talkTarget.reset();
                    }
                    else if (reply->mStatus == Protocol::DialogueReply::sRefused
                        || (reply->mStatus == Protocol::DialogueReply::sEnded && !saidGoodbye))
                    {
                        // Fighting or broken off: ask again later
                        talkAgainAt = Clock::now() + std::chrono::seconds(3);
                        pendingAction.reset();
                    }
                    else if (reply->mStatus != Protocol::DialogueReply::sEnded
                        && !(reply->mStatus == Protocol::DialogueReply::sForced && resist))
                    {
                        std::string topics;
                        for (std::size_t i = 0; i < reply->mTopics.size() && i < 8; ++i)
                            topics += (topics.empty() ? "" : ", ") + reply->mTopics[i].mName;
                        std::printf("%s:   %zu topics (%s%s), %zu choices%s\n", name.c_str(), reply->mTopics.size(),
                            topics.c_str(), reply->mTopics.size() > 8 ? ", ..." : "", reply->mChoices.size(),
                            reply->mGoodbye ? ", goodbye only" : "");
                        Protocol::DialogueAction next;
                        if (!questTopic.empty() && !questDone)
                        {
                            const auto lower = [](std::string text) {
                                for (char& c : text)
                                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                                return text;
                            };
                            // The first of the quest topics offered and not yet asked
                            auto offered = reply->mTopics.end();
                            for (std::size_t at = 0; at <= questTopic.size() && offered == reply->mTopics.end();)
                            {
                                const std::size_t comma = questTopic.find(',', at);
                                const std::string wanted = lower(questTopic.substr(at, comma == std::string::npos ? std::string::npos : comma - at));
                                if (!askedQuest.contains(wanted))
                                    offered = std::find_if(reply->mTopics.begin(), reply->mTopics.end(),
                                        [&](const Protocol::DialogueReply::Topic& t) { return lower(t.mName) == wanted; });
                                if (comma == std::string::npos)
                                    break;
                                at = comma + 1;
                            }
                            const auto choice = std::find_if(reply->mChoices.begin(), reply->mChoices.end(),
                                [&](const auto& c) { return c.first.find(questChoice) != std::string::npos; });
                            if (!reply->mChoices.empty())
                            {
                                next.mKind = Protocol::DialogueAction::sChoice;
                                next.mChoice = (choice != reply->mChoices.end() ? *choice : reply->mChoices.front()).second;
                                std::printf("%s: QUEST answers \"%s\"\n", name.c_str(),
                                    (choice != reply->mChoices.end() ? *choice : reply->mChoices.front()).first.c_str());
                                if (choice != reply->mChoices.end())
                                    questDone = true;
                            }
                            else if (offered != reply->mTopics.end())
                            {
                                next.mKind = Protocol::DialogueAction::sTopic;
                                next.mTopic = offered->mName;
                                askedQuest.insert(lower(offered->mName));
                                std::printf("%s: QUEST asks about %s\n", name.c_str(), next.mTopic.c_str());
                            }
                            else
                            {
                                // Wrong one or nothing to offer: goodbye, on to the next
                                next.mKind = Protocol::DialogueAction::sGoodbye;
                                saidGoodbye = true;
                                wouldNotTalk.insert(actorKey(reply->mActor));
                                std::printf("%s: QUEST not here; goodbye\n", name.c_str());
                            }
                        }
                        else if (!questTopic.empty())
                        {
                            next.mKind = Protocol::DialogueAction::sGoodbye;
                            saidGoodbye = true;
                            std::printf("%s: QUEST done; goodbye\n", name.c_str());
                        }
                        else if (!reply->mChoices.empty())
                        {
                            const auto lower = [](std::string text) {
                                for (char& c : text)
                                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                                return text;
                            };
                            std::string offered;
                            for (const auto& c : reply->mChoices)
                                offered += (offered.empty() ? "" : " | ") + c.first;
                            std::printf("%s:   CHOICES %s\n", name.c_str(), offered.c_str());
                            auto choice = reply->mChoices.begin();
                            if (!answerChoice.empty())
                            {
                                const auto wanted = std::find_if(reply->mChoices.begin(), reply->mChoices.end(),
                                    [&](const auto& c) { return lower(c.first).find(lower(answerChoice)) != std::string::npos; });
                                if (wanted != reply->mChoices.end())
                                    choice = wanted;
                            }
                            next.mKind = Protocol::DialogueAction::sChoice;
                            next.mChoice = choice->second;
                            std::printf("%s: answers \"%s\"\n", name.c_str(), choice->first.c_str());
                            ++answered;
                        }
                        else if (!reply->mGoodbye && asked < 3 && asked < static_cast<int>(reply->mTopics.size()))
                        {
                            next.mKind = Protocol::DialogueAction::sTopic;
                            next.mTopic = reply->mTopics[asked].mName;
                            std::printf("%s: asks about %s\n", name.c_str(), next.mTopic.c_str());
                            ++asked;
                        }
                        else
                        {
                            next.mKind = Protocol::DialogueAction::sGoodbye;
                            saidGoodbye = true;
                            std::printf("%s: says goodbye\n", name.c_str());
                        }
                        if (!holdTalk)
                        {
                            pendingAction = next;
                            pendingAt = Clock::now() + std::chrono::seconds(2);
                        }
                    }
                }
                else if (const auto* info = std::get_if<Protocol::AccountInfo>(&message))
                {
                    std::string characters;
                    for (const std::string& character : info->mCharacters)
                        characters += (characters.empty() ? "" : ", ") + character;
                    std::printf("%s: account: %s; characters: %s\n", name.c_str(), info->mNotice.c_str(),
                        characters.empty() ? "none" : characters.c_str());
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
                    std::string contents;
                    for (const Protocol::InventoryItem& item : inv->mItems)
                        contents += (contents.empty() ? "" : ", ") + item.mRecord + " x" + std::to_string(item.mCount)
                            + (item.mCharge != -1 ? " [" + std::to_string(item.mCharge) + "]" : std::string())
                            + (item.mSoul.empty() ? std::string() : " {" + item.mSoul + "}");
                    std::printf("%s: inventory has %zu stacks, %zu equipped: %s\n", name.c_str(), inv->mItems.size(),
                        equipped, contents.c_str());
                    inventoryStacks = inv->mItems.size();
                    told = inv->mItems;
                    dropSent.reset();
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
                    char shape[96] = "";
                    if (placed->mScale != 1.f || placed->mRotX != 0.f || placed->mRotY != 0.f)
                        std::snprintf(shape, sizeof(shape), " scale %.2f tilt %.2f %.2f", placed->mScale,
                            placed->mRotX, placed->mRotY);
                    std::printf("%s: sees %s placed as %u (%s)%s%s%s\n", name.c_str(), placed->mRecord.c_str(),
                        placed->mRefNum.mIndex, placed->mYours ? "its own" : "someone else's",
                        placed->mCharge != -1 ? (" [" + std::to_string(placed->mCharge) + "]").c_str() : "",
                        placed->mSoul.empty() ? "" : (" {" + placed->mSoul + "}").c_str(), shape);
                    placedByRecord[Misc::StringUtils::lowerCase(placed->mRecord)] = placed->mRefNum;
                    if (picker && !placed->mYours)
                    {
                        endpoint->send(connection,
                            Protocol::encode(Protocol::ClientMessage(Protocol::Activate{ placed->mRefNum })),
                            Net::Delivery::Reliable);
                        std::printf("%s: picks it up\n", name.c_str());
                    }
                }
                else if (const auto* c = std::get_if<Protocol::CharacterStats>(&message))
                {
                    float longBlade = -1;
                    for (const Protocol::StatValue& v : c->mSkills)
                        if (v.mId == "longblade")
                            longBlade = v.mBase;
                    std::printf("%s: character level %d, class %s, %zu attributes, %zu skills, long blade %.0f\n",
                        name.c_str(), c->mLevel, c->mClass.c_str(), c->mAttributes.size(), c->mSkills.size(), longBlade);
                    std::string damaged;
                    for (const auto* list : { &c->mAttributes, &c->mSkills })
                        for (const Protocol::StatValue& v : *list)
                            if (v.mDamage > 0)
                                damaged += " " + v.mId + " " + std::to_string(static_cast<int>(v.mBase)) + "-"
                                    + std::to_string(static_cast<int>(v.mDamage));
                    if (!damaged.empty())
                        std::printf("%s: DAMAGED%s\n", name.c_str(), damaged.c_str());
                    std::string spells;
                    for (const std::string& spell : c->mSpells)
                        spells += " " + spell;
                    std::printf("%s: knows%s\n", name.c_str(), spells.c_str());
                }
                else if (const auto* e = std::get_if<Protocol::PlayerEquipment>(&message))
                {
                    std::string worn;
                    for (const Protocol::InventoryItem& item : e->mItems)
                        worn += " " + item.mRecord + "@" + std::to_string(item.mSlot);
                    std::printf("%s: player %u wears%s\n", name.c_str(), e->mPlayerId, worn.c_str());
                }
                else if (const auto* ws = std::get_if<Protocol::WorldSound>(&message))
                {
                    ++soundsHeard;
                    // Each sound once per source; loops each time they start or stop
                    const std::string source = ws->mSound + ws->mFile + "@" + std::to_string(ws->mAttach) + ":"
                        + std::to_string(ws->mObject.mIndex) + ":" + std::to_string(ws->mPlayerId);
                    if (heardSounds.insert(source).second || ws->mVoice || ws->mLoop)
                        std::printf("%s: hears %s%s (%s)%s%s%s\n", name.c_str(), ws->mSound.c_str(), ws->mFile.c_str(),
                            ws->mAttach == 2 ? (ws->mPlayerId == welcome.mPlayerId ? "on me" : "on a player")
                                             : ws->mAttach == 1 ? ("on object " + std::to_string(ws->mObject.mIndex)
                                                                    + ":" + std::to_string(ws->mObject.mContentFile))
                                                                      .c_str()
                                                                : "at a place",
                            ws->mVoice ? " said: " : "", ws->mSubtitle.c_str(),
                            ws->mLoop == 1 ? " loops" : ws->mLoop == 2 ? " stops" : "");
                }
                else if (const auto* we = std::get_if<Protocol::WorldEffect>(&message))
                {
                    if (++effectsSeen <= 6)
                        std::printf("%s: sees effect %s at (%.0f, %.0f, %.0f); I am at (%.0f, %.0f, %.0f)\n", name.c_str(), we->mModel.c_str(), we->mPosition.mX, we->mPosition.mY, we->mPosition.mZ, last.mPosition.mX, last.mPosition.mY, last.mPosition.mZ);
                }
                else if (const auto* menu = std::get_if<Protocol::ChargenMenu>(&message))
                {
                    std::printf("%s: CHARGEN MENU %u\n", name.c_str(), menu->mMode);
                    // The answer for this menu (race 22, class 24, birthsign 23; review 28 is closed as it is)
                    const std::string wanted = menu->mMode == 22 ? "race " : menu->mMode == 23 ? "birth " : "class ";
                    for (std::size_t at = 0; at < chargenAnswers.size() && menu->mMode != 28;)
                    {
                        std::size_t end = chargenAnswers.find(';', at);
                        if (end == std::string::npos)
                            end = chargenAnswers.size();
                        const std::string answer = chargenAnswers.substr(at, end - at);
                        if (answer.rfind(wanted, 0) == 0 || (menu->mMode == 24 && answer.rfind("made ", 0) == 0))
                        {
                            std::printf("%s: CHARGEN answers %s\n", name.c_str(), answer.c_str());
                            endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(chargenChoice(answer))),
                                Net::Delivery::Reliable);
                        }
                        at = end + 1;
                    }
                    if (!chargenAnswers.empty())
                        endpoint->send(connection,
                            Protocol::encode(Protocol::ClientMessage(chargenChoice("done"))), Net::Delivery::Reliable);
                }
                else if (const auto* controls = std::get_if<Protocol::ControlState>(&message))
                {
                    std::string switches;
                    for (const auto& [switchName, enabled] : controls->mSwitches)
                        switches += " " + switchName + "=" + std::to_string(enabled);
                    std::printf("%s: CONTROLS chargen %u windows %u:%s\n", name.c_str(), controls->mChargen,
                        controls->mAllowedWindows, switches.c_str());
                }
                else if (const auto* looks = std::get_if<Protocol::PlayerAppearance>(&message))
                    std::printf("%s: LOOKS player %u race %s head %s hair %s female %u birthsign %s name %s\n",
                        name.c_str(), looks->mPlayerId, looks->mRace.c_str(), looks->mHead.c_str(),
                        looks->mHair.c_str(), looks->mFemale, looks->mBirthsign.c_str(), looks->mName.c_str());
                else if (const auto* clock = std::get_if<Protocol::WorldClock>(&message))
                {
                    std::string weather;
                    for (const Protocol::WorldClock::RegionWeather& each : clock->mWeather)
                        weather += " " + each.mRegion + "=" + each.mWeather;
                    std::printf("%s: CLOCK day %d hour %.2f scale %.0f;%s\n", name.c_str(), clock->mDaysPassed,
                        clock->mHour, clock->mTimeScale, weather.c_str());
                }
                else if (const auto* pp = std::get_if<Protocol::PickpocketState>(&message))
                {
                    std::string items;
                    for (const Protocol::InventoryItem& item : pp->mItems)
                        items += " " + item.mRecord + " x" + std::to_string(item.mCount) + ",";
                    std::printf("%s: PICKPOCKET %u:%d %s:%s\n", name.c_str(), pp->mActor.mIndex, pp->mActor.mContentFile,
                        pp->mOpen ? "open" : "caught", items.empty() ? " nothing" : items.c_str());
                }
                else if (const auto* as = std::get_if<Protocol::PlayerActiveSpells>(&message))
                {
                    std::string list;
                    for (const Protocol::ActiveSpellState& spell : as->mSpells)
                    {
                        list += " " + spell.mName + " [";
                        for (const Protocol::ActiveEffectState& effect : spell.mEffects)
                            list += " " + effect.mEffectId + " " + std::to_string(static_cast<int>(effect.mMagnitude)) + " for "
                                + std::to_string(static_cast<int>(effect.mTimeLeft)) + "s";
                        list += " ]";
                    }
                    std::printf("%s: in effect:%s\n", name.c_str(), list.empty() ? " nothing" : list.c_str());
                }
                else if (std::get_if<Protocol::ActorEquipment>(&message))
                    ++npcEquipment;
                else if (const auto* l = std::get_if<Protocol::PlayerLeft>(&message))
                    std::printf("%s: sees player %u leave\n", name.c_str(), l->mPlayerId);
                else if (const auto* s = std::get_if<Protocol::Snapshot>(&message))
                {
                    if (reportMagicka)
                    {
                        const int second = static_cast<int>(std::chrono::duration<double>(Clock::now() - start).count());
                        if (second != magickaReported)
                        {
                            magickaReported = second;
                            std::printf("%s: MAGICKA %.3f of %.0f at tick %u\n", name.c_str(), s->mStats.mMagicka,
                                s->mStats.mMagickaBase, s->mTick);
                        }
                    }
                    if (s->mAckedInput + 10 < sequence)
                        ++staleAcks;
                    // Far away without a teleport flag: a client would snap
                    if (snapshots > 0 && s->mTeleports == last.mTeleports
                        && std::hypot(s->mPosition.mX - last.mPosition.mX, s->mPosition.mY - last.mPosition.mY) > 4096.f)
                        std::printf("%s: JUMP without a teleport, to (%.0f, %.0f)\n", name.c_str(), s->mPosition.mX,
                            s->mPosition.mY);
                    if (drift)
                    {
                        for (const Protocol::ActorState& a : s->mActors)
                        {
                            Spread& spread = spreads[(static_cast<std::uint64_t>(static_cast<std::uint32_t>(a.mRefNum.mContentFile)) << 32) | a.mRefNum.mIndex];
                            const float at[3] = { a.mPosition.mX, a.mPosition.mY, a.mPosition.mZ };
                            float moved = 0;
                            for (int i = 0; i < 3; ++i)
                            {
                                spread.mMin[i] = std::min(spread.mMin[i], at[i]);
                                spread.mMax[i] = std::max(spread.mMax[i], at[i]);
                                if (spread.mSamples > 0)
                                    moved += (at[i] - spread.mLast[i]) * (at[i] - spread.mLast[i]);
                                spread.mLast[i] = at[i];
                            }
                            if (spread.mSamples > 0 && moved > 0.0001f && moved < 64.f)
                                ++spread.mSmallMoves;
                            ++spread.mSamples;
                            ++spread.mIdles[std::min<std::uint8_t>(a.mIdle, 9)];
                        }
                    }
                    if (const auto reported = reports.find(s->mAckedInput); reported != reports.end())
                    {
                        const float gap = std::hypot(s->mPosition.mX - reported->second.mX,
                            s->mPosition.mY - reported->second.mY, s->mPosition.mZ - reported->second.mZ);
                        ++reportAnswers;
                        reportClose += gap <= 16.f;
                        reportMaxGap = std::max(reportMaxGap, gap);
                        if (reportAnswers <= 3 || gap > 16.f)
                            std::printf("%s: REPORT input %u reported (%.0f, %.0f, %.0f), the body is at (%.0f, %.0f, %.0f)\n",
                                name.c_str(), s->mAckedInput, reported->second.mX, reported->second.mY,
                                reported->second.mZ, s->mPosition.mX, s->mPosition.mY, s->mPosition.mZ);
                        // Corrected like a client: walk on from where the server has the body
                        if (gap > 16.f)
                            reportFrom = Protocol::Vec3{ s->mPosition.mX, s->mPosition.mY, s->mPosition.mZ };
                    }
                    reports.erase(reports.begin(), reports.upper_bound(s->mAckedInput));
                    last = *s;
                    ++snapshots;
                    if (watchMade)
                    {
                        for (const Protocol::ActorState& a : s->mActors)
                        {
                            if (a.mRefNum.mContentFile >= 0 || (watchActor != 0 && a.mRefNum.mIndex != watchActor))
                                continue;
                            const auto printed = watchPrinted.find(a.mRefNum.mIndex);
                            if (printed == watchPrinted.end()
                                || std::abs(printed->second.mX - a.mPosition.mX) + std::abs(printed->second.mY - a.mPosition.mY)
                                        + std::abs(printed->second.mZ - a.mPosition.mZ) > 40.f)
                            {
                                watchPrinted[a.mRefNum.mIndex] = a.mPosition;
                                std::printf("%s: WATCH copy %u at (%.0f, %.0f, %.0f)\n", name.c_str(), a.mRefNum.mIndex,
                                    a.mPosition.mX, a.mPosition.mY, a.mPosition.mZ);
                            }
                        }
                    }
                    else if (watchActor != 0)
                    {
                        bool seen = false;
                        for (const Protocol::ActorState& a : s->mActors)
                        {
                            if (a.mRefNum.mIndex == watchActor && a.mRefNum.mContentFile >= 0)
                            {
                                ++watchSeen;
                                watchLast = a.mPosition;
                                seen = true;
                                break;
                            }
                        }
                        // Into or out of view: its cell, or this character's phase
                        if (seen != watchInView)
                            std::printf("%s: WATCH actor %u %s\n", name.c_str(), watchActor,
                                seen ? "comes into view" : "leaves view");
                        watchInView = seen;
                    }
                    // Each cast an actor starts, as clients start it.
                    for (const Protocol::ActorState& a : s->mActors)
                    {
                        const std::uint64_t actorKey = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(a.mRefNum.mContentFile)) << 32) | a.mRefNum.mIndex;
                        const bool casting = (a.mFlags & Protocol::ActorState::sCasting) != 0;
                        if (casting && !castingActors[actorKey])
                            std::printf("%s: CAST actor %u:%d starts casting %s (stance %u)\n", name.c_str(),
                                a.mRefNum.mIndex, a.mRefNum.mContentFile, a.mSpell.c_str(), a.mStance);
                        castingActors[actorKey] = casting;
                    }
                    for (const Protocol::PlayerState& other : s->mPlayers)
                    {
                        const auto seen = othersPresses.find(other.mPlayerId);
                        if (seen != othersPresses.end() && seen->second != other.mAttacks)
                            ++othersPressesSeen;
                        othersPresses[other.mPlayerId] = other.mAttacks;
                    }
                    if (!castSpell.empty() && snapshots == 1)
                    {
                        Protocol::SelectMagic select;
                        select.mSpell = ESMRefText(castSpell);
                        endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(select)), Net::Delivery::Reliable);
                        std::printf("%s: readies %s\n", name.c_str(), select.mSpell.c_str());
                    }
                    if (!equip.empty())
                    {
                        std::stringstream items(equip);
                        std::string item;
                        while (std::getline(items, item, ','))
                        {
                            Protocol::UseItem use;
                            use.mRecord = ESMRefText(item);
                            endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(use)), Net::Delivery::Reliable);
                            std::printf("%s: equips %s\n", name.c_str(), use.mRecord.c_str());
                        }
                        equip.clear();
                    }
                    if (talker && !talkTarget && !talkOrder.empty())
                    {
                        if (talkOrder.front().front() != '@')
                        {
                            const auto index = static_cast<std::uint32_t>(std::stoul(talkOrder.front()));
                            for (const Protocol::ActorState& a : s->mActors)
                                if (a.mRefNum.mIndex == index && a.mRefNum.mContentFile >= 0)
                                    talkTarget = a.mRefNum;
                        }
                        if (!talkTarget && talkOrder.front().front() != '@' && ++orderMisses == 150)
                        {
                            std::string all;
                            for (const Protocol::ActorState& a : s->mActors)
                                all += " " + std::to_string(a.mRefNum.mContentFile) + ":" + std::to_string(a.mRefNum.mIndex);
                            std::printf("%s: QUEST speaker %s is not in view; in view:%s\n", name.c_str(),
                                talkOrder.front().c_str(), all.c_str());
                        }
                    }
                    else if (talker && !talkTarget)
                    {
                        float best = 1e9f;
                        for (const Protocol::ActorState& a : s->mActors)
                        {
                            const float d = std::hypot(a.mPosition.mX - s->mPosition.mX, a.mPosition.mY - s->mPosition.mY);
                            if ((a.mFlags & Protocol::ActorState::sDead) == 0 && !wouldNotTalk.contains(actorKey(a.mRefNum))
                                && d < best)
                            {
                                best = d;
                                talkTarget = a.mRefNum;
                            }
                        }
                    }
                    if (fighter)
                    {
                        if (ownHealthStart < 0)
                            ownHealthStart = s->mStats.mHealth;
                        ownHealthLow = std::min(ownHealthLow, s->mStats.mHealth);
                        if (s->mDead && !wasDead)
                        {
                            ++deaths;
                            std::printf("%s: died\n", name.c_str());
                        }
                        else if (!s->mDead && wasDead)
                        {
                            ++respawns;
                            std::printf("%s: respawned at (%.0f, %.0f, %.0f) in %s, health %.0f\n", name.c_str(),
                                s->mPosition.mX, s->mPosition.mY, s->mPosition.mZ,
                                s->mCell.empty() ? "the exterior" : s->mCell.c_str(), s->mStats.mHealth);
                            target.reset(); // somewhere else now
                            inReachSince.reset();
                        }
                        wasDead = s->mDead != 0;
                        const std::uint8_t newReactions = s->mReactions & ~lastReactions;
                        ownRecoils += (newReactions & Protocol::Input::sHit) != 0;
                        ownKnockdowns += (newReactions & Protocol::Input::sKnockdown) != 0;
                        lastReactions = s->mReactions;
                        if (!target)
                        {
                            float nearest = 1e9f;
                            for (const Candidate& a : candidatesOf(*s))
                            {
                                const float d = std::hypot(a.mPosition.mX - s->mPosition.mX, a.mPosition.mY - s->mPosition.mY);
                                if (fightActor != 0 && (a.mKey & 0xffffffffu) != fightActor)
                                    continue;
                                if (!a.mDead && d < nearest)
                                {
                                    nearest = d;
                                    target = a.mKey;
                                    targetHealthStart = a.mHealth;
                                    targetHealthLow = a.mHealth;
                                }
                            }
                            if (target)
                                std::printf("%s: fights actor %llu, %.0f units away\n", name.c_str(),
                                    static_cast<unsigned long long>(*target), nearest);
                        }
                        for (const Candidate& c : candidatesOf(*s))
                        {
                            if (target && c.mKey == *target)
                            {
                                targetHealthLow = std::min<int>(targetHealthLow, c.mHealth);
                                ++targetSeen;
                                if (c.mActor != nullptr)
                                {
                                    const Protocol::ActorState& a = *c.mActor;
                                    targetRun += (a.mFlags & Protocol::ActorState::sRun) != 0;
                                    targetAttack += (a.mFlags & Protocol::ActorState::sAttack) != 0;
                                    targetHit += (a.mFlags & Protocol::ActorState::sHit) != 0;
                                    targetDrawn += a.mStance == 1;
                                }
                                if (c.mDead && !targetDied)
                                {
                                    targetDied = true;
                                    std::printf("%s: the target died\n", name.c_str());
                                }
                            }
                        }
                    }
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
        if (talkAgainAt && now >= *talkAgainAt)
        {
            talkAgainAt.reset();
            talkSent = false;
            asked = 0;
        }
        // Console step of the talk order: send it, then give the server a moment
        if (joined && talker && !talkTarget && !talkOrder.empty() && talkOrder.front().front() == '@')
        {
            if (!consoleWait)
            {
                endpoint->send(connection,
                    Protocol::encode(Protocol::ClientMessage(Protocol::TestConsole{ talkOrder.front().substr(1) })),
                    Net::Delivery::Reliable);
                std::printf("%s: QUEST runs %s\n", name.c_str(), talkOrder.front().substr(1).c_str());
                consoleWait = now + std::chrono::seconds(2);
            }
            else if (now >= *consoleWait)
            {
                consoleWait.reset();
                talkOrder.erase(talkOrder.begin());
            }
        }
        if (joined && nextStep < steps.size()
            && now - start > std::chrono::milliseconds(6000 + 2500 * static_cast<int>(nextStep)))
        {
            const std::string& step = steps[nextStep++];
            const auto objectOf = [&](const std::string& text) {
                if (text.rfind("placed:", 0) == 0)
                {
                    std::string record = Misc::StringUtils::lowerCase(text.substr(7));
                    auto found = placedByRecord.find(record);
                    if (found == placedByRecord.end())
                    {
                        std::replace(record.begin(), record.end(), '_', ' ');
                        found = placedByRecord.find(record);
                    }
                    return found != placedByRecord.end() ? found->second : Protocol::RefNum{};
                }
                const std::size_t colon = text.find(':');
                return Protocol::RefNum{ static_cast<std::uint32_t>(std::stoul(text.substr(0, colon))),
                    colon == std::string::npos ? 1 : std::stoi(text.substr(colon + 1)) };
            };
            std::printf("%s: STEP %s\n", name.c_str(), step.c_str());
            if (step[0] == '@')
                endpoint->send(connection,
                    Protocol::encode(Protocol::ClientMessage(Protocol::TestConsole{ step.substr(1) })),
                    Net::Delivery::Reliable);
            else if (step.rfind("press ", 0) == 0)
                endpoint->send(connection,
                    Protocol::encode(Protocol::ClientMessage(Protocol::ChoiceAnswer{ std::stoi(step.substr(6)) })),
                    Net::Delivery::Reliable);
            else if (step.rfind("equip ", 0) == 0)
                endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(Protocol::UseItem{ step.substr(6) })),
                    Net::Delivery::Reliable); // as a player uses an item from its inventory
            else if (step.rfind("rest ", 0) == 0)
            {
                // "rest HOURS SLEEP", like the rest window's button
                const std::size_t gap = step.find(' ', 5);
                const int hours = std::stoi(step.substr(5, gap - 5));
                const int sleep = gap == std::string::npos ? 0 : std::stoi(step.substr(gap + 1));
                endpoint->send(connection,
                    Protocol::encode(Protocol::ClientMessage(Protocol::Rest{
                        static_cast<std::uint8_t>(hours), static_cast<std::uint8_t>(sleep) })),
                    Net::Delivery::Reliable);
            }
            else if (step == "wait")
            {
            }
            else if (step.rfind("service ", 0) == 0)
            {
                // "service barter|repair|spells|training|travel", as the dialogue window's buttons
                static const std::map<std::string, int> services{ { "barter", 1 }, { "repair", 2 }, { "spells", 3 },
                    { "training", 4 }, { "travel", 5 }, { "spellmaking", 6 }, { "enchanting", 7 } };
                const auto found = services.find(step.substr(8));
                Protocol::DialogueAction action;
                action.mKind = Protocol::DialogueAction::sService;
                action.mChoice = found != services.end() ? found->second : 0;
                holdTalk = true;
                pendingAction.reset();
                endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(action)), Net::Delivery::Reliable);
            }
            else if (step.rfind("make-spell ", 0) == 0 || step.rfind("enchant ", 0) == 0 || step.rfind("brew ", 0) == 0)
            {
                // "make-spell NAME,EFFECT,RANGE,MIN,MAX,DURATION" from the open spellmaking window;
                // "enchant ITEM,STYLE,NAME,EFFECT,RANGE,MIN,MAX,DURATION" with a filled soul gem, from the open
                // enchanting window or (no window) one's own; "brew NAME,COUNT,INGREDIENT,..."
                const std::size_t space = step.find(' ');
                const std::string verb = step.substr(0, space);
                std::vector<std::string> parts;
                std::string rest = step.substr(space + 1);
                for (std::size_t at = 0; at <= rest.size();)
                {
                    const std::size_t comma = rest.find(',', at);
                    parts.push_back(rest.substr(at, comma == std::string::npos ? std::string::npos : comma - at));
                    if (comma == std::string::npos)
                        break;
                    at = comma + 1;
                }
                Protocol::ServiceUse use;
                const auto effectAt = [&](std::size_t i) {
                    Protocol::MagicEffect effect;
                    effect.mEffect = parts.at(i);
                    effect.mRange = std::stoi(parts.at(i + 1));
                    effect.mMagnitudeMin = std::stoi(parts.at(i + 2));
                    effect.mMagnitudeMax = std::stoi(parts.at(i + 3));
                    effect.mDuration = std::stoi(parts.at(i + 4));
                    use.mEffects.push_back(effect);
                };
                if (verb == "make-spell" && serviceActor)
                {
                    use.mActor = *serviceActor;
                    use.mService = 6;
                    use.mName = parts.at(0);
                    effectAt(1);
                }
                else if (verb == "enchant")
                {
                    if (serviceActor)
                        use.mActor = *serviceActor;
                    use.mService = 7;
                    use.mCastStyle = std::stoi(parts.at(1));
                    use.mName = parts.at(2);
                    effectAt(3);
                    for (const Protocol::InventoryItem& item : told)
                    {
                        if (Misc::StringUtils::ciEqual(item.mRecord, parts.at(0)) && use.mItem.mRecord.empty())
                            use.mItem = item;
                        if (!item.mSoul.empty() && use.mGem.mRecord.empty())
                            use.mGem = item;
                    }
                    use.mItem.mCount = 1;
                    use.mGem.mCount = 1;
                }
                else if (verb == "brew")
                {
                    use.mService = 100;
                    use.mName = parts.at(0);
                    use.mCount = std::stoi(parts.at(1));
                    for (std::size_t i = 2; i < parts.size(); ++i)
                        for (const Protocol::InventoryItem& item : told)
                            if (Misc::StringUtils::ciEqual(item.mRecord, parts[i]))
                            {
                                use.mIngredients.push_back(item);
                                break;
                            }
                }
                endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(use)), Net::Delivery::Reliable);
            }
            else if (step.rfind("persuade ", 0) == 0)
            {
                // "persuade N": admire, intimidate, taunt, bribe 10, 100, 1000 (0..5)
                Protocol::DialogueAction action;
                action.mKind = Protocol::DialogueAction::sPersuade;
                action.mChoice = std::stoi(step.substr(9));
                holdTalk = true;
                pendingAction.reset();
                endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(action)), Net::Delivery::Reliable);
            }
            else if (step.rfind("chargen ", 0) == 0)
                // "chargen race RACE,FEMALE,HEAD,HAIR|class ID|birth ID|name NAME|made NAME,SPEC,A1,..,m5|done", as
                // character creation's menus send them
                endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(chargenChoice(step.substr(8)))),
                    Net::Delivery::Reliable);
            else if (step.rfind("repair-own ", 0) == 0 || step.rfind("recharge ", 0) == 0)
            {
                // "repair-own ITEM,TOOL", "recharge ITEM,GEM": the first of each the server told, as the windows'
                // item buttons
                const bool repairing = step.rfind("repair-own ", 0) == 0;
                const std::string rest = step.substr(repairing ? 11 : 9);
                const std::size_t gap = rest.find(',');
                const std::string item = rest.substr(0, gap);
                const std::string tool = gap == std::string::npos ? std::string() : rest.substr(gap + 1);
                Protocol::ServiceUse use;
                use.mService = static_cast<std::uint8_t>(repairing ? 101 : 102);
                for (const Protocol::InventoryItem& each : told)
                {
                    if (use.mItem.mRecord.empty() && Misc::StringUtils::ciEqual(each.mRecord, item))
                        use.mItem = each;
                    if (use.mGem.mRecord.empty() && Misc::StringUtils::ciEqual(each.mRecord, tool)
                        && (repairing || !each.mSoul.empty()))
                        use.mGem = each;
                }
                use.mGem.mCount = 1;
                std::printf("%s: %s \"%s\" (%d, %.1f) with \"%s\" (%d)%s\n", name.c_str(),
                    repairing ? "repairs" : "recharges", item.c_str(), use.mItem.mCharge, use.mItem.mEnchantCharge,
                    tool.c_str(), use.mGem.mCharge,
                    use.mItem.mRecord.empty() || use.mGem.mRecord.empty() ? " (not carried)" : "");
                endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(use)), Net::Delivery::Reliable);
            }
            else if (step.rfind("serve ", 0) == 0 && serviceActor)
            {
                // "serve training SKILL|spells SPELL|travel CELL|repair RECORD", as each window's buttons
                static const std::map<std::string, int> services{ { "repair", 2 }, { "spells", 3 }, { "training", 4 },
                    { "travel", 5 } };
                const std::size_t gap = step.find(' ', 6);
                const auto found = services.find(step.substr(6, gap - 6));
                Protocol::ServiceUse use;
                use.mActor = *serviceActor;
                use.mService = static_cast<std::uint8_t>(found != services.end() ? found->second : 0);
                const std::string what = gap == std::string::npos ? std::string() : step.substr(gap + 1);
                if (use.mService == 2)
                {
                    for (const Protocol::InventoryItem& item : told)
                        if (Misc::StringUtils::ciEqual(item.mRecord, what) && item.mCharge != -1)
                        {
                            use.mItem = item;
                            break;
                        }
                }
                else
                    use.mId = what;
                endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(use)), Net::Delivery::Reliable);
            }
            else if ((step.rfind("buy ", 0) == 0 || step.rfind("sell ", 0) == 0) && goods)
            {
                // "buy|sell RECORD COUNT OFFER": OFFER is what the player pays or asks
                const bool buying = step[0] == 'b';
                const std::string rest = step.substr(buying ? 4 : 5);
                const std::size_t offerAt = rest.rfind(' ');
                const std::size_t countAt = rest.rfind(' ', offerAt - 1);
                const std::string record = rest.substr(0, countAt);
                const int count = std::stoi(rest.substr(countAt + 1, offerAt - countAt - 1));
                const int offer = std::stoi(rest.substr(offerAt + 1));
                Protocol::Trade trade;
                trade.mMerchant = goods->mActor;
                trade.mBalance = buying ? -offer : offer;
                for (const Protocol::InventoryItem& item : buying ? goods->mGoods : told)
                {
                    if (!Misc::StringUtils::ciEqual(item.mRecord, record) || item.mCount < count || item.mSlot >= 0)
                        continue;
                    Protocol::InventoryItem line = item;
                    line.mCount = count;
                    line.mSlot = -1;
                    (buying ? trade.mBought : trade.mSold).push_back(line);
                    break;
                }
                std::printf("%s: offers %d to %s %s x%d\n", name.c_str(), trade.mBalance, buying ? "buy" : "sell",
                    record.c_str(), count);
                endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(trade)), Net::Delivery::Reliable);
            }
            else if (step.rfind("drop ", 0) == 0)
            {
                // "drop RECORD [SOUL]": the first stack of it the server told, with that soul if given
                Protocol::Drop drop;
                const std::size_t gap = step.find(' ', 5);
                drop.mRecord = step.substr(5, gap == std::string::npos ? std::string::npos : gap - 5);
                const std::string soul = gap == std::string::npos ? std::string() : step.substr(gap + 1);
                for (const Protocol::InventoryItem& item : told)
                {
                    if (!Misc::StringUtils::ciEqual(item.mRecord, drop.mRecord)
                        || (!soul.empty() && !Misc::StringUtils::ciEqual(item.mSoul, soul)))
                        continue;
                    drop.mRecord = item.mRecord;
                    drop.mCharge = item.mCharge;
                    drop.mEnchantCharge = item.mEnchantCharge;
                    drop.mSoul = item.mSoul;
                    break;
                }
                drop.mCount = 1;
                drop.mPosition = last.mPosition;
                drop.mLocalObject = { static_cast<std::uint32_t>(++juggles), -1 };
                endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(drop)), Net::Delivery::Reliable);
            }
            else if (step == "sneak" || step == "unsneak")
                sneaking = step == "sneak"; // from now on
            else if (step == "ready")
                holdWeapon = true; // what it holds out, from now on
            else if (step == "ready magic")
                holdMagic = true; // its spell ready, from now on
            else if (step.rfind("aim ", 0) == 0)
            {
                // "aim YAW PITCH" in degrees, pitch positive down, from now on
                const std::size_t gap = step.find(' ', 4);
                yaw = std::stof(step.substr(4, gap - 4)) * 0.0174533f;
                aimPitch = gap == std::string::npos ? 0.f : std::stof(step.substr(gap + 1)) * 0.0174533f;
            }
            else if (step == "swing")
                ++attacks; // one press: a swing, or a cast with magic ready
            else if (step.rfind("select-item ", 0) == 0)
            {
                Protocol::SelectMagic select;
                select.mItem = ESMRefText(step.substr(12));
                endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(select)), Net::Delivery::Reliable);
            }
            else if (step.rfind("select ", 0) == 0)
            {
                Protocol::SelectMagic select;
                select.mSpell = ESMRefText(step.substr(7));
                endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(select)), Net::Delivery::Reliable);
            }
            else if (step == "talk" || step.rfind("talk-nearest ", 0) == 0)
            {
                // Nearest living actor in view, or of those listed (talk-nearest 1,2,3 as indices)
                std::set<std::uint32_t> among;
                if (step != "talk")
                {
                    std::stringstream list(step.substr(13));
                    for (std::string index; std::getline(list, index, ',');)
                        if (!index.empty())
                            among.insert(static_cast<std::uint32_t>(std::stoul(index)));
                }
                const Protocol::ActorState* nearest = nullptr;
                float best = 1e9f;
                for (const Protocol::ActorState& a : last.mActors)
                {
                    const float d = std::hypot(a.mPosition.mX - last.mPosition.mX, a.mPosition.mY - last.mPosition.mY);
                    if ((a.mFlags & Protocol::ActorState::sDead) == 0 && d < best
                        && (among.empty() || among.contains(a.mRefNum.mIndex)))
                    {
                        best = d;
                        nearest = &a;
                    }
                }
                if (nearest != nullptr && !among.empty() && best > 100.f)
                {
                    // Out of reach: first stand beside it (needs --test-console). SetPos keeps to the cell it's in;
                    // Position takes the player outside, as vanilla does
                    const float dx = last.mPosition.mX - nearest->mPosition.mX;
                    const float dy = last.mPosition.mY - nearest->mPosition.mY;
                    const float scale = 70.f / std::max(1.f, std::hypot(dx, dy));
                    char line[200];
                    std::snprintf(line, sizeof(line),
                        "Player->SetPos x %.0f;;Player->SetPos y %.0f;;Player->SetPos z %.0f",
                        nearest->mPosition.mX + dx * scale, nearest->mPosition.mY + dy * scale,
                        nearest->mPosition.mZ + 20.f);
                    endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(Protocol::TestConsole{ line })),
                        Net::Delivery::Reliable);
                    best = 70.f;
                }
                if (nearest != nullptr)
                {
                    std::printf("%s: talks to %u, %.0f units away\n", name.c_str(), nearest->mRefNum.mIndex, best);
                    endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(Protocol::Talk{ nearest->mRefNum })),
                        Net::Delivery::Reliable);
                }
            }
            else if (step.rfind("pick ", 0) == 0)
            {
                // Face it, then one swing of the held lockpick or probe
                endpoint->send(connection,
                    Protocol::encode(Protocol::ClientMessage(Protocol::UseTool{ objectOf(step.substr(5)) })),
                    Net::Delivery::Reliable);
                ++attacks;
            }
            else
            {
                const std::size_t space = step.find(' ');
                const std::string verb = step.substr(0, space);
                const std::string rest = space == std::string::npos ? std::string() : step.substr(space + 1);
                const std::size_t space2 = rest.find(' ');
                const Protocol::RefNum object = objectOf(rest.substr(0, space2));
                const std::string record = space2 == std::string::npos ? std::string() : rest.substr(space2 + 1);
                if (verb == "use" || verb == "pickup") // pickup: a book's or scroll's Take button
                    endpoint->send(connection,
                        Protocol::encode(Protocol::ClientMessage(
                            Protocol::Activate{ object, static_cast<std::uint8_t>(verb == "pickup" ? 1 : 0) })),
                        Net::Delivery::Reliable);
                else if (verb == "talk")
                    endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(Protocol::Talk{ object })),
                        Net::Delivery::Reliable);
                else if (verb == "close") // the container or pickpocket window
                    endpoint->send(connection,
                        Protocol::encode(Protocol::ClientMessage(Protocol::ContainerClose{ object })),
                        Net::Delivery::Reliable);
                else if (verb == "take" || verb == "put")
                    endpoint->send(connection,
                        Protocol::encode(Protocol::ClientMessage(Protocol::ContainerMove{
                            object, record, 1, static_cast<std::uint8_t>(verb == "take" ? 1 : 0) })),
                        Net::Delivery::Reliable);
                else if (verb == "take-other") // the first item that isn't RECORD, for random contents
                {
                    for (const std::string& seen : seenContents[object.mIndex])
                    {
                        if (Misc::StringUtils::ciEqual(seen, record))
                            continue;
                        std::printf("%s: takes %s\n", name.c_str(), seen.c_str());
                        endpoint->send(connection,
                            Protocol::encode(
                                Protocol::ClientMessage(Protocol::ContainerMove{ object, seen, 1, 1 })),
                            Net::Delivery::Reliable);
                        break;
                    }
                }
            }
        }
        if (putBackAt && now >= *putBackAt && activateTarget)
        {
            endpoint->send(connection,
                Protocol::encode(Protocol::ClientMessage(Protocol::ContainerMove{ *activateTarget, takeRecord, 1, 0 })),
                Net::Delivery::Reliable);
            std::printf("%s: puts back %s\n", name.c_str(), takeRecord.c_str());
            putBackAt.reset();
            putBack = false;
            reopenAt = now + std::chrono::milliseconds(1500);
        }
        if (reopenAt && now >= *reopenAt && activateTarget)
        {
            endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(Protocol::Activate{ *activateTarget })),
                Net::Delivery::Reliable);
            std::printf("%s: opens it again\n", name.c_str());
            reopenAt.reset();
        }
        if (joined && activateTarget && !activateSent && now - start > std::chrono::seconds(7))
        {
            endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(Protocol::Activate{ *activateTarget })),
                Net::Delivery::Reliable);
            std::printf("%s: activates %u\n", name.c_str(), activateTarget->mIndex);
            activateSent = true;
        }
        if (joined && !consoleLine.empty() && !consoleSent && now - start > std::chrono::seconds(4))
        {
            endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(Protocol::TestConsole{ consoleLine })),
                Net::Delivery::Reliable);
            std::printf("%s: runs %s\n", name.c_str(), consoleLine.c_str());
            consoleSent = true;
        }
        if (pendingAction && now >= pendingAt)
        {
            sendDialogue(*pendingAction);
            pendingAction.reset();
        }
        if (juggler && joined && now >= nextDrop && (!dropSent || now - *dropSent > std::chrono::seconds(3)))
        {
            // Drop one unequipped thing; the partner picks it up and drops it back
            for (const Protocol::InventoryItem& item : told)
            {
                if (item.mSlot >= 0)
                    continue;
                Protocol::Drop drop;
                drop.mRecord = item.mRecord;
                drop.mCount = 1;
                drop.mPosition = last.mPosition;
                drop.mLocalObject = { static_cast<std::uint32_t>(++juggles), -1 };
                endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(drop)), Net::Delivery::Reliable);
                dropSent = now;
                nextDrop = now + std::chrono::milliseconds(700);
                break;
            }
        }
        if (joined && now >= nextInput)
        {
            Protocol::Input input;
            input.mSequence = ++sequence;
            if (turn != 0)
                yaw = std::remainder(yaw + turn * 0.033f, 6.2831853f);
            input.mYaw = yaw;
            // A reporting walker sends no movement input; only its reports move it
            input.mForward = (dropper || picker || observer || reportSpeed > 0.f) ? 0.f : 1.f;
            input.mFlags = sneaking ? Protocol::Input::sSneak : Protocol::Input::sRun;
            if (jumpEvery > 0 && now >= nextJump && !jumpStarted)
            {
                ++jumps;
                jumpStarted = now;
                jumpBaseZ = last.mPosition.mZ;
                jumpPeak = 0;
                nextJump = now + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(jumpEvery));
            }
            input.mJumps = jumps;
            input.mTeleports = last.mTeleports; // follows wherever the server moves the body
            if (clickEvery > 0 && nextStep >= steps.size() && (!nextClick || now >= *nextClick))
            {
                ++attacks;
                nextClick = now + std::chrono::milliseconds(clickEvery);
            }
            input.mAttacks = attacks;
            if (talker)
            {
                input.mForward = 0;
                for (const Protocol::ActorState& a : last.mActors)
                {
                    if (!talkTarget || actorKey(a.mRefNum) != actorKey(*talkTarget))
                        continue;
                    const float dx = a.mPosition.mX - last.mPosition.mX;
                    const float dy = a.mPosition.mY - last.mPosition.mY;
                    input.mYaw = std::atan2(dx, dy);
                    if (std::hypot(dx, dy) > 110.f)
                        input.mForward = 1;
                    else if (!talkSent)
                    {
                        endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(Protocol::Talk{ a.mRefNum })),
                            Net::Delivery::Reliable);
                        std::printf("%s: talks to speaker %u\n", name.c_str(), a.mRefNum.mIndex);
                        talkSent = true;
                    }
                }
            }
            if (fighter)
            {
                input.mForward = 0;
                input.mStance = castSpell.empty() ? 1 : 2; // weapon (or fists) out, or magic ready
                for (const Candidate& a : candidatesOf(last))
                {
                    if (!target || a.mKey != *target || a.mDead)
                        continue;
                    const float dx = a.mPosition.mX - last.mPosition.mX;
                    const float dy = a.mPosition.mY - last.mPosition.mY;
                    input.mYaw = std::atan2(dx, dy);
                    // Aim up or down at it; positive pitch looks down
                    input.mPitch = -std::atan2(a.mPosition.mZ - last.mPosition.mZ, std::hypot(dx, dy));
                    if (std::hypot(dx, dy) > fightRange)
                        input.mForward = 1;
                    else
                    {
                        // Hold the swing 0.7 s, release for 0.5 s. After 15 s stop and let the target hit back,
                        // since each hit staggers it out of its own swing.
                        if (!inReachSince)
                            inReachSince = now;
                        const auto phase = std::chrono::duration_cast<std::chrono::milliseconds>(now - start).count() % 1200;
                        const long long cycle = std::chrono::duration_cast<std::chrono::milliseconds>(now - start).count() / 1200;
                        if (tap)
                        {
                            if (cycle != lastTapCycle && now - *inReachSince < std::chrono::seconds(15))
                            {
                                lastTapCycle = cycle;
                                ++attacks; // a press no input shows as held
                            }
                        }
                        else if (phase < 700 && now - *inReachSince < std::chrono::seconds(15))
                            input.mFlags |= Protocol::Input::sAttack;
                    }
                }
            }
            if (holdWeapon)
                input.mStance = 1;
            if (holdMagic)
                input.mStance = 2;
            if (!fighter)
                input.mPitch = aimPitch;
            if (reportSpeed > 0.f)
            {
                // Walk on from where the last input left the player, at the server's last height
                if (reportTeleports != last.mTeleports)
                    reportFrom.reset(); // moved by the server: walk on from where it put the body
                reportTeleports = last.mTeleports;
                if (!reportFrom)
                    reportFrom = Protocol::Vec3{ last.mPosition.mX, last.mPosition.mY, last.mPosition.mZ };
                else
                {
                    reportFrom->mX += std::sin(input.mYaw) * reportSpeed * 0.033f;
                    reportFrom->mY += std::cos(input.mYaw) * reportSpeed * 0.033f;
                    reportFrom->mZ = reportClimb > 0.f ? reportFrom->mZ + reportClimb * 0.033f : last.mPosition.mZ;
                }
                input.mPosition = *reportFrom;
                input.mFlags |= Protocol::Input::sReported;
                reports[input.mSequence - 1] = *reportFrom;
            }
            endpoint->send(connection, Protocol::encode(Protocol::ClientMessage(input)), Net::Delivery::Unreliable);
            nextInput += std::chrono::milliseconds(33);
        }
        if (trace && joined && now >= nextTrace)
        {
            std::printf("%s: POS %u %.1f %.1f %.1f\n", name.c_str(), last.mTick, last.mPosition.mX, last.mPosition.mY,
                last.mPosition.mZ);
            nextTrace = now + std::chrono::milliseconds(250);
        }
        if (joined && now >= nextReport)
        {
            const float moved = std::hypot(last.mPosition.mX - welcome.mPosition.mX, last.mPosition.mY - welcome.mPosition.mY);
            std::printf("%s: tick %u at (%.0f, %.0f, %.0f), moved %.0f, %zu players and %zu actors in view, "
                        "%zu snapshots, ping %d ms\n",
                name.c_str(), last.mTick, last.mPosition.mX, last.mPosition.mY, last.mPosition.mZ, moved,
                last.mPlayers.size(), last.mActors.size(), snapshots, endpoint->ping(connection));
            if (fighter)
                std::printf("%s: health %.0f of %.0f%s; target health %d of 255\n", name.c_str(), last.mStats.mHealth,
                    last.mStats.mHealthBase, last.mDead ? " (dead)" : "", targetHealthLow);
            if (watchLast)
                std::printf("%s: WATCH actor %u at (%.0f, %.0f, %.0f)\n", name.c_str(), watchActor,
                    watchLast->mX, watchLast->mY, watchLast->mZ);
            nextReport += std::chrono::seconds(2);
        }
        std::fflush(stdout);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }

    reportLast();
    for (const auto& [key, spread] : spreads)
    {
        const float dx = spread.mMax[0] - spread.mMin[0];
        const float dy = spread.mMax[1] - spread.mMin[1];
        const float dz = spread.mMax[2] - spread.mMin[2];
        if (spread.mSamples > 30 && std::max(dx, dy) < 64.f)
        {
            std::string idles;
            for (int i = 2; i < 10; ++i)
                if (spread.mIdles[i] > 0)
                    idles += " idle" + std::to_string(i) + " x" + std::to_string(spread.mIdles[i]);
            std::printf("%s: DRIFT actor %u: spread x %.2f y %.2f z %.2f, %zu small moves in %zu snapshots;%s\n",
                name.c_str(), static_cast<std::uint32_t>(key & 0xffffffffu), dx, dy, dz, spread.mSmallMoves,
                spread.mSamples, idles.empty() ? " no idles" : idles.c_str());
        }
    }
    if (reportSpeed > 0.f)
        std::printf("%s: REPORT %zu snapshots answered reports, %zu within 16 units of them, at most %.0f off; "
                    "moved %.0f\n",
            name.c_str(), reportAnswers, reportClose, reportMaxGap,
            std::hypot(last.mPosition.mX - welcome.mPosition.mX, last.mPosition.mY - welcome.mPosition.mY));
    if (watchActor != 0 && !watchMade)
        std::printf("%s: WATCH actor %u was in %zu of %zu snapshots, last at (%.0f, %.0f)\n", name.c_str(), watchActor,
            watchSeen, snapshots, watchLast ? watchLast->mX : 0.f, watchLast ? watchLast->mY : 0.f);
    if (!questTopic.empty())
        std::printf("%s: QUEST %s\n", name.c_str(), questDone ? "done" : "not done");
    if (talker)
        std::printf("%s: TALK heard %zu responses in %d conversations, answered %d choices\n", name.c_str(),
            responsesHeard, conversations, answered);
    for (const Protocol::ActorState& a : last.mActors)
    {
        if (talker && talkTarget && actorKey(a.mRefNum) == actorKey(*talkTarget))
            std::printf("%s: SPEAKER finally at (%.0f, %.0f)\n", name.c_str(), a.mPosition.mX, a.mPosition.mY);
        if (a.mRefNum.mContentFile < 0)
            std::printf("%s: SPAWNED actor %u at (%.0f, %.0f, %.0f), health %u of 255%s\n", name.c_str(),
                a.mRefNum.mIndex, a.mPosition.mX, a.mPosition.mY, a.mPosition.mZ, a.mHealth,
                (a.mFlags & Protocol::ActorState::sDead) ? " (dead)" : "");
    }
    if (juggler)
        std::printf("%s: juggled %zu drops\n", name.c_str(), juggles);
    const float moved = std::hypot(last.mPosition.mX - welcome.mPosition.mX, last.mPosition.mY - welcome.mPosition.mY);
    const double rate = static_cast<double>(snapshots) / seconds;
    std::printf("%s: saw other players press attack %zu times; told what %zu NPCs wear\n", name.c_str(), othersPressesSeen, npcEquipment);
    std::printf("%s: SUMMARY joined %s, moved %.0f units, %zu snapshots (%.1f a second), %zu late acks, "
                "%zu of %u jumps lifted the body\n",
        name.c_str(), joined ? "yes" : "no", moved, snapshots, rate, staleAcks, jumpsSeen, static_cast<unsigned>(jumps));
    if (fighter)
    {
        std::printf("%s: target seen %zu times: weapon out %zu, running %zu, swinging %zu, recoiling %zu\n", name.c_str(), targetSeen, targetDrawn, targetRun, targetAttack, targetHit);
        std::printf("%s: heard %zu sounds, saw %zu effects; recoiled %zu times, knocked down %zu\n", name.c_str(), soundsHeard, effectsSeen, ownRecoils, ownKnockdowns);
        std::printf("%s: FIGHT target health %d -> %d%s, own health %.0f -> lowest %.0f, died %d, respawned %d\n",
            name.c_str(), targetHealthStart, targetHealthLow, targetDied ? " (killed)" : "", ownHealthStart, ownHealthLow,
            deaths, respawns);
        return joined && (targetHealthLow < targetHealthStart || ownHealthLow < ownHealthStart) ? 0 : 1;
    }
    return joined && (moved > 100 || dropper || picker) ? 0 : 1;
}
