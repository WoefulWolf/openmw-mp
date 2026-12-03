// Protocol round trips, malformed input and a loopback connection. Exits 0 if all pass.

#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <thread>

#include "auth/password.hpp"
#include "net/transport.hpp"
#include "protocol/codec.hpp"
#include "protocol/messages.hpp"

using namespace Multiplayer;

namespace
{
    int failures = 0;

    void check(bool condition, const char* what)
    {
        if (!condition)
        {
            std::printf("FAIL: %s\n", what);
            ++failures;
        }
    }

    void testPasswords()
    {
        const std::string stored = Multiplayer::Auth::hashPassword("correct horse");
        check(Multiplayer::Auth::verifyPassword("correct horse", stored), "password verifies");
        check(!Multiplayer::Auth::verifyPassword("wrong horse", stored), "wrong password fails");
        check(Multiplayer::Auth::hashPassword("correct horse") != stored, "salted hashes differ");
        check(!Multiplayer::Auth::verifyPassword("correct horse", "garbage"), "malformed hash fails");
    }

    void testRoundTrips()
    {
        Protocol::Hello hello;
        hello.mName = "Alice";
        hello.mContentFiles = { "morrowind.esm", "tribunal.esm" };
        const auto decodedHello = std::get<Protocol::Hello>(Protocol::decodeClient(Protocol::encode(hello)));
        check(decodedHello.mName == "Alice" && decodedHello.mContentFiles.size() == 2, "hello round trip");
        hello.mAccount = "alice-account";
        hello.mPassword = "correct horse";
        hello.mDeleteCharacter = "Alice";
        const auto decodedLogin = std::get<Protocol::Hello>(Protocol::decodeClient(Protocol::encode(hello)));
        check(decodedLogin.mAccount == "alice-account" && decodedLogin.mPassword == "correct horse"
                && decodedLogin.mDeleteCharacter == "Alice",
            "login round trip");

        Protocol::DialogueReply reply;
        reply.mActor = { 12, 0 };
        reply.mStatus = Protocol::DialogueReply::sStarted;
        reply.mResponses.push_back({ "", "Welcome, outlander." });
        reply.mTopics.push_back({ "latest rumors", 1 });
        reply.mChoices.emplace_back("Yes.", 1);
        const auto decodedReply = std::get<Protocol::DialogueReply>(
            Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(reply))));
        check(decodedReply.mActor.mIndex == 12 && decodedReply.mResponses.size() == 1
                && decodedReply.mResponses[0].mText == "Welcome, outlander." && decodedReply.mTopics.size() == 1
                && decodedReply.mTopics[0].mFlags == 1 && decodedReply.mChoices.size() == 1
                && decodedReply.mChoices[0].second == 1,
            "dialogue reply round trip");
        Protocol::DialogueAction action;
        action.mKind = Protocol::DialogueAction::sChoice;
        action.mChoice = 3;
        const auto decodedAction
            = std::get<Protocol::DialogueAction>(Protocol::decodeClient(Protocol::encode(Protocol::ClientMessage(action))));
        check(decodedAction.mKind == Protocol::DialogueAction::sChoice && decodedAction.mChoice == 3,
            "dialogue action round trip");

        Protocol::PhaseState phase;
        phase.mObjects.emplace_back(Protocol::RefNum{ 5, 1 }, std::uint8_t{ 0 });
        phase.mLocks.push_back(Protocol::PhaseState::Lock{ Protocol::RefNum{ 7, 0 }, -70, 0 });
        const auto decodedPhase
            = std::get<Protocol::PhaseState>(Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(phase))));
        check(decodedPhase.mObjects.size() == 1 && decodedPhase.mObjects[0].first.mIndex == 5
                && decodedPhase.mObjects[0].second == 0 && decodedPhase.mLocks.size() == 1
                && decodedPhase.mLocks[0].mRefNum.mIndex == 7 && decodedPhase.mLocks[0].mLevel == -70
                && decodedPhase.mLocks[0].mLocked == 0,
            "phase round trip");

        Protocol::LockStates locks;
        locks.mLocks.push_back(Protocol::PhaseState::Lock{ Protocol::RefNum{ 9, 1 }, -45, 0 });
        const auto decodedLocks
            = std::get<Protocol::LockStates>(Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(locks))));
        check(decodedLocks.mLocks.size() == 1 && decodedLocks.mLocks[0].mRefNum.mIndex == 9
                && decodedLocks.mLocks[0].mLevel == -45 && decodedLocks.mLocks[0].mLocked == 0,
            "lock states round trip");

        Protocol::JournalState journal;
        journal.mRecords = { std::byte{ 1 }, std::byte{ 2 }, std::byte{ 3 } };
        const auto decodedJournal
            = std::get<Protocol::JournalState>(Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(journal))));
        check(decodedJournal.mRecords.size() == 3 && decodedJournal.mRecords[2] == std::byte{ 3 }, "journal round trip");
        const auto decodedNotice = std::get<Protocol::Notice>(
            Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(Protocol::Notice{ "#{sJournalEntry}" }))));
        check(decodedNotice.mText == "#{sJournalEntry}", "notice round trip");
        const auto decodedChoice = std::get<Protocol::Choice>(Protocol::decodeServer(
            Protocol::encode(Protocol::ServerMessage(Protocol::Choice{ "Donate?", { "Yes", "No" } }))));
        check(decodedChoice.mText == "Donate?" && decodedChoice.mButtons.size() == 2 && decodedChoice.mButtons[1] == "No",
            "choice round trip");
        const auto decodedAnswer = std::get<Protocol::ChoiceAnswer>(
            Protocol::decodeClient(Protocol::encode(Protocol::ClientMessage(Protocol::ChoiceAnswer{ 6 }))));
        check(decodedAnswer.mButton == 6, "choice answer round trip");
        const auto decodedRaise = std::get<Protocol::SkillRaised>(
            Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(Protocol::SkillRaised{ "security", 6, 1 }))));
        check(decodedRaise.mSkill == "security" && decodedRaise.mLevel == 6 && decodedRaise.mLevelUp == 1,
            "skill raised round trip");
        Protocol::CastOutcome outcome;
        outcome.mAttach = 2;
        outcome.mPlayerId = 7;
        outcome.mSucceeded = 1;
        const auto decodedOutcome
            = std::get<Protocol::CastOutcome>(Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(outcome))));
        check(decodedOutcome.mAttach == 2 && decodedOutcome.mPlayerId == 7 && decodedOutcome.mSucceeded == 1,
            "cast outcome round trip");
        Protocol::InventoryState worn;
        worn.mItems.push_back({ "pick_master", 2, -1, 17, -1.f, "" });
        worn.mItems.push_back({ "misc_soulgem_common", 1, -1, -1, 12.5f, "mudcrab" });
        const auto decodedWorn
            = std::get<Protocol::InventoryState>(Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(worn))));
        check(decodedWorn.mItems.size() == 2 && decodedWorn.mItems[0].mCharge == 17
                && decodedWorn.mItems[1].mEnchantCharge == 12.5f && decodedWorn.mItems[1].mSoul == "mudcrab",
            "item condition round trip");
        Protocol::LockStates disarmed;
        disarmed.mLocks.push_back({ { 5, 1 }, 40, 1, 1 });
        const auto decodedDisarmed
            = std::get<Protocol::LockStates>(Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(disarmed))));
        check(decodedDisarmed.mLocks.size() == 1 && decodedDisarmed.mLocks[0].mDisarmed == 1, "disarmed trap round trip");

        Protocol::AccountInfo account;
        account.mCharacters = { "Alice", "Alys" };
        account.mNotice = "registered";
        const auto decodedAccount
            = std::get<Protocol::AccountInfo>(Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(account))));
        check(decodedAccount.mCharacters.size() == 2 && decodedAccount.mCharacters[1] == "Alys"
                && decodedAccount.mNotice == "registered",
            "account info round trip");

        Protocol::Input input;
        input.mSequence = 42;
        input.mYaw = 1.5f;
        input.mForward = 1;
        input.mFlags = Protocol::Input::sRun;
        input.mStance = 1;
        input.mAttacks = 7;
        input.mPosition = { -32400.5f, 31700.f, 1420.25f };
        const auto decodedInput = std::get<Protocol::Input>(Protocol::decodeClient(Protocol::encode(input)));
        check(decodedInput.mSequence == 42 && decodedInput.mYaw == 1.5f && decodedInput.mFlags == 1 && decodedInput.mStance == 1
                && decodedInput.mAttacks == 7 && decodedInput.mPosition.mX == -32400.5f
                && decodedInput.mPosition.mZ == 1420.25f,
            "input round trip");

        Protocol::Snapshot snapshot;
        snapshot.mTick = 7;
        snapshot.mAckedInput = 42;
        snapshot.mPosition = { 1, 2, 3 };
        snapshot.mPlayers.push_back({ 2, { 4, 5, 6 }, 0.5f, 1, 0, 1, 1, 128 });
        snapshot.mActors.push_back({ { 100, 0 }, { 7, 8, 9 }, 0.25f, 0, Protocol::ActorState::sDead, 1 });
        snapshot.mStats.mHealth = 33;
        snapshot.mDead = 1;
        snapshot.mReactions = Protocol::Input::sKnockdown;
        const auto decodedSnapshot
            = std::get<Protocol::Snapshot>(Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(snapshot))));
        check(decodedSnapshot.mTick == 7 && decodedSnapshot.mPlayers.size() == 1 && decodedSnapshot.mActors.size() == 1
                && decodedSnapshot.mActors[0].mRefNum.mIndex == 100 && decodedSnapshot.mPosition.mZ == 3
                && decodedSnapshot.mActors[0].mFlags == Protocol::ActorState::sDead && decodedSnapshot.mActors[0].mStance == 1
                && decodedSnapshot.mPlayers[0].mHealth == 128
                && decodedSnapshot.mStats.mHealth == 33 && decodedSnapshot.mDead == 1
                && decodedSnapshot.mReactions == Protocol::Input::sKnockdown,
            "snapshot round trip");
    }

    void testInventoryRoundTrip()
    {
        Protocol::InventoryState inventory;
        inventory.mItems.push_back({ "\"iron dagger\"", 1, 16 });
        inventory.mItems.push_back({ "\"gold_001\"", 125, -1 });
        const auto decoded
            = std::get<Protocol::InventoryState>(Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(inventory))));
        check(decoded.mItems.size() == 2 && decoded.mItems[0].mSlot == 16 && decoded.mItems[1].mCount == 125,
            "inventory round trip");

        Protocol::Drop drop;
        drop.mRecord = "\"iron dagger\"";
        drop.mCount = 2;
        drop.mLocalObject = { 7, -1 };
        const auto decodedDrop = std::get<Protocol::Drop>(Protocol::decodeClient(Protocol::encode(Protocol::ClientMessage(drop))));
        check(decodedDrop.mCount == 2 && decodedDrop.mLocalObject.mIndex == 7, "drop round trip");

        Protocol::ObjectPlaced placed;
        placed.mRefNum = { 99, -1 };
        placed.mRecord = "\"iron dagger\"";
        placed.mCount = 2;
        placed.mYours = 1;
        placed.mRotX = 0.25f;
        placed.mScale = 0.5f;
        const auto decodedPlaced
            = std::get<Protocol::ObjectPlaced>(Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(placed))));
        check(decodedPlaced.mRefNum.mIndex == 99 && decodedPlaced.mYours == 1 && decodedPlaced.mRotX == 0.25f
                && decodedPlaced.mScale == 0.5f,
            "placed round trip");

        Protocol::CharacterStats character;
        character.mLevel = 3;
        character.mClass = "warrior";
        character.mAttributes.push_back({ "strength", 50 });
        character.mSkills.push_back({ "longblade", 35 });
        character.mSpells.push_back("fireball");
        const auto decodedCharacter = std::get<Protocol::CharacterStats>(
            Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(character))));
        check(decodedCharacter.mLevel == 3 && decodedCharacter.mSkills.size() == 1
                && decodedCharacter.mSkills[0].mBase == 35 && decodedCharacter.mClass == "warrior"
                && decodedCharacter.mSpells.size() == 1,
            "character round trip");

        Protocol::WorldSound sound;
        sound.mAttach = 2;
        sound.mPlayerId = 3;
        sound.mSound = "health damage";
        const auto decodedSound
            = std::get<Protocol::WorldSound>(Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(sound))));
        check(decodedSound.mAttach == 2 && decodedSound.mPlayerId == 3 && decodedSound.mSound == "health damage",
            "sound round trip");

        Protocol::SelectMagic select;
        select.mSpell = "fireball";
        const auto decodedSelect
            = std::get<Protocol::SelectMagic>(Protocol::decodeClient(Protocol::encode(Protocol::ClientMessage(select))));
        check(decodedSelect.mSpell == "fireball" && decodedSelect.mItem.empty(), "select magic round trip");

        Protocol::ActorEffect actorEffect;
        actorEffect.mAttach = 2;
        actorEffect.mPlayerId = 4;
        actorEffect.mEffectId = "fireDamage";
        actorEffect.mLoop = 1;
        const auto decodedActorEffect = std::get<Protocol::ActorEffect>(
            Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(actorEffect))));
        check(decodedActorEffect.mPlayerId == 4 && decodedActorEffect.mEffectId == "fireDamage"
                && decodedActorEffect.mLoop == 1,
            "actor effect round trip");

        Protocol::PlayerActiveSpells active;
        active.mSpells.push_back({ "generated:0x1", "shield", "Shield", 1, { { "shield", "", 10, 30, 25, 0 } } });
        const auto decodedActive = std::get<Protocol::PlayerActiveSpells>(
            Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(active))));
        check(decodedActive.mSpells.size() == 1 && decodedActive.mSpells[0].mEffects.size() == 1
                && decodedActive.mSpells[0].mEffects[0].mTimeLeft == 25,
            "active spells round trip");

        Protocol::WorldEffect effect;
        effect.mModel = "meshes/e/blood.nif";
        effect.mPosition = { 1, 2, 3 };
        const auto decodedEffect
            = std::get<Protocol::WorldEffect>(Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(effect))));
        check(decodedEffect.mModel == "meshes/e/blood.nif" && decodedEffect.mPosition.mZ == 3, "effect round trip");

        Protocol::ActorEquipment actorEquipment;
        actorEquipment.mActor = { 77, 0 };
        actorEquipment.mItems.push_back({ "common_shirt_01", 1, 8 });
        const auto decodedActorEquipment = std::get<Protocol::ActorEquipment>(
            Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(actorEquipment))));
        check(decodedActorEquipment.mActor.mIndex == 77 && decodedActorEquipment.mItems.size() == 1
                && decodedActorEquipment.mItems[0].mSlot == 8,
            "actor equipment round trip");

        Protocol::PlayerEquipment equipment;
        equipment.mPlayerId = 2;
        equipment.mItems.push_back({ "iron saber", 1, 16 });
        const auto decodedEquipment = std::get<Protocol::PlayerEquipment>(
            Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(equipment))));
        check(decodedEquipment.mPlayerId == 2 && decodedEquipment.mItems.size() == 1
                && decodedEquipment.mItems[0].mSlot == 16,
            "equipment round trip");

        Protocol::ContainerContents contents;
        contents.mContainer = { 5, 0 };
        contents.mItems.push_back({ "\"ingred_bread_01\"", 3, -1 });
        const auto decodedContents = std::get<Protocol::ContainerContents>(
            Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(contents))));
        check(decodedContents.mItems.size() == 1 && decodedContents.mItems[0].mCount == 3, "container round trip");

        Protocol::ContainerMove move;
        move.mContainer = { 5, 0 };
        move.mRecord = "\"ingred_bread_01\"";
        move.mCount = 2;
        move.mTake = 0;
        const auto decodedMove
            = std::get<Protocol::ContainerMove>(Protocol::decodeClient(Protocol::encode(Protocol::ClientMessage(move))));
        check(decodedMove.mCount == 2 && decodedMove.mTake == 0, "container move round trip");

        Protocol::ObjectsRemoved removed;
        removed.mObjects.push_back({ 12, 1 });
        const auto decodedRemoved
            = std::get<Protocol::ObjectsRemoved>(Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(removed))));
        check(decodedRemoved.mObjects.size() == 1 && decodedRemoved.mObjects[0].mIndex == 12, "removed objects round trip");

        Protocol::ObjectsRestored restored;
        restored.mObjects.push_back({ 13, 2 });
        const auto decodedRestored = std::get<Protocol::ObjectsRestored>(
            Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(restored))));
        check(decodedRestored.mObjects.size() == 1 && decodedRestored.mObjects[0].mIndex == 13
                && decodedRestored.mObjects[0].mContentFile == 2,
            "restored objects round trip");

        Protocol::ResetTimes times;
        times.mCells.push_back({ "#-2 -9", 3600 });
        times.mCells.push_back({ "Seyda Neen, Arrille's Tradehouse", 0 });
        times.mObjects.push_back({ { 128964, 1 }, 900 });
        const auto decodedTimes
            = std::get<Protocol::ResetTimes>(Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(times))));
        check(decodedTimes.mCells.size() == 2 && decodedTimes.mCells[0].mSeconds == 3600
                && decodedTimes.mCells[1].mCell == "Seyda Neen, Arrille's Tradehouse" && decodedTimes.mObjects.size() == 1
                && decodedTimes.mObjects[0].mRefNum.mIndex == 128964 && decodedTimes.mObjects[0].mSeconds == 900,
            "reset times round trip");

        Protocol::MapPiece piece{ 10, 4, { std::byte{ 1 }, std::byte{ 2 }, std::byte{ 3 } } };
        const auto fromClient
            = std::get<Protocol::MapPiece>(Protocol::decodeClient(Protocol::encode(Protocol::ClientMessage(piece))));
        const auto fromServer
            = std::get<Protocol::MapPiece>(Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(piece))));
        check(fromClient.mTotal == 10 && fromClient.mOffset == 4 && fromClient.mData == piece.mData
                && fromServer.mData == piece.mData,
            "map piece round trip both ways");
        piece.mOffset = 8;
        bool rejected = false;
        try
        {
            Protocol::encode(Protocol::ClientMessage(piece));
        }
        catch (const std::length_error&)
        {
            rejected = true;
        }
        check(rejected, "a map piece past its total is refused");

        Protocol::JailSentence jail;
        jail.mDays = 3;
        jail.mSkills.push_back({ 18, 31, 1 });
        jail.mSkills.push_back({ 4, 44, -1 });
        const auto decodedJail
            = std::get<Protocol::JailSentence>(Protocol::decodeServer(Protocol::encode(Protocol::ServerMessage(jail))));
        check(decodedJail.mDays == 3 && decodedJail.mSkills.size() == 2 && decodedJail.mSkills[0].mSkill == 18
                && decodedJail.mSkills[1].mValue == 44 && decodedJail.mSkills[1].mChange == -1,
            "jail sentence round trip");
    }

    void testRejects()
    {
        auto bytes = Protocol::encode(Protocol::ClientMessage(Protocol::Input{}));
        bytes.pop_back();
        bool threw = false;
        try
        {
            Protocol::decodeClient(bytes);
        }
        catch (const Protocol::DecodeError&)
        {
            threw = true;
        }
        check(threw, "truncated input is rejected");

        bytes = Protocol::encode(Protocol::ClientMessage(Protocol::Input{}));
        bytes.push_back(std::byte{ 0 });
        threw = false;
        try
        {
            Protocol::decodeClient(bytes);
        }
        catch (const Protocol::DecodeError&)
        {
            threw = true;
        }
        check(threw, "trailing bytes are rejected");

        Protocol::Writer w;
        w.write(static_cast<std::uint8_t>(1)); // Hello
        w.write(Protocol::protocolVersion);
        w.writeString(std::string(Protocol::maxNameLength + 1, 'x'));
        w.write(static_cast<std::uint16_t>(0));
        threw = false;
        try
        {
            Protocol::decodeClient(w.bytes());
        }
        catch (const Protocol::DecodeError&)
        {
            threw = true;
        }
        check(threw, "overlong name is rejected");
    }

    void testLoopback()
    {
        std::string error;
        auto server = Net::Endpoint::listen(27666, error);
        check(server != nullptr, "server listens");
        if (!server)
        {
            std::printf("  %s\n", error.c_str());
            return;
        }
        auto client = Net::Endpoint::connect("127.0.0.1:27666", error);
        check(client != nullptr, "client connects");
        if (!client)
            return;

        Net::ConnectionId serverSide = 0;
        Net::ConnectionId clientSide = 0;
        bool serverGotHello = false;
        bool clientGotReply = false;
        std::vector<Net::Event> events;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline && !(serverGotHello && clientGotReply))
        {
            events.clear();
            client->poll(events);
            for (Net::Event& e : events)
            {
                if (e.mType == Net::Event::Type::Connected)
                {
                    clientSide = e.mConnection;
                    Protocol::Hello hello;
                    hello.mName = "Loopback";
                    client->send(clientSide, Protocol::encode(Protocol::ClientMessage(hello)), Net::Delivery::Reliable);
                }
                else if (e.mType == Net::Event::Type::Message)
                    clientGotReply = std::holds_alternative<Protocol::Welcome>(Protocol::decodeServer(e.mData));
            }
            events.clear();
            server->poll(events);
            for (Net::Event& e : events)
            {
                if (e.mType == Net::Event::Type::Connected)
                    serverSide = e.mConnection;
                else if (e.mType == Net::Event::Type::Message)
                {
                    const auto message = Protocol::decodeClient(e.mData);
                    serverGotHello = std::get<Protocol::Hello>(message).mName == "Loopback";
                    Protocol::Welcome welcome;
                    welcome.mPlayerId = 1;
                    server->send(e.mConnection, Protocol::encode(Protocol::ServerMessage(welcome)),
                        Net::Delivery::Reliable);
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        check(serverSide != 0 && clientSide != 0, "both sides see the connection");
        check(serverGotHello, "server receives hello");
        check(clientGotReply, "client receives welcome");
    }
}

int main()
{
    testPasswords();
    testRoundTrips();
    testInventoryRoundTrip();
    testRejects();
    testLoopback();
    std::printf(failures == 0 ? "multiplayer selftest: all checks passed\n" : "multiplayer selftest: %d failures\n",
        failures);
    return failures == 0 ? 0 : 1;
}
