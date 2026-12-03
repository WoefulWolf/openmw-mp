#ifndef OPENMW_SERVER_NETSERVER_H
#define OPENMW_SERVER_NETSERVER_H

#include <cstdint>
#include <chrono>
#include <atomic>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include <components/esm3/cellref.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/esm3/npcstate.hpp>
#include <components/multiplayer/net/transport.hpp>
#include <components/multiplayer/protocol/messages.hpp>

#include <osg/Vec3f>

#include "accounts.hpp"
#include "headless/nullwindowmanager.hpp"
#include "characterstore.hpp"
#include "createdrecords.hpp"
#include "lootrules.hpp"
#include "presentation.hpp"
#include "remoteplayers.hpp"
#include "respawn.hpp"
#include "storage.hpp"
#include "story.hpp"
#include "towns.hpp"

namespace OMWServer
{
    /// Network players: clients send input, the server moves their bodies and sends snapshots
    class NetServer
    {
    public:
        struct Settings
        {
            std::uint16_t mPort = Multiplayer::Net::defaultPort;
            std::string mSpawnLocation = "Seyda Neen";
            std::vector<std::string> mSpawnTowns; // new characters start in each in turn
            std::vector<std::string> mStartItems; // record ids
            float mLingerSeconds = 10; // how long a disconnected player's body stays
            bool mCharacterCreation = true; // new characters start on the prison ship (not with --start-class)
            float mCheckpointSeconds = 5; // how often characters are saved
            // Character name and a console line it runs on first join; its story is logged on every join
            std::vector<std::pair<std::string, std::string>> mStoryTest;
            bool mTestConsole = false; // lets test clients run console lines
            // Actors giving up a chase heal and can't be hurt until home; fleeing ones aren't limited
            bool mChaseEvade = true;
            double mRespawnMinuteSeconds = 60; // real seconds per respawn timer minute
            std::vector<std::string> mContentFiles; // load order
            float mTickRate = 30;
        };

        struct StoryServices
        {
            MWBase::Environment& mEnvironment;
            const Compiler::Extensions& mExtensions;
            Translation::Storage& mTranslations;
        };

        NetServer(Settings settings, RemotePlayers& players, Storage& storage, StoryServices stories);
        ~NetServer();

        /// False if the port is unavailable (logged)
        bool start();

        /// Call at the start of a tick, before simulation
        void receive();

        /// Call after RemotePlayers::update
        void welcomeArrivals();

        /// Bodies moved by doors, scripts or spells. Call after the Lua sync, before applyInputs
        void noticeTeleports();

        /// Items players took; the take itself runs in the Lua sync
        void noticeRemovals();

        /// Schedules respawns for what changed in the loaded cells; checks every 2 s
        void noticeRespawns();

        /// Call at the end of a tick
        void syncInventories();
        /// The date, time and regions' weather to each client: every few seconds, and when weather changes
        void syncClock();

        /// Call before mechanics
        void applyInputs();

        /// Accepts client-reported positions that pass speed, collision and jump checks, else corrects
        /// the client. Call after physics, before the world update.
        void settleReportedMoves();

        /// Dead players come back at the nearest temple or Imperial Cult shrine with their items
        void respawnDead();
        /// Sneaking unnoticed by someone who could see raises Sneak, as Actors::updateSneaking does for the player
        void updateSneaking(float dt);

        /// Actors chasing farther than chaseLimit from home give up and walk back (AiInternalTravel),
        /// ignoring everyone until home.
        void limitChases();

        /// Global scripts, once per character. Call where the engine runs them
        void runStories();

        /// Swap in the activating player's lock around the engine's queued actions
        void beginActivationLocks();
        void endActivationLocks();

        /// Swap in the activating player's activation state around the Lua update
        void beginActivationStates();
        void endActivationStates();

        /// Runs each local script once per character in view, with that character's locals, all of a character's
        /// runs in one story scope; characters who activated something go first. Replaces the engine's local
        /// script run. A script that runs the same for
        /// every character runs once, on the world's locals, for those whose story never changed them.
        void runLocalScripts();
        bool runsOnceForAll(const ESM::RefId& script);

        /// Lingering bodies leave once their time is up; the character is kept
        void expireLingering();

        /// Call at the end of a tick
        void sendSnapshots(std::uint32_t tick);

        /// Saves characters, then sends messages whose saves are on disk. Call last in a tick
        void endTick();

        /// Includes lingering characters; waits for the disk. Call when stopping
        void saveAll();

        void reportStorage();

        std::size_t playerCount() const { return mPlayers.size(); }

    private:
        struct Outgoing
        {
            std::vector<std::byte> mData;
            Multiplayer::Net::Delivery mDelivery;
        };
        // Sent once mCommit is on disk
        struct HeldMessages
        {
            std::uint64_t mCommit = 0;
            std::vector<Outgoing> mMessages;
        };

        // Runs on its own thread; hashing takes tens of milliseconds
        struct PasswordCheck
        {
            std::atomic<bool> mDone{ false };
            bool mOk = false;
            std::string mNewHash; // when registering
        };
        // Reads the account and the character's owner, then checks the password
        struct Login
        {
            std::string mAccountName;
            std::string mPassword;
            std::string mDelete; // character name retyped to confirm deletion
            bool mWantsOwner = false;
            bool mAccountLoaded = false;
            bool mOwnerLoaded = false;
            std::optional<Account> mAccount; // empty: not registered
            std::optional<std::string> mOwner; // the character's account
            std::shared_ptr<PasswordCheck> mCheck;
        };

        /// A name chosen in character creation's review, until the storage says nobody has it
        struct Rename
        {
            std::string mName;
            bool mAccountLoaded = false;
            bool mOwnerLoaded = false;
            std::optional<Account> mAccount;
            bool mOwned = false;
        };

        struct Player
        {
            std::uint32_t mId = 0;
            std::string mName;
            RemotePlayers::Id mBody = 0;
            Multiplayer::Protocol::Input mInput;
            // Client-reported moves; client and server animation movement drift apart otherwise
            float mMoveBudget = 0.f; // distance reports may still move the body; refills with speed
            std::optional<std::chrono::steady_clock::time_point> mBudgetRefilled;
            std::uint32_t mSettledInput = 0; // last input whose position was checked
            bool mTookReport = false; // body placed at the report this tick; the snapshot acks the previous input
            std::optional<osg::Vec3f> mLastReported; // the next move is charged from here
            std::optional<float> mGroundZ; // last standing, swimming or flying height
            int mRefusedMoves = 0; // since the last log line
            const char* mRefusedWhy = nullptr;
            std::chrono::steady_clock::time_point mRefusedLogged;
            std::uint8_t mJumpsDone = 0; // compared with mInput.mJumps
            bool mJumpedThisTick = false;
            std::vector<Multiplayer::Protocol::InventoryItem> mSentInventory;
            std::optional<ESM::RefNum> mOpenContainer; // open on the client
            std::uint8_t mAttacksDone = 0; // attack presses applied
            std::optional<std::string> mSentActiveSpells; // summary of the active spells last sent
            bool mReturning = false; // played before: no starting items
            std::shared_ptr<const ESM::NpcState> mRestoreState; // for the new body
            std::optional<Multiplayer::Protocol::CharacterStats> mSentCharacter;
            std::optional<std::vector<Multiplayer::Protocol::InventoryItem>> mSentEquipment;
            std::optional<std::chrono::steady_clock::time_point> mDiedAt; // set while dead
            osg::Vec3f mLastExterior; // for finding the nearest town
            // Named exterior cells it has been in or its map shows, as the map marks them: it wakes in those towns
            std::set<std::pair<int, int>> mFound;
            struct TownRespawn
            {
                osg::Vec3f mAnchor; // the town's point nearest where it died
                osg::Vec2f mCentre; // it wakes facing this
                std::string mTown;
                std::chrono::steady_clock::time_point mSince;
                bool mOutside = false; // in the wilds outside, away from its guards
                bool mAimed = false; // guards counted, body on its way
                std::optional<osg::Vec3f> mAim; // waits here for the cells to load; empty: at the anchor
                std::vector<osg::Vec3f> mGuards;
            };
            std::optional<TownRespawn> mTownRespawn; // dead at the town until a spot is found
            std::set<std::uint64_t> mFoes; // as last logged
            bool mInventorySent = false;
            std::set<const void*> mKnownCells; // cells whose removed objects the client knows
            std::set<std::uint64_t> mKnownSpawns; // runtime-created objects the client has
            unsigned mSnapshotsSinceItemScan = 0;
            std::map<std::uint64_t, std::tuple<int, bool, bool>> mSentLocks; // where it differs from the content
            const void* mLastCell = nullptr; // for noticing teleports
            osg::Vec3f mLastPosition;
            std::uint8_t mTeleports = 0;
            // Until the body arrives; a trapdoor moves it too little to notice otherwise
            struct DoorTeleport
            {
                ESM::RefId mCell;
                osg::Vec3f mTo;
                int mTicksLeft;
            };
            std::optional<DoorTeleport> mDoorTeleport;
            std::string mAccountKey; // lower case
            std::optional<Login> mLogin;
            std::optional<Rename> mRename;
            std::uint64_t mWaitCommit = 0; // account records that must be on disk before replying
            bool mLoading = false; // the stored character is being read
            bool mJoined = false; // accepted; the body is on its way
            std::vector<Outgoing> mThisTick;
            std::deque<HeldMessages> mHeld; // earlier ticks, waiting for the disk
            bool mSaveBeforeTelling = false; // this tick reports a gain or loss
            std::vector<std::byte> mSavedCharacter;
            std::shared_ptr<Story> mStory; // shared because Player is copied
            std::optional<ESM::RefNum> mTalkingTo; // current conversation's speaker
            std::optional<ESM::RefNum> mBarterWith; // the merchant whose goods it was sent
            std::optional<ESM::RefNum> mServiceWith; // the actor whose service window it opened
            std::optional<ESM::RefNum> mArrestedBy; // guard in an arrest conversation
            std::vector<ESM::RefNum> mHeldAttackers; // held off during the arrest
            int mJailDays = 0; // served once the conversation ends
            std::optional<std::chrono::steady_clock::time_point> mJailAt; // moved to prison at this time
            std::uint64_t mTalkSince = 0; // conversation order; the first talker holds the speaker
            // At conversation start: an escort it starts is undone back to here
            std::optional<Story::Snapshot> mConversationStory;
            std::optional<MWScript::Locals> mConversationSpeakerLocals;
            std::vector<std::string> mNotices; // sent at the end of the tick
            NullWindowManager::Choices mChoices; // script choice prompts and answers
            bool mQuietSkills = false; // skill changes came from jail or the console
            // What the client aimed the last lockpick or probe at; used once
            std::optional<ESM::RefNum> mToolTarget;
            float mSneakSkillTimer = 0.f; // unnoticed this long while sneaking
            // An NPC it is pickpocketing: the stacks it noticed, and whether the NPC is down (no rolls)
            struct Pickpocket
            {
                ESM::RefNum mVictim;
                std::set<ESM::RefId> mSeen;
                bool mFree = false;
            };
            std::optional<Pickpocket> mPickpocket;
            std::optional<Story::Lock> mToolWorldLock; // world lock while the story's is swapped in
            // Bed whose rest window the story last opened; sleeping there is allowed
            std::optional<std::pair<ESM::RefNum, std::chrono::steady_clock::time_point>> mRestBed;
            std::optional<std::uint64_t> mSentJournal; // journal summary as last sent
            std::optional<std::uint64_t> mSentPhase; // same for the phase
            bool mStoryTested = false;
            std::set<MWWorld::CellStore*> mTouchedCells; // took from or put into since the last save
            // Sound loops the client was told of, by object and sound
            std::map<std::pair<std::uint64_t, std::string>, Multiplayer::Protocol::WorldSound> mLoops;
            bool mWelcomed = false; // the body is placed and the client knows it
            bool mMapLoading = false; // its explored map is being read; sent before Welcome
            bool mRecordsSent = false; // the created records, before Welcome
            std::vector<std::pair<std::string, std::string>> mSentWeather; // region and weather as last sent
            std::chrono::steady_clock::time_point mClockSentAt; // when the clock was last sent
            std::optional<std::vector<std::byte>> mStoredMap;
            std::size_t mStoredMapSent = 0; // bytes of it sent
            std::vector<std::byte> mIncomingMap; // pieces so far
        };

        void handleMessage(Multiplayer::Net::ConnectionId connection, const std::vector<std::byte>& data);
        void handleHello(Multiplayer::Net::ConnectionId connection, Player& player,
            const Multiplayer::Protocol::Hello& hello);
        void completeLoads();
        void finishLogin(Multiplayer::Net::ConnectionId connection, Player& player);
        /// Actors' Actors::updateCrimePursuit for a character: its witnesses stop fighting once it paid
        void calmPaidWitnesses(Player& player, const MWWorld::Ptr& body);
        void requestRename(Multiplayer::Net::ConnectionId connection, Player& player, const std::string& name);
        void finishRename(Multiplayer::Net::ConnectionId connection, Player& player);
        void refuseRename(Multiplayer::Net::ConnectionId connection, Player& player, const std::string& name,
            const std::string& reason);
        void admit(Multiplayer::Net::ConnectionId connection, Player& player, std::optional<StoredCharacter> stored,
            std::shared_ptr<Story> story);
        void logStory(const Player& player);
        std::optional<Storage::Write> saveIfChanged(Player& player);
        // Also saves the last generated refnum, so a restarted world doesn't reuse saved items' numbers
        std::uint64_t commitWithWorld(std::vector<Storage::Write> writes);
        // Bodies are left out
        std::optional<Storage::Write> saveCellIfChanged(MWWorld::CellStore& cell);
        void restoreWorld();
        void flushHeld();
        void handleActivate(Player& player, const Multiplayer::Protocol::Activate& activate);
        void handleUse(Multiplayer::Net::ConnectionId connection, Player& player, const Multiplayer::Protocol::UseItem& use);
        void handleSelectMagic(Player& player, const Multiplayer::Protocol::SelectMagic& select);
        void handleTalk(Multiplayer::Net::ConnectionId connection, Player& player, const Multiplayer::Protocol::Talk& talk);
        void handleDialogue(
            Multiplayer::Net::ConnectionId connection, Player& player, const Multiplayer::Protocol::DialogueAction& action);
        // Empty unless alive and in reach
        MWWorld::Ptr speakerFor(const Player& player, const ESM::RefNum& refNum, float reachFactor);
        void openContainer(Multiplayer::Net::ConnectionId connection, Player& player, const MWWorld::Ptr& container);
        // As this character sees it: its own copies of quest items, uniques it looted gone
        std::vector<Multiplayer::Protocol::InventoryItem> contentsFor(const Player& player, const MWWorld::Ptr& container) const;
        void handleContainerMove(
            Multiplayer::Net::ConnectionId connection, Player& player, const Multiplayer::Protocol::ContainerMove& move);
        void openPickpocket(Multiplayer::Net::ConnectionId connection, Player& player, const MWWorld::Ptr& body,
            const MWWorld::Ptr& victim);
        void sendPickpocket(Multiplayer::Net::ConnectionId connection, const Player& player, const MWWorld::Ptr& victim);
        void pickpocketTake(
            Multiplayer::Net::ConnectionId connection, Player& player, const Multiplayer::Protocol::ContainerMove& move);
        void closePickpocket(Player& player);
        void sendContainerToViewers(const MWWorld::Ptr& container);
        void syncCharacters();
        void syncStories();
        // Enables a story-toggled object if it was originally or any present character's phase has it
        void reconcilePhases();
        // Its phase, else the world as it was
        bool visibleFor(const Player& player, const MWWorld::Ptr& object) const;
        std::vector<MWWorld::Ptr> foesOf(const MWWorld::Ptr& body) const;
        // Moved or rotated by scripts since last sent; sent a few times a second
        std::set<ESM::RefNum> mMovedObjects;
        // Nearby clients launch the bolt only if the cast succeeded
        struct CastEnded
        {
            ESM::RefNum mCaster;
            osg::Vec3f mPosition;
            ESM::RefId mWorldspace;
            bool mSucceeded = false;
        };
        std::vector<CastEnded> mCastsEnded;
        // Nearest temple or shrine marker, or outside its town if wanted
        struct WakePlace
        {
            MWWorld::ConstPtr mMarker; // no town to reach: temple or shrine; empty: wakes where it fell
            bool mInTown = false;
            bool mOutside = false;
            bool mHostileNear = false; // outside because people in town would attack
            std::string mTown;
            osg::Vec3f mAnchor;
            osg::Vec2f mCentre;
            bool mFound = false; // a town the character has found; else none was, and it is the nearest
        };
        WakePlace wakePlace(const Player& player, const MWWorld::Ptr& body) const;
        void noteMapMarkers(Player& player, const std::vector<std::byte>& map);
        Player* playerWithBody(const MWWorld::Ptr& actor);
        // Rest and wait for this character alone; world time does not move
        void handleRest(
            Multiplayer::Net::ConnectionId connection, Player& player, const Multiplayer::Protocol::Rest& rest);
        void handleLevelUp(Player& player, const Multiplayer::Protocol::LevelUp& levelUp);
        void handleMapPiece(Player& player, const Multiplayer::Protocol::MapPiece& piece);
        void requestMap(Multiplayer::Net::ConnectionId connection, Player& player);
        bool sendMap(Multiplayer::Net::ConnectionId connection, Player& player); // true once all is sent
        std::string describeFoe(const Player& player, const MWWorld::Ptr& body, const MWWorld::Ptr& foe) const;
        void leaveWorld(const Player& player, const std::string& reason);
        void syncActorEquipment();
        // Speakers face the first player talking to them; released ones get their AI back
        void holdSpeakers();

    public:
        /// Sounds and effects scripts played this tick, to players in earshot
        void sendPresentation(const std::vector<Presentation::Sound>& sounds,
            const std::vector<Presentation::Effect>& effects, const std::vector<Presentation::ObjectEffect>& objectEffects);
        /// Loops on objects to those near who see them; loops end with their object's scene
        void syncLoops(Presentation& presentation);

    private:
        void handleUnequip(Player& player, const Multiplayer::Protocol::Unequip& unequip);
        void handleDrop(
            Multiplayer::Net::ConnectionId connection, Player& player, const Multiplayer::Protocol::Drop& drop);
        void reject(Multiplayer::Net::ConnectionId connection, const std::string& reason);
        void disconnect(Multiplayer::Net::ConnectionId connection, const std::string& reason);
        void send(Multiplayer::Net::ConnectionId connection, const Multiplayer::Protocol::ServerMessage& message,
            Multiplayer::Net::Delivery delivery);

        Settings mSettings;
        RemotePlayers& mBodies;
        Storage& mStorage;
        StoryServices mStories;
        std::uint32_t mCheckpointTick = 0; // ticks into the current round of character saves
        std::deque<std::string> mCheckpointNames; // lower-case names of characters still to save this round
        std::size_t mCheckpointRoundSize = 0;
        struct HeldSpeaker
        {
            ESM::RefNum mRefNum;
            bool mAIWasOff = false; // before the hold
            float mHealth = 0; // at the start of the hold; a hit ends the conversation
            bool mWasAttacked = false;
        };
        std::map<std::uint64_t, HeldSpeaker> mHeldSpeakers;
        // Closes every talker's window
        void endConversationsWith(const ESM::RefNum& speaker);
        std::uint64_t mConversations = 0;
        // Refnum -> player id and ticks it still counts
        std::map<std::uint64_t, std::pair<std::uint32_t, int>> mActivations;
        // Activated by players this tick: the player's lock and activation state apply
        struct ActivationLock
        {
            ESM::RefNum mObject;
            std::shared_ptr<Story> mStory;
            Story::Lock mWorld; // the world's lock, put back after
            bool mApplied = false;
            unsigned int mWorldActivation = 0; // put back after
            bool mActivationApplied = false;
        };
        std::vector<ActivationLock> mActivationLocks;
        std::vector<ActivationLock> mNextActivationLocks;
        // Replies to list-or-delete logins, sent once on disk; then the connection closes
        struct Closing
        {
            Multiplayer::Net::ConnectionId mConnection;
            std::uint64_t mCommit;
            Multiplayer::Protocol::AccountInfo mInfo;
        };
        std::vector<Closing> mClosing;
        // Original enabled state of story-toggled objects; saved with the world
        std::map<std::uint64_t, std::pair<ESM::RefNum, bool>> mPhaseBaseline;
        std::vector<std::vector<std::byte>> mCreatedRecords; // as stored, sent to each arrival
        std::vector<std::unique_ptr<ActorSwap>> mCrimeSwaps; // while a crime's witnesses react
        // Body and object pairs kept apart by phase, as last given to the engine
        std::set<std::pair<ESM::RefNum, ESM::RefNum>> mApart;
        std::unordered_map<ESM::RefId, bool> mRunsOnceForAll; // by local script
        std::vector<Storage::Write> mPendingWrites; // checkpoint saves waiting for the next commit
        std::uint32_t mTicksSinceCommit = 0;
        std::set<MWWorld::CellStore*> mActiveCells; // as of the last tick
        std::deque<MWWorld::CellStore*> mReleasedCells; // saved one per tick
        std::deque<MWWorld::CellStore*> mCheckpointCells; // active cells still to checkpoint this round
        std::unordered_map<std::string, std::size_t> mSavedCells; // hash of each cell's last save
        Storage::Statistics mReportedStorage;
        std::unique_ptr<Multiplayer::Net::Endpoint> mEndpoint;
        std::map<Multiplayer::Net::ConnectionId, Player> mPlayers;
        // By lower-case name
        struct Lingering
        {
            Player mPlayer;
            std::chrono::steady_clock::time_point mSince;
        };
        std::map<std::string, Lingering> mLingering;
        std::size_t mNewCharacters = 0; // picks the next spawn town
        // NPC equipment as last seen, to notice changes
        std::map<std::uint64_t, std::vector<Multiplayer::Protocol::InventoryItem>> mActorEquipment;
        std::uint32_t mTicksSinceEquipmentCheck = 0;
        std::uint32_t mNextPlayerId = 1;
        std::vector<Multiplayer::Net::Event> mEvents;
        struct PendingRemoval
        {
            ESM::RefNum mRefNum;
            int mTicksLeft;
            MWWorld::CellStore* mCell = nullptr; // where it was
            std::uint32_t mPlayerId = 0; // who is taking it
        };
        // Started by a conversation step; undone and sent home if the character leaves
        struct Escort
        {
            std::string mCharacter;
            ESM::RefNum mBody;
            ESM::RefNum mFollower;
            ESM::RefId mHomeCell;
            ESM::Position mHome;
            Story::Undo mUndo;
            std::optional<MWScript::Locals> mFollowerLocals; // character's copy of its locals, before
            bool mReturning = false; // released, walking home while seen
            osg::Vec3f mLastPosition;
            float mStillSeconds = 0;
            ESM::RefNum mFighting; // for the log
        };
        std::vector<Escort> mEscorts;
        // Story and actors before a conversation step, to see who starts following and what changed
        struct ConversationStep
        {
            Story::Snapshot mStory;
            struct Actor
            {
                std::size_t mFollowing = 0;
                ESM::RefId mCell;
                ESM::Position mPosition;
            };
            std::map<ESM::RefNum, Actor> mActors;
            ESM::RefNum mSpeaker;
            std::optional<MWScript::Locals> mSpeakerLocals;
        };
        ConversationStep beforeStep(const Player& player, const MWWorld::Ptr& speaker, const MWWorld::Ptr& body) const;
        /// Reason the reported move is refused, or nullptr. grounded: it stands there
        const char* refuseReportedMove(
            const Player& player, const MWWorld::Ptr& body, const osg::Vec3f& to, bool& grounded) const;
        void afterStep(const Player& player, const MWWorld::Ptr& body, ConversationStep& before);
        void releaseEscorts(Player& player); // undo and send home its followers
        void sendHome(Escort& escort, const MWWorld::Ptr& follower, bool instantly);
        void updateReturns(); // escorts walking home
        unsigned mTicksSinceReturns = 0;

        // Notes a unique as taken by this character; true if a quest item comes back for others
        bool keepForOthers(const PendingRemoval& removal);
        /// The taken copy gets a new refnum so the content's original can respawn
        void freeTakenRefNum(const PendingRemoval& removal);
        void carryLocals(std::uint32_t playerId, const ESM::RefNum& from, const ESM::RefNum& to);
        void sendRecords(Multiplayer::Net::ConnectionId connection);
        Multiplayer::Protocol::WorldClock worldClock() const;
        std::chrono::steady_clock::time_point mWeatherCheckedAt;
        std::vector<std::pair<std::string, std::string>> mWeather; // each region's, as last checked
        /// Stores the records made since made.begin() and sends them to everyone
        void publishCreated(CreatedRecords& made);
        /// In the story scope: the merchant's gold for that character, as vanilla resets it
        void restockGold(const MWWorld::Ptr& merchant);
        /// In the story scope: opens a service the speaker gives, or says why not
        void openService(Multiplayer::Net::ConnectionId connection, Player& player, const MWWorld::Ptr& speaker,
            MWBase::DialogueManager::ServiceType service, MWBase::DialogueManager::ResponseCallback& said);
        void handleTrade(Multiplayer::Net::ConnectionId connection, Player& player, const Multiplayer::Protocol::Trade& trade);
        void handleChargenChoice(Multiplayer::Net::ConnectionId connection, Player& player,
            const Multiplayer::Protocol::ChargenChoice& choice);
        Multiplayer::Protocol::ControlState controlState(const Player& player) const;
        Multiplayer::Protocol::PlayerAppearance appearanceOf(const Player& player, const MWWorld::Ptr& body) const;
        void handleServiceUse(
            Multiplayer::Net::ConnectionId connection, Player& player, const Multiplayer::Protocol::ServiceUse& use);
        /// Brewing, repairing, recharging, and enchanting with a soul gem of one's own
        void craftAlone(Multiplayer::Net::ConnectionId connection, Player& player, const MWWorld::Ptr& body,
            const Multiplayer::Protocol::ServiceUse& use);
        void repairAlone(Multiplayer::Net::ConnectionId connection, Player& player, const MWWorld::Ptr& body,
            const Multiplayer::Protocol::ServiceUse& use);
        void enchant(Multiplayer::Net::ConnectionId connection, Player& player, const MWWorld::Ptr& body,
            const MWWorld::Ptr& enchanter, const Multiplayer::Protocol::ServiceUse& use);
        /// A travel actor's destinations, by the cell name its window shows
        static std::vector<std::pair<std::string, ESM::Position>> destinationsOf(const MWWorld::Ptr& actor);
        /// Respawned objects that clients still hide
        void tellRestored(const std::vector<ESM::RefNum>& restored);
        /// Per-cell reset times for door tooltips
        Multiplayer::Protocol::ResetTimes resetTimes() const;
        /// Someone is looting the body or standing on its respawn spot
        bool inTheWayOfRespawn(const MWWorld::Ptr& actor) const;
        bool anyoneIn(const ESM::RefId& cell) const;
        /// Empty if none
        std::string characterWithBody(const ESM::RefNum& body) const;
        /// The killer's story keeps the respawned quest actor dead. False if not playing
        bool keepDeadFor(const std::string& character, const ESM::RefNum& actor, const ESM::RefId& record);
        static void keepDead(Player& player, const ESM::RefNum& actor, const ESM::RefId& record);
        /// The first guard arrests; the rest wait. False unless the target is a player's body
        bool arrest(const MWWorld::Ptr& guard, const MWWorld::Ptr& target);
        /// Serves the sentence, else every pursuing guard attacks
        void endArrest(Multiplayer::Net::ConnectionId connection, Player& player);
        /// As vanilla: bounty, crimes and stolen goods go now; days are served after the conversation
        void sentenceToJail(const MWWorld::Ptr& body);
        /// A random skill changes per day; the client fades out before the move
        void serveSentence(Multiplayer::Net::ConnectionId connection, Player& player);
        /// Once the screen is dark
        void moveToPrisons();
        /// Nearest dry, level spot out of hostiles' reach: in the town, or in the wilds outside it and out of the
        /// guards' sight (else the farthest from them).
        /// nearestGuard: distance to the nearest guard; nearestHostile: which hostile and how far (empty: none).
        std::optional<ESM::Position> spotForTownRespawn(const Player& player, const MWWorld::Ptr& body,
            const Player::TownRespawn& respawn, const osg::Vec3f& around,
            float& nearestGuard, std::string& nearestHostile) const;
        /// From content data only, since the cells there may not be loaded
        std::optional<osg::Vec3f> aimOutsideTown(const Player::TownRespawn& respawn) const;
        /// All cells around the point are loaded
        bool cellsReadyAround(const osg::Vec3f& at) const;
        /// Actors walking home after a fight (AiInternalTravel), put back if their cell unloads first.
        /// mGaveUp: hit the chase limit, ignores everyone until home.
        struct Returning
        {
            osg::Vec3f mHome;
            bool mGaveUp = false;
        };
        std::map<ESM::RefNum, Returning> mReturning;
        std::vector<osg::Vec3f> activeGuards() const;
        /// Non-guard, non-player actors that would attack a character, with their aggro radius
        /// Where actors would attack the body, and how far they reach, by how they stand with its character
        std::vector<std::pair<osg::Vec2f, float>> activeHostiles(
            const MWWorld::Ptr& body, Story* story, bool npcsOnly = false) const;
        const Towns& towns() const;
        mutable std::unique_ptr<Towns> mTowns; // built at the first death
        /// Crimes and stolen goods go into the story to save and back onto each new body
        void keepCrimes(Player& player, const MWWorld::Ptr& body);
        void restoreCrimes(Player& player, const MWWorld::Ptr& body);
        void forgetCrimes(const ESM::RefNum& body);
        /// Walking away from the arresting guard counts as resisting
        void watchArrests();
        /// Vanilla pauses the world during a guard's talk; here the body's attackers stop instead
        void holdAttackers(Player& player, const MWWorld::Ptr& body);
        LootRules mLoot;
        Respawns mRespawns{ mLoot };
        std::chrono::steady_clock::time_point mRespawnsNoticed;
        std::map<ESM::RefId, Respawns::Clock::time_point> mSentResetTimes; // as last sent
        std::map<ESM::RefNum, Respawns::Clock::time_point> mSentObjectTimes;
        std::vector<PendingRemoval> mPendingRemovals;
    };
}

#endif
