#ifndef OPENMW_MP_CLIENTHOOK_H
#define OPENMW_MP_CLIENTHOOK_H

#include <array>
#include <deque>
#include <filesystem>
#include <cstdint>
#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <osg/Vec3f>

#include <components/esm3/cellref.hpp>
#include <components/multiplayer/net/transport.hpp>
#include <components/multiplayer/protocol/messages.hpp>

#include "../openmw/engine.hpp"
#include "../openmw/mwworld/ptr.hpp"

#include "interpolation.hpp"

namespace MWWorld
{
    class InventoryStore;
}

namespace OMWMp
{
    class JoinWindow;
    class RemoteDialogueManager;

    /// Runs the engine as a client. Own movement is predicted with engine physics and
    /// corrected by the server; everything else follows snapshots, with local AI off.
    class ClientHook final : public OMW::FrameHook
    {
    public:
        struct Login
        {
            std::string mAccount;
            std::string mPassword;
            std::string mCharacter; // empty lists the account's characters
            std::string mDeleteCharacter; // must repeat mCharacter
        };

        /// Without an address the main menu's Multiplayer button joins; userConfig keeps the last server
        ClientHook(std::string address, Login login, std::vector<std::string> contentFiles,
            std::filesystem::path userConfig);
        ~ClientHook() override;

        bool startGame() override;
        void beforeSimulation(float dt) override;
        void afterMechanics(float dt) override;

    private:
        struct Puppet
        {
            std::string mName;
            std::optional<ESM::RefNum> mRefNum;
            Track mTrack;
            Multiplayer::Protocol::PlayerState mLastState; // drives the animation
            bool mInView = false; // in the latest snapshot
            std::vector<Multiplayer::Protocol::InventoryItem> mEquipment;
            bool mEquipmentChanged = false; // not yet put on the body
            std::uint8_t mAppliedFlags = 0; // as last applied, to start a hit or knockdown once
            std::optional<std::uint8_t> mAppliedAttacks; // attack press count, as last applied
            Multiplayer::Protocol::PlayerAppearance mLooks;
            std::optional<osg::Vec3f> mPlacedAt; // where it was put last frame
        };

        void poll();
        void enterGame(); // once welcomed
        void openJoinWindow();
        void beginJoin(); // connects with mAddress and mLogin
        void updateJoin(); // the join window's connection, each frame
        void endJoin(); // drops its connection
        void rememberLogin() const;
        void handle(Multiplayer::Protocol::ServerMessage&& message);
        void ingestSnapshot(const Multiplayer::Protocol::Snapshot& snapshot);
        void correctSelf(const Multiplayer::Protocol::Snapshot& snapshot);
        bool followTeleport(const Multiplayer::Protocol::Snapshot& snapshot);
        void goTo(const Multiplayer::Protocol::Snapshot& snapshot);
        void applyDoors(const Multiplayer::Protocol::Snapshot& snapshot);
        void applyInventory(const Multiplayer::Protocol::InventoryState& inventory);
        // Sets wear in place if that's all that differs; false otherwise
        bool updateWear(MWWorld::InventoryStore& store, const Multiplayer::Protocol::InventoryState& inventory);
        void applyRemovals();
        void applyObjectMoves();
        void reportToolTarget(const MWWorld::Ptr& player);
        // Script moves on the server, by its RefNum: when told and the move
        std::map<std::uint64_t, std::pair<double, Multiplayer::Protocol::ObjectMove>> mObjectMoves;
        double mObjectMovesApplied = 0;
        void updateFades();
        /// Respawn line for a door or friendly body tooltip
        std::string respawnLine(const MWWorld::ConstPtr& object) const;
        void applyPhase();
        std::map<std::uint64_t, bool> mPhase; // enabled or not for this character, by RefNum
        struct LockState
        {
            int mLevel = 0;
            bool mLocked = false;
            bool mDisarmed = false; // the content's trap is gone
        };
        std::map<std::uint64_t, LockState> mLocks; // set by this character's story
        std::map<std::uint64_t, ESM::RefId> mDisarmedTraps; // removed here, restored if re-armed
        int mFarSnapshots = 0; // in a row with the player somewhere else entirely
        // Hard corrections, for the log
        int mSnaps = 0;
        int mBlends = 0;
        float mLargestSnap = 0.f;
        double mSnapsSince = 0.0;
        double mSlowFrameLogged = 0.0;
        // Scene changes per second, logged in osg::Timer time to match against stutters
        struct SceneEvents
        {
            std::array<int, 32> mMessages{};
            int mPlaced = 0, mEnabled = 0, mDisabled = 0, mDeleted = 0, mDoorTurns = 0, mActorsBack = 0,
                mPuppetsMade = 0, mPuppetsMoved = 0, mEquipment = 0;
        };
        SceneEvents mSceneEvents;
        double mSceneEventsSince = 0.0;
        // How far something else moved remote players between frames; the server's track alone should
        struct Drift
        {
            int mFrames = 0;
            float mSum = 0, mVertical = 0, mMax = 0;
        };
        Drift mDrift;
        void noteDrift(const osg::Vec3f& moved);
        // Drawn from the server's track this frame: local physics must not move them on
        std::vector<ESM::RefNum> mFollowing;
        void logSceneEvents();
        std::optional<double> mDisagreeingSince; // prediction off by more than the dead zone since
        void noteCorrection(bool snap, float size, const osg::Vec3f& server);
        int mFramesSincePhase = 0;
        void applyPlaced(const Multiplayer::Protocol::ObjectPlaced& placed);
        void reportUnequips();
        void sendDrop(const MWWorld::Ptr& dropped);
        void applyContainer(const Multiplayer::Protocol::ContainerContents& contents);
        void applyCastOutcome(const Multiplayer::Protocol::CastOutcome& outcome);
        void resolveBolts(); // match local bolts with the server's cast outcomes
        void applyOwnStats(const Multiplayer::Protocol::Snapshot& snapshot);
        void applyCharacter(const Multiplayer::Protocol::CharacterStats& character);
        void playSound(const Multiplayer::Protocol::WorldSound& sound);
        void playLoop(const Multiplayer::Protocol::WorldSound& sound);
        static Multiplayer::Protocol::InventoryItem wireItem(const MWWorld::Ptr& item, int count);
        Multiplayer::Protocol::RefNum serverRef(const MWWorld::Ptr& object) const;
        void openService(const Multiplayer::Protocol::ServiceOpen& service);
        void applyPickpocket(const Multiplayer::Protocol::PickpocketState& state);
        void applyClock(const Multiplayer::Protocol::WorldClock& clock, bool joining);
        void applyAppearance(const Multiplayer::Protocol::PlayerAppearance& looks);
        void applyControls(const Multiplayer::Protocol::ControlState& state);
        void openChargenMenu(std::uint8_t mode);
        static MWWorld::Ptr ownTool(const Multiplayer::Protocol::InventoryItem& wanted);
        void serviceDone(const Multiplayer::Protocol::ServiceDone& done);
        /// Loops the server keeps play whenever their object is in the scene
        void updateLoops();
        void applyActorEffect(const Multiplayer::Protocol::ActorEffect& effect);
        void reportSelectedMagic();
        void applyJournal(const Multiplayer::Protocol::JournalState& state);
        void updateMap(); // saves the explored map on the server now and then
        void sendMap(); // queues the map if it changed
        void queueMap();
        void pumpMap(); // sends queued pieces as the link drains
        void applyMap();
        void applyActiveSpells(const Multiplayer::Protocol::PlayerActiveSpells& active);
        void applyActorEquipment(const Multiplayer::Protocol::ActorEquipment& equipment);
        void reportContainerMoves();
        void applyDeferredItems(); // updates held while an item was on the cursor
        MWWorld::Ptr localObject(const Multiplayer::Protocol::RefNum& server) const;
        bool interceptActivation(const MWWorld::Ptr& object);
        std::optional<Multiplayer::Protocol::RefNum> serverRefOf(const MWWorld::Ptr& object) const;
        void openBook(const MWWorld::Ptr& book);
        void drawPuppet(Puppet& puppet, double renderTime);
        void drawActors(double renderTime);
        struct ActorStatus;
        void animateActor(const MWWorld::Ptr& actor, const Track& track, double renderTime, ActorStatus& status);
        void removePuppet(std::uint32_t playerId);
        double now() const;

        std::string mAddress;
        const bool mFromMenu; // joins from the main menu, not --connect
        std::filesystem::path mUserConfig;
        std::unique_ptr<JoinWindow> mJoinWindow;
        bool mJoining = false; // the join window's connection is open
        std::chrono::steady_clock::time_point mJoinDeadline;
        std::size_t mJoinMapSeen = 0;
        std::optional<std::string> mRejected; // the server's reason
        std::optional<Multiplayer::Protocol::AccountInfo> mAccountInfo;
        std::string mDisconnectReason;
        std::vector<std::string> mListed; // the account's characters, as last listed
        std::string mName;
        Login mLogin;
        std::unique_ptr<RemoteDialogueManager> mDialogue;
        std::vector<std::string> mContentFiles;
        std::unique_ptr<Multiplayer::Net::Endpoint> mEndpoint;
        Multiplayer::Net::ConnectionId mConnection = 0;
        bool mWelcomed = false;
        bool mChoiceOpen = false; // a script choice from the server is showing
        bool mDisconnected = false;
        Multiplayer::Protocol::Welcome mWelcome;
        std::vector<Multiplayer::Protocol::ServerMessage> mEarlyMessages; // arrived before the game started
        std::vector<std::byte> mMapIn; // the stored map, applied once the game starts
        std::size_t mSentMap = 0; // hash of the map last sent
        std::string mMapOut; // being sent
        std::size_t mMapOutSent = 0;
        double mMapDue = 0; // next save
        std::optional<double> mMapPrepared; // since the global map started writing on a worker
        const MWWorld::CellStore* mMapCell = nullptr; // a change through a loading screen saves soon
        std::uint32_t mLatestTick = 0;
        std::optional<std::uint8_t> mTeleports; // server's teleport count
        std::uint32_t mFirstSequenceAfterTeleport = 0; // earlier inputs predate the last teleport
        std::optional<double> mClockOffset; // server time minus local time, smoothed
        std::map<std::uint64_t, Track> mActorTracks; // content actors, by RefNum
        struct ActorStatus
        {
            std::uint8_t mHealth = 255;
            std::uint8_t mFlags = 0; // Protocol::ActorState flags from the latest snapshot
            std::uint8_t mStance = 0;
            float mPitch = 0;
            std::string mSpell;
            std::uint8_t mAppliedFlags = 0; // as last applied, to start a hit or knockdown once
            std::uint8_t mIdle = 0; // what the server's actor plays
            std::uint8_t mAppliedIdle = 0; // last started here
            bool mAnimated = false; // animated since it came into view
            bool mCastPending = false; // started on the server, not here yet
        };
        std::map<std::uint64_t, ActorStatus> mActorStatus;
        // For actors in cells not loaded yet, by server RefNum
        std::map<std::uint64_t, Multiplayer::Protocol::ActorEquipment> mPendingEquipment;
        void applyPendingEquipment();
        std::set<std::uint64_t> mRemoved; // gone on the server, by local RefNum
        std::map<std::uint64_t, double> mFading; // respawned objects fading in, since when
        std::optional<std::pair<double, std::string>> mJailMessage; // shown as the screen fades back in
        // Cell -> when its respawns are due, or 0 while it waits for the cell to empty
        std::map<std::string, double> mResetTimes;
        std::map<std::uint64_t, double> mObjectTimes; // dead friendly actors, containers outside: time, or 0
        // Server-placed objects (drops) are local copies with their own RefNums
        std::map<std::uint64_t, std::uint64_t> mServerToLocal;
        std::map<std::uint64_t, std::uint64_t> mLocalToServer;
        // Open container: its server ref and contents at last agreement, by record
        struct OpenContainer
        {
            Multiplayer::Protocol::RefNum mServer;
            std::map<std::string, int> mBaseline;
        };
        std::optional<OpenContainer> mOpenContainer;
        // Bolts held until the server says whether the cast worked, by caster
        struct PendingBolt
        {
            struct Release
            {
                ESM::RefId mSource;
                ESM::RefNum mItem;
                double mAt = 0;
            };
            struct Outcome
            {
                bool mSucceeded = false;
                double mAt = 0;
            };
            MWWorld::Ptr mCaster;
            std::deque<Release> mReleases;
            std::deque<Outcome> mOutcomes;
        };
        std::map<const void*, PendingBolt> mBolts;
        std::optional<Multiplayer::Protocol::InventoryState> mDeferredInventory;
        std::vector<Multiplayer::Protocol::ContainerContents> mDeferredContainers;
        std::optional<std::uint64_t> mRequestedContainer; // activated, waiting for its contents
        std::array<std::string, 32> mServerEquipment; // record per slot, as the server last sent it
        Multiplayer::Protocol::SelectMagic mSentMagic; // the spell or item last reported as ready
        std::map<std::string, ESM::RefId> mMirroredSpells; // server active spell id -> local record
        unsigned mFramesSinceEquipmentCheck = 0;
        unsigned mFramesSinceRemovals = 0;
        std::uint32_t mSequence = 0;
        std::uint8_t mJumps = 0;
        bool mJumpHeld = false;
        std::uint8_t mAttacks = 0; // press count
        std::uint8_t mAppliedReactions = 0; // own recoil and knockdown, as last applied
        bool mAttackHeld = false;
        osg::Vec3f mPendingCorrection; // server error left to blend in
        std::map<std::uint32_t, osg::Vec3f> mPredicted; // input sequence -> predicted position
        std::map<std::uint32_t, Puppet> mPuppets; // other players
        std::map<std::pair<std::uint64_t, std::string>, Multiplayer::Protocol::WorldSound> mLoops;
        std::chrono::steady_clock::time_point mNextLoopCheck;
        std::optional<std::chrono::steady_clock::time_point> mLevelUpAt; // after a rest's dark screen
        std::optional<Multiplayer::Protocol::RefNum> mReopenRepair; // once the repaired item's state arrives
        std::optional<Multiplayer::Protocol::InventoryItem> mReopenTool; // the repair tool or soul gem in use
        std::optional<Multiplayer::Protocol::RefNum> mPickpocketVictim; // whose pockets the open window shows
        std::optional<Multiplayer::Protocol::WorldClock> mJoinClock; // sent before Welcome, set as the game starts
        bool mInChargen = false; // character creation, until Sellus Gravius gives the duty
        bool mChargenMenuOpen = false; // a menu the server opened; told when they are all closed
        std::vector<Multiplayer::Net::Event> mEvents;
    };
}

#endif
