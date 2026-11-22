#include "clienthook.hpp"

#include <chrono>
#include <cmath>
#include <stdexcept>
#include <thread>

#include <components/debug/debuglog.hpp>
#include <components/esm/util.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/esm3/loadcrea.hpp>
#include <components/multiplayer/protocol/codec.hpp>

#include "../openmw/mwbase/environment.hpp"
#include "../openmw/mwbase/luamanager.hpp"
#include "../openmw/mwbase/mechanicsmanager.hpp"
#include "../openmw/mwbase/statemanager.hpp"
#include "../openmw/mwbase/windowmanager.hpp"
#include "../openmw/mwbase/world.hpp"
#include "../openmw/mwmechanics/creaturestats.hpp"
#include "../openmw/mwmechanics/movement.hpp"
#include "../openmw/mwworld/cellstore.hpp"
#include "../openmw/mwworld/class.hpp"
#include "../openmw/mwworld/esmstore.hpp"
#include "../openmw/mwworld/manualref.hpp"
#include "../openmw/mwworld/scene.hpp"
#include "../openmw/mwworld/worldmodel.hpp"

namespace OMWMp
{
    namespace Net = Multiplayer::Net;
    namespace Protocol = Multiplayer::Protocol;

    namespace
    {
        constexpr auto joinTimeout = std::chrono::seconds(20);
        // Prediction error tolerated before snapping, in game units (a character is ~128 tall)
        constexpr float selfCorrectionThreshold = 96.f;
        constexpr float puppetCorrectionThreshold = 48.f;
        constexpr float actorCorrectionThreshold = 4.f;

        osg::Vec3f fromWire(const Protocol::Vec3& v)
        {
            return { v.mX, v.mY, v.mZ };
        }

        MWWorld::CellStore* activeExteriorCellAt(const osg::Vec3f& position)
        {
            const ESM::ExteriorCellLocation location
                = ESM::positionToExteriorCellLocation(position.x(), position.y(), ESM::Cell::sDefaultWorldspaceId);
            MWWorld::CellStore& cell = MWBase::Environment::get().getWorldModel()->getExterior(location);
            return MWBase::Environment::get().getWorldScene()->isCellActive(cell) ? &cell : nullptr;
        }

        void face(const MWWorld::Ptr& ptr, float yaw)
        {
            MWBase::Environment::get().getWorld()->rotateObject(
                ptr, osg::Vec3f(0.f, 0.f, yaw), MWBase::RotationFlag_none);
        }
    }

    ClientHook::ClientHook(std::string address, std::string name, std::vector<std::string> contentFiles)
        : mAddress(std::move(address))
        , mName(std::move(name))
        , mContentFiles(std::move(contentFiles))
    {
    }

    ClientHook::~ClientHook() = default;

    bool ClientHook::startGame()
    {
        std::string error;
        mEndpoint = Net::Endpoint::connect(mAddress, error);
        if (!mEndpoint)
            throw std::runtime_error("Could not connect to " + mAddress + ": " + error);
        Log(Debug::Info) << "Multiplayer: connecting to " << mAddress << " as " << mName;

        const auto deadline = std::chrono::steady_clock::now() + joinTimeout;
        while (!mWelcomed)
        {
            if (std::chrono::steady_clock::now() > deadline)
                throw std::runtime_error("The server at " + mAddress + " did not answer");
            poll();
            if (mDisconnected)
                throw std::runtime_error("Disconnected from " + mAddress + " while joining");
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        // The server decides where the character starts
        MWBase::Environment::get().getStateManager()->newGame(true);
        ESM::Position position;
        position.pos[0] = mWelcome.mPosition.mX;
        position.pos[1] = mWelcome.mPosition.mY;
        position.pos[2] = mWelcome.mPosition.mZ;
        position.rot[0] = 0;
        position.rot[1] = 0;
        position.rot[2] = mWelcome.mYaw;
        const ESM::ExteriorCellLocation location = ESM::positionToExteriorCellLocation(
            position.pos[0], position.pos[1], ESM::Cell::sDefaultWorldspaceId);
        MWBase::Environment::get().getWorld()->changeToCell(
            ESM::RefId::esm3ExteriorCell(location.mX, location.mY), position, true, false);

        // The server runs the AI; actors follow its snapshots
        MWBase::MechanicsManager& mechanics = *MWBase::Environment::get().getMechanicsManager();
        if (mechanics.isAIActive())
            mechanics.toggleAI();

        for (Protocol::ServerMessage& message : mEarlyMessages)
            handle(std::move(message));
        mEarlyMessages.clear();
        Log(Debug::Info) << "Multiplayer: joined as player " << mWelcome.mPlayerId;
        return true;
    }

    void ClientHook::poll()
    {
        mEvents.clear();
        mEndpoint->poll(mEvents);
        for (Net::Event& event : mEvents)
        {
            switch (event.mType)
            {
                case Net::Event::Type::Connected:
                {
                    mConnection = event.mConnection;
                    Protocol::Hello hello;
                    hello.mName = mName;
                    hello.mContentFiles = mContentFiles;
                    mEndpoint->send(
                        mConnection, Protocol::encode(Protocol::ClientMessage(hello)), Net::Delivery::Reliable);
                    break;
                }
                case Net::Event::Type::Disconnected:
                    mDisconnected = true;
                    Log(Debug::Error) << "Multiplayer: disconnected: " << event.mReason;
                    if (mWelcomed)
                        MWBase::Environment::get().getWindowManager()->messageBox(
                            "Disconnected from the server: " + event.mReason);
                    break;
                case Net::Event::Type::Message:
                {
                    Protocol::ServerMessage message;
                    try
                    {
                        message = Protocol::decodeServer(event.mData);
                    }
                    catch (const Protocol::DecodeError& e)
                    {
                        Log(Debug::Error) << "Multiplayer: bad message from the server: " << e.what();
                        break;
                    }
                    if (const auto* reject = std::get_if<Protocol::Reject>(&message))
                        throw std::runtime_error("The server refused to let you join: " + reject->mReason);
                    if (const auto* welcome = std::get_if<Protocol::Welcome>(&message))
                    {
                        mWelcome = *welcome;
                        mWelcomed = true;
                    }
                    else if (MWBase::Environment::get().getStateManager()->getState()
                        != MWBase::StateManager::State_Running)
                        mEarlyMessages.push_back(std::move(message));
                    else
                        handle(std::move(message));
                    break;
                }
            }
        }
    }

    void ClientHook::handle(Protocol::ServerMessage&& message)
    {
        if (auto* snapshot = std::get_if<Protocol::Snapshot>(&message))
        {
            if (!mLatestSnapshot || snapshot->mTick > mLatestSnapshot->mTick)
                mLatestSnapshot = std::move(*snapshot);
        }
        else if (const auto* joined = std::get_if<Protocol::PlayerJoined>(&message))
        {
            mPuppets[joined->mPlayerId].mName = joined->mName;
            MWBase::Environment::get().getWindowManager()->messageBox(joined->mName + " joined");
        }
        else if (const auto* left = std::get_if<Protocol::PlayerLeft>(&message))
        {
            const auto found = mPuppets.find(left->mPlayerId);
            if (found != mPuppets.end())
                MWBase::Environment::get().getWindowManager()->messageBox(found->second.mName + " left");
            removePuppet(left->mPlayerId);
        }
    }

    void ClientHook::beforeSimulation(float /*dt*/)
    {
        if (!mWelcomed || mDisconnected)
            return;
        // Kept to compare with the server's answer to this input
        const MWWorld::Ptr player = MWBase::Environment::get().getWorld()->getPlayerPtr();
        if (mSequence > 0)
            mPredicted[mSequence] = player.getRefData().getPosition().asVec3();

        poll();
        if (mLatestSnapshot && mLatestSnapshot->mTick > mAppliedTick)
        {
            mAppliedTick = mLatestSnapshot->mTick;
            applySnapshot(*mLatestSnapshot);
        }
    }

    void ClientHook::applySnapshot(const Protocol::Snapshot& snapshot)
    {
        correctSelf(snapshot);
        for (const Protocol::PlayerState& state : snapshot.mPlayers)
            updatePuppet(state);
        updateActors(snapshot);
    }

    void ClientHook::correctSelf(const Protocol::Snapshot& snapshot)
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        const MWWorld::Ptr player = world.getPlayerPtr();
        const osg::Vec3f server = fromWire(snapshot.mPosition);
        const osg::Vec3f current = player.getRefData().getPosition().asVec3();

        osg::Vec3f error;
        const auto predicted = mPredicted.find(snapshot.mAckedInput);
        if (predicted != mPredicted.end())
            error = server - predicted->second;
        else if ((server - current).length() > selfCorrectionThreshold * 4)
            error = server - current; // no matching prediction (just joined, or a long stall)
        mPredicted.erase(mPredicted.begin(), mPredicted.upper_bound(snapshot.mAckedInput));

        if (error.length() <= selfCorrectionThreshold)
            return;
        world.moveObjectBy(player, error, false);
        for (auto& [sequence, position] : mPredicted)
            position += error;
        Log(Debug::Verbose) << "Multiplayer: corrected the player by " << error.length() << " units";
    }

    void ClientHook::updatePuppet(const Protocol::PlayerState& state)
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        Puppet& puppet = mPuppets[state.mPlayerId];
        const osg::Vec3f target = fromWire(state.mPosition);

        MWWorld::Ptr body;
        if (puppet.mRefNum)
            body = MWBase::Environment::get().getWorldModel()->getPtr(*puppet.mRefNum);
        if (body.isEmpty() || !body.isInCell())
        {
            MWWorld::CellStore* cell = activeExteriorCellAt(target);
            if (cell == nullptr)
                return;
            MWWorld::ESMStore& store = world.getStore();
            ESM::NPC record = *store.get<ESM::NPC>().find(ESM::RefId::stringRefId("player"));
            record.mName = puppet.mName.empty() ? "Player" : puppet.mName;
            const ESM::NPC* created = store.insert(record);
            MWWorld::ManualRef ref(store, created->mId);
            ESM::Position position;
            position.pos[0] = target.x();
            position.pos[1] = target.y();
            position.pos[2] = target.z();
            position.rot[0] = 0;
            position.rot[1] = 0;
            position.rot[2] = state.mYaw;
            body = world.placeObject(ref.getPtr(), cell, position);
            puppet.mRefNum = body.getCellRef().getRefNum();
        }

        // Drive the body like its player does so it animates
        face(body, state.mYaw);
        MWMechanics::Movement& movement = body.getClass().getMovementSettings(body);
        movement.mPosition[0] = state.mRight;
        movement.mPosition[1] = state.mForward;
        movement.mPosition[2] = (state.mFlags & Protocol::Input::sJump) ? 1.f : 0.f;
        MWMechanics::CreatureStats& stats = body.getClass().getCreatureStats(body);
        stats.setMovementFlag(MWMechanics::CreatureStats::Flag_Run, (state.mFlags & Protocol::Input::sRun) != 0);
        stats.setMovementFlag(MWMechanics::CreatureStats::Flag_Sneak, (state.mFlags & Protocol::Input::sSneak) != 0);

        const osg::Vec3f drift = target - body.getRefData().getPosition().asVec3();
        if (drift.length() > puppetCorrectionThreshold)
            world.moveObjectBy(body, drift, false);
    }

    void ClientHook::removePuppet(std::uint32_t playerId)
    {
        const auto found = mPuppets.find(playerId);
        if (found == mPuppets.end())
            return;
        if (found->second.mRefNum)
        {
            const MWWorld::Ptr body = MWBase::Environment::get().getWorldModel()->getPtr(*found->second.mRefNum);
            if (!body.isEmpty())
                MWBase::Environment::get().getWorld()->deleteObject(body);
        }
        mPuppets.erase(found);
    }

    void ClientHook::updateActors(const Protocol::Snapshot& snapshot)
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        MWWorld::Scene& scene = *MWBase::Environment::get().getWorldScene();
        for (const Protocol::ActorState& state : snapshot.mActors)
        {
            const MWWorld::Ptr actor = worldModel.getPtr(ESM::RefNum{ state.mRefNum.mIndex, state.mRefNum.mContentFile });
            if (actor.isEmpty() || !actor.isInCell() || !scene.isCellActive(*actor.getCell()))
                continue;
            const osg::Vec3f offset = fromWire(state.mPosition) - actor.getRefData().getPosition().asVec3();
            if (offset.length() > actorCorrectionThreshold)
                world.moveObjectBy(actor, offset, false);
            if (std::abs(actor.getRefData().getPosition().rot[2] - state.mYaw) > 0.01f)
                face(actor, state.mYaw);
        }
    }

    void ClientHook::afterMechanics(float /*dt*/)
    {
        if (!mWelcomed || mDisconnected)
            return;
        const MWWorld::Ptr player = MWBase::Environment::get().getWorld()->getPlayerPtr();
        const ESM::Position& position = player.getRefData().getPosition();

        Protocol::Input input;
        input.mSequence = ++mSequence;
        input.mYaw = position.rot[2];
        input.mPitch = position.rot[0];
        if (const auto* controls = MWBase::Environment::get().getLuaManager()->getActorControls(player))
        {
            input.mForward = controls->mMovement;
            input.mRight = controls->mSideMovement;
            if (controls->mRun)
                input.mFlags |= Protocol::Input::sRun;
            if (controls->mJump)
                input.mFlags |= Protocol::Input::sJump;
            if (controls->mSneak)
                input.mFlags |= Protocol::Input::sSneak;
        }
        mEndpoint->send(mConnection, Protocol::encode(Protocol::ClientMessage(input)), Net::Delivery::Unreliable);
    }
}
