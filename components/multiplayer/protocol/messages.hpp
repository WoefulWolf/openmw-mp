#ifndef OPENMW_COMPONENTS_MULTIPLAYER_PROTOCOL_MESSAGES_H
#define OPENMW_COMPONENTS_MULTIPLAYER_PROTOCOL_MESSAGES_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace Multiplayer::Protocol
{
    /// Client and server must match exactly
    constexpr std::uint16_t protocolVersion = 54;

    constexpr std::size_t maxNameLength = 32;
    constexpr std::size_t maxPasswordLength = 128;
    constexpr std::size_t maxCharactersPerAccount = 8;
    constexpr std::size_t maxDialogueResponses = 32;
    constexpr std::size_t maxDialogueText = 16384;
    constexpr std::size_t maxDialogueTopics = 2048;
    constexpr std::size_t maxTopicLength = 256;
    constexpr std::size_t maxDialogueChoices = 32;
    constexpr std::size_t maxObjectMoves = 4096;
    constexpr std::size_t maxJournalBytes = 4 * 1024 * 1024;
    constexpr std::size_t maxMapBytes = 64 * 1024 * 1024;
    constexpr std::size_t maxMapPiece = 64 * 1024;
    constexpr std::size_t maxPackedRecord = 64 * 1024; // one created record as a small save
    constexpr std::size_t maxRecordsPerMessage = 256;
    constexpr std::size_t maxMagicEffects = 32;
    constexpr std::size_t mapBacklog = 128 * 1024; // the next piece waits until less is unacknowledged
    constexpr std::size_t maxPhaseObjects = 65535;

    /// Brackets an action's description in notice text; the client shows the player's key for it
    constexpr char actionKeyMarker = '\x1f';
    constexpr std::size_t maxContentFiles = 512;
    constexpr std::size_t maxContentFileName = 260;
    constexpr std::size_t maxReasonLength = 256;
    constexpr std::size_t maxSnapshotPlayers = 256;
    constexpr std::size_t maxSnapshotActors = 1024;
    constexpr std::size_t maxSnapshotDoors = 512;
    constexpr std::size_t maxCellIdLength = 256;
    constexpr std::size_t maxInventoryItems = 1024;
    constexpr std::size_t maxRegions = 1024; // weather regions (Tamriel Rebuilt adds many)
    constexpr std::size_t maxCharacterStats = 128; // Each for attributes and skills
    constexpr std::size_t maxEquipmentSlots = 32;
    constexpr std::size_t maxPathLength = 260;
    constexpr std::size_t maxSpells = 1024;
    constexpr std::size_t maxActiveSpells = 256;
    constexpr std::size_t maxSpellEffects = 64;
    constexpr std::size_t maxRecordIdLength = 256;
    constexpr std::size_t maxRemovedObjects = 4096;

    struct Vec3
    {
        float mX = 0;
        float mY = 0;
        float mZ = 0;
    };

    /// Stable across machines with the same load order, which Hello checks
    struct RefNum
    {
        std::uint32_t mIndex = 0;
        std::int32_t mContentFile = -1;
    };

    // Client -> server --------------------------------------------------------------------------

    /// First message on a connection. Registers unknown accounts; with no character name the
    /// server only lists the account's characters.
    struct Hello
    {
        std::uint16_t mVersion = protocolVersion;
        std::string mName; // Character
        std::vector<std::string> mContentFiles; // Load order, lower-cased
        std::string mAccount;
        std::string mPassword;
        std::string mDeleteCharacter; // Character name typed again: delete it instead of joining
    };

    /// The server moves the body and accepts mPosition if its checks allow the move
    struct Input
    {
        std::uint32_t mSequence = 0;
        float mYaw = 0; // Radians
        float mPitch = 0;
        float mForward = 0; // -1..1
        float mRight = 0; // -1..1
        std::uint8_t mFlags = 0;
        // Wrapping count, so a one-frame jump survives its input being lost or replaced
        std::uint8_t mJumps = 0;
        // Snapshot::mTeleports seen; input is not applied until it matches
        std::uint8_t mTeleports = 0;
        std::uint8_t mStance = 0; // MWMechanics::DrawState: 0 nothing, 1 weapon, 2 spell
        // Wrapping count like mJumps, so a click shorter than a tick still attacks
        std::uint8_t mAttacks = 0;
        // With sReported: where input mSequence - 1 left the player, checked against server physics
        Vec3 mPosition;

        static constexpr std::uint8_t sRun = 1 << 0;
        static constexpr std::uint8_t sJump = 1 << 1; // PlayerState: jumped since the last snapshot
        static constexpr std::uint8_t sSneak = 1 << 2;
        static constexpr std::uint8_t sAttack = 1 << 3; // Attack or cast held
        static constexpr std::uint8_t sDead = 1 << 4; // PlayerState only
        static constexpr std::uint8_t sHit = 1 << 5; // PlayerState only: recoiling
        static constexpr std::uint8_t sKnockdown = 1 << 6; // PlayerState only
        static constexpr std::uint8_t sReported = 1 << 7; // Input only: mPosition is set
    };

    /// The server checks and does it; the client does nothing itself
    struct Activate
    {
        RefNum mTarget;
        std::uint8_t mTake = 0; // Book or scroll Take button; activating one reads it
    };

    struct Talk
    {
        RefNum mActor;
    };

    struct DialogueAction
    {
        static constexpr std::uint8_t sTopic = 0;
        static constexpr std::uint8_t sChoice = 1;
        static constexpr std::uint8_t sGoodbye = 2;
        static constexpr std::uint8_t sService = 3; // mChoice: MWBase::DialogueManager::ServiceType
        static constexpr std::uint8_t sPersuade = 4; // mChoice: MWBase::MechanicsManager::PersuasionType
        std::uint8_t mKind = sTopic;
        std::string mTopic; // sTopic: as listed
        std::int32_t mChoice = 0;
    };

    /// Only on a server started with --test-console
    struct TestConsole
    {
        std::string mLine;
    };

    /// Lockpick or probe target, used when the swing lands
    struct UseTool
    {
        RefNum mTarget;
    };

    /// Done at once for this character only; world time does not move
    struct Rest
    {
        std::uint8_t mHours = 1;
        std::uint8_t mSleep = 0; // Rest rather than wait
    };

    struct LevelUp
    {
        std::vector<std::string> mAttributes; // Serialized ids
    };

    /// As GetButtonPressed reads it
    struct ChoiceAnswer
    {
        std::int32_t mButton = -1;
    };

    struct UseItem
    {
        std::string mRecord; // Serialized record id
    };

    struct Unequip
    {
        std::int8_t mSlot = -1;
    };

    /// The client already placed its own copy; the server places the real one and names it back
    struct Drop
    {
        std::string mRecord;
        std::int32_t mCount = 0;
        Vec3 mPosition;
        float mYaw = 0;
        RefNum mLocalObject; // The client's copy
        // Which stack, when they differ; the server's state of it is what drops
        std::int32_t mCharge = -1;
        float mEnchantCharge = -1.f;
        std::string mSoul;
    };

    struct ContainerMove
    {
        RefNum mContainer; // Server's number
        std::string mRecord;
        std::int32_t mCount = 0;
        std::uint8_t mTake = 1; // 1 take out, 0 put in
    };

    /// One of the two is empty
    struct SelectMagic
    {
        std::string mSpell; // Serialized spell id
        std::string mItem; // Serialized id of an inventory item
    };

    struct ContainerClose
    {
        RefNum mContainer;
    };

    // Server -> client --------------------------------------------------------------------------

    struct Welcome
    {
        std::uint32_t mPlayerId = 0;
        float mTickRate = 30;
        Vec3 mPosition;
        float mYaw = 0;
        std::string mCell; // Serialized interior cell id, empty outside
    };

    struct Reject
    {
        std::string mReason;
    };

    /// Answer to Talk or DialogueAction
    struct DialogueReply
    {
        static constexpr std::uint8_t sStarted = 0;
        static constexpr std::uint8_t sContinued = 1;
        static constexpr std::uint8_t sRefused = 2; // The speaker won't talk
        static constexpr std::uint8_t sEnded = 3; // Goodbye, or the speaker left
        static constexpr std::uint8_t sForced = 4; // Talks unasked, like a guard arresting
        struct Response
        {
            std::string mTitle; // Topic; empty for a greeting or a choice answer
            std::string mText;
        };
        struct Topic
        {
            std::string mName;
            std::uint8_t mFlags = 0; // MWBase::DialogueManager::TopicType bits
        };
        RefNum mActor;
        std::uint8_t mStatus = sContinued;
        std::vector<Response> mResponses;
        std::vector<Topic> mTopics;
        std::vector<std::pair<std::string, std::int32_t>> mChoices;
        std::uint8_t mGoodbye = 0; // Only goodbye is left
        // How the speaker stands with this character: its base and crime disposition, and its gold for trade
        std::int32_t mDisposition = 0;
        std::int32_t mCrimeDisposition = 0;
        std::int32_t mGold = 0;
    };

    /// Shown in a message box, as vanilla does
    struct Notice
    {
        std::string mText;
    };

    /// Script-moved objects, sent as they move and for each cell coming into view
    struct ObjectMove
    {
        RefNum mRefNum; // Server's
        Vec3 mPosition;
        Vec3 mRotation; // Radians
        float mAttitude[4] = { 0, 0, 0, 1 }; // As drawn (x, y, z, w); RotateWorld turns only this
    };
    struct ObjectMoves
    {
        std::vector<ObjectMove> mObjects;
    };

    /// A script MessageBox with buttons, answered with ChoiceAnswer
    struct Choice
    {
        std::string mText;
        std::vector<std::string> mButtons;
    };

    /// The whole journal as vanilla save records, sent when it changes
    struct JournalState
    {
        std::vector<std::byte> mRecords;
    };

    /// Content objects the character's story enabled or disabled, sent whole on change
    struct PhaseState
    {
        std::vector<std::pair<RefNum, std::uint8_t>> mObjects; // 1 enabled, 0 disabled

        struct Lock
        {
            RefNum mRefNum;
            std::int32_t mLevel = 0; // Negated while unlocked
            std::uint8_t mLocked = 0;
            std::uint8_t mDisarmed = 0; // 1: the content's trap is gone
        };
        std::vector<Lock> mLocks;
    };

    /// Locks in view that differ from the content, as this player sees them
    struct LockStates
    {
        std::vector<PhaseState::Lock> mLocks;
    };

    /// Sent before Welcome, or alone for a login without a character or with a deletion
    struct AccountInfo
    {
        std::vector<std::string> mCharacters;
        std::string mNotice; // Registered, deleted, ...
    };

    struct PlayerJoined
    {
        std::uint32_t mPlayerId = 0;
        std::string mName;
        Vec3 mPosition;
        float mYaw = 0;
        std::string mRace;
        std::string mHead;
        std::string mHair;
        std::uint8_t mFemale = 0;
    };

    /// A player's looks and birthsign, to every client when they change (its own client too)
    struct PlayerAppearance
    {
        std::uint32_t mPlayerId = 0;
        std::string mRace;
        std::string mHead;
        std::string mHair;
        std::uint8_t mFemale = 0;
        std::string mBirthsign;
        std::string mName; // the character's, renamed in character creation's review
    };

    /// A character creation menu its scripts opened (a MWGui::GuiMode)
    struct ChargenMenu
    {
        std::uint8_t mMode = 0;
    };

    /// What the character's scripts left the player able to do: control switches and the menus allowed
    struct ControlState
    {
        std::uint8_t mChargen = 0; // in character creation
        std::uint32_t mAllowedWindows = 0; // MWGui::GuiWindow
        std::vector<std::pair<std::string, std::uint8_t>> mSwitches;
    };

    struct PlayerLeft
    {
        std::uint32_t mPlayerId = 0;
    };

    struct PlayerState
    {
        std::uint32_t mPlayerId = 0;
        Vec3 mPosition;
        float mYaw = 0;
        float mForward = 0;
        float mRight = 0;
        std::uint8_t mFlags = 0; // Input flags
        std::uint8_t mStance = 0;
        std::uint8_t mHealth = 255; // Fraction of base health, 0..255
        float mPitch = 0; // Radians
        std::string mSpell; // With mStance 2: the spell to show
        std::uint8_t mAttacks = 0; // Input::mAttacks, so a quick click shows too
    };

    struct ActorState
    {
        RefNum mRefNum;
        Vec3 mPosition;
        float mYaw = 0;
        std::uint8_t mHealth = 255; // Fraction of base health, 0..255
        std::uint8_t mFlags = 0;
        std::uint8_t mStance = 0; // MWMechanics::DrawState
        float mPitch = 0; // Radians
        std::string mSpell; // With mStance 2: the spell to show
        std::uint8_t mIdle = 0; // 2..9 for idle2..idle9, 0 for none

        // Animation state that movement alone doesn't show
        static constexpr std::uint8_t sDead = 1 << 0;
        static constexpr std::uint8_t sRun = 1 << 1;
        static constexpr std::uint8_t sSneak = 1 << 2;
        static constexpr std::uint8_t sAttack = 1 << 3; // Swinging or casting
        static constexpr std::uint8_t sHit = 1 << 4; // Recoiling
        static constexpr std::uint8_t sKnockdown = 1 << 5;
        // The engine clears sAttack the frame a cast starts, so casts need their own flag
        static constexpr std::uint8_t sCasting = 1 << 6;
    };

    struct DynamicStats
    {
        float mHealth = 0;
        float mHealthBase = 0;
        float mMagicka = 0;
        float mMagickaBase = 0;
        float mFatigue = 0;
        float mFatigueBase = 0;
    };

    struct DoorState
    {
        RefNum mRefNum;
        std::uint8_t mState = 0; // MWWorld::DoorState: 0 idle, 1 opening, 2 closing
        float mYaw = 0;
    };

    /// The world as one player sees it, sent every tick
    struct Snapshot
    {
        std::uint32_t mTick = 0;
        std::uint32_t mAckedInput = 0; // Last Input sequence applied
        Vec3 mPosition; // Authoritative
        float mYaw = 0;
        std::string mCell; // Serialized interior cell id, empty outside
        std::uint8_t mTeleports = 0; // A change moves the client
        DynamicStats mStats;
        std::uint8_t mDead = 0;
        std::uint8_t mReactions = 0; // Input::sHit, Input::sKnockdown
        std::vector<PlayerState> mPlayers; // Others in this player's cells
        std::vector<ActorState> mActors;
        std::vector<DoorState> mDoors;
    };

    struct InventoryItem
    {
        std::string mRecord; // Serialized record id
        std::int32_t mCount = 0;
        std::int8_t mSlot = -1; // MWWorld::InventoryStore slot, -1 if not equipped
        std::int32_t mCharge = -1; // Condition or uses left, -1 full
        float mEnchantCharge = -1.f; // -1 full
        std::string mSoul; // Serialized creature id, or empty
    };

    /// The barter window's offer: items as the client saw them, mBalance as the window shows it (negative when the
    /// player pays). The server prices and haggles it again.
    struct Trade
    {
        RefNum mMerchant;
        std::int32_t mBalance = 0;
        std::vector<InventoryItem> mBought;
        std::vector<InventoryItem> mSold;
    };

    /// One effect of a spell made or an enchantment, as ESM::ENAMstruct (ids serialized)
    struct MagicEffect
    {
        std::string mEffect;
        std::string mSkill;
        std::string mAttribute;
        std::int32_t mRange = 0;
        std::int32_t mArea = 0;
        std::int32_t mDuration = 0;
        std::int32_t mMagnitudeMin = 0;
        std::int32_t mMagnitudeMax = 0;
    };

    /// A service picked in its window: a skill to train, a spell to buy, a destination (mId), an item to repair or
    /// enchant (mItem), a spell made or an enchantment (mName, mEffects), or potions brewed (mService 100)
    /// A character creation choice made in a menu, or the menus closed (sDone)
    struct ChargenChoice
    {
        static constexpr std::uint8_t sRace = 1;
        static constexpr std::uint8_t sClass = 2;
        static constexpr std::uint8_t sMadeClass = 3;
        static constexpr std::uint8_t sBirthsign = 4;
        static constexpr std::uint8_t sDone = 5;
        static constexpr std::uint8_t sName = 6;
        std::uint8_t mKind = 0;
        std::string mRace;
        std::string mHead;
        std::string mHair;
        std::uint8_t mFemale = 0;
        std::string mId; // the class or birthsign picked
        // A class made: its name, description, specialization, two attributes, five major and five minor skills;
        // or the character's new name (sName)
        std::string mName;
        std::string mDescription;
        std::int32_t mSpecialization = 0;
        std::vector<std::string> mAttributes;
        std::vector<std::string> mMajorSkills;
        std::vector<std::string> mMinorSkills;
    };

    struct ServiceUse
    {
        RefNum mActor;
        std::uint8_t mService = 0; // MWBase::DialogueManager::ServiceType
        std::string mId;
        InventoryItem mItem;
        std::string mName;
        std::vector<MagicEffect> mEffects;
        InventoryItem mGem;
        std::int32_t mCastStyle = 0;
        std::vector<InventoryItem> mIngredients;
        std::int32_t mCount = 1;
    };

    /// Sent whole when the server's copy changes
    struct InventoryState
    {
        std::vector<InventoryItem> mItems;
    };

    /// Content objects that are gone, sent as it happens and for each cell coming into view
    struct ObjectsRemoved
    {
        std::vector<RefNum> mObjects;
    };

    /// Content objects that respawned
    struct ObjectsRestored
    {
        std::vector<RefNum> mObjects;
    };

    /// All pending respawns, resent when one changes; the client counts down itself
    struct ResetTimes
    {
        struct Cell
        {
            std::string mCell; // ESM::RefId text
            std::uint32_t mSeconds = 0; // Until the last of it is due; 0: due once everyone leaves
        };
        std::vector<Cell> mCells; // Interiors, shown on the doors that lead there
        struct Object
        {
            RefNum mRefNum;
            std::uint32_t mSeconds = 0; // 0: due once its body is free, or a container once everyone leaves
        };
        std::vector<Object> mObjects; // Friendly actors' bodies and exterior containers, shown on themselves
    };

    /// A piece of a character's explored map, as the client saves it; the server keeps it as is.
    /// From the client as it changes, from the server before Welcome.
    struct MapPiece
    {
        std::uint32_t mTotal = 0; // bytes of the whole map
        std::uint32_t mOffset = 0;
        std::vector<std::byte> mData;
    };

    /// The client fades out, the server moves the body to prison, then the client fades back in
    struct JailSentence
    {
        std::uint16_t mDays = 1;
        struct Skill
        {
            std::uint8_t mSkill = 0; // ESM::Skill index
            std::int32_t mValue = 0; // New base value
            std::int8_t mChange = 0; // +1 or -1
        };
        std::vector<Skill> mSkills; // One per day served
    };

    /// Sent when placed and for each cell coming into view. mRefNum is the server's.
    struct ObjectPlaced
    {
        RefNum mRefNum;
        std::string mRecord;
        std::int32_t mCount = 0;
        Vec3 mPosition;
        float mYaw = 0;
        float mRotX = 0; // ESM::Position rot[0] and rot[1]: a content object's copy keeps its tilt
        float mRotY = 0;
        float mScale = 1;
        std::string mCell; // Serialized cell id
        std::uint8_t mYours = 0; // 1: the client already has it as mLocalObject
        RefNum mLocalObject;
        // An item's state, for its tooltip
        std::int32_t mCharge = -1;
        float mEnchantCharge = -1.f;
        std::string mSoul;
    };

    /// Sent on opening and on any change while open
    struct ContainerContents
    {
        RefNum mContainer;
        std::uint8_t mLocked = 0; // 1 locked, 2 a trap went off
        std::vector<InventoryItem> mItems; // mSlot is unused
    };

    struct StatValue
    {
        std::string mId; // Serialized record id
        float mBase = 0;
        std::int32_t mIncreases = 0; // Attributes: skill increases since the last level-up
        float mDamage = 0; // Below the base until restored
    };

    /// Sent on joining and on change
    struct CharacterStats
    {
        std::int32_t mLevel = 1;
        std::string mClass; // Serialized class id
        std::vector<StatValue> mAttributes;
        std::vector<StatValue> mSkills;
        std::vector<std::string> mSpells; // Serialized ids, including powers and abilities
        std::int32_t mBounty = 0;
        std::int32_t mLevelProgress = 0; // Major and minor skill increases towards the next level
    };

    /// From a bed's ShowRestMenu
    struct RestMenu
    {
        RefNum mBed;
    };

    /// The client opens the level-up window after resting
    struct LevelUpReady
    {
    };

    /// A service the speaker gives this character: the client opens its window. For barter, mGoods are what the
    /// merchant sells (its own and its containers'), and mGold its gold for this character.
    struct ServiceOpen
    {
        RefNum mActor;
        std::uint8_t mService = 0; // MWBase::DialogueManager::ServiceType
        std::vector<InventoryItem> mGoods;
        std::int32_t mGold = 0;
    };

    /// Records the game made (spells, enchanted items, potions), each a small save; all of them before Welcome,
    /// then each as it is made
    struct Records
    {
        std::vector<std::vector<std::byte>> mRecords;
    };

    /// The world's date and time and each region's weather: before Welcome, every few seconds and when weather changes
    struct WorldClock
    {
        std::int32_t mYear = 0;
        std::int32_t mMonth = 0;
        std::int32_t mDay = 0;
        std::int32_t mDaysPassed = 0;
        float mHour = 0.f;
        float mTimeScale = 0.f;
        struct RegionWeather
        {
            std::string mRegion;
            std::string mWeather;
        };
        std::vector<RegionWeather> mWeather;
    };

    /// What a sneaking character sees to steal from an NPC (its unequipped stacks it noticed), as a pickpocket opens
    /// and after each take; closed when it is caught. Takes and the close are ContainerMove and ContainerClose
    struct PickpocketState
    {
        RefNum mActor;
        std::uint8_t mOpen = 1;
        std::vector<InventoryItem> mItems;
    };

    /// The answer to a ServiceUse; why not is a Notice
    struct ServiceDone
    {
        RefNum mActor;
        std::uint8_t mService = 0;
        std::uint8_t mDone = 0;
        std::string mId;
    };

    /// The answer to a Trade; why not is a Notice
    struct TradeResult
    {
        RefNum mMerchant;
        std::uint8_t mAccepted = 0; // 0 haggled down, 1 traded, 2 refused (a Notice says why), 3 stolen goods taken
        std::int32_t mGold = 0; // the merchant's gold for this character after it
    };

    /// A rest the server ran: the screen stays dark a second per hour, as vanilla's progress bar
    struct Rested
    {
        std::uint8_t mHours = 0; // 1..24; fewer than asked if woken
        std::uint8_t mLevelUp = 0; // 1: then the level-up window opens
    };

    /// Whether an ending cast worked, so its bolt flies here too. mAttach as in WorldSound.
    struct CastOutcome
    {
        std::uint8_t mAttach = 1;
        RefNum mObject;
        std::uint32_t mPlayerId = 0;
        std::uint8_t mSucceeded = 0;
    };

    /// The client announces it as vanilla does
    struct SkillRaised
    {
        std::string mSkill; // Serialized id
        std::int32_t mLevel = 0;
        std::uint8_t mLevelUp = 0; // Enough progress to level up
    };

    /// Sent on change and to players who join later
    struct PlayerEquipment
    {
        std::uint32_t mPlayerId = 0;
        std::vector<InventoryItem> mItems;
    };

    /// Follows the object or body it's attached to
    struct WorldSound
    {
        std::uint8_t mAttach = 0; // 0 at mPosition, 1 on mObject, 2 on player mPlayerId
        RefNum mObject;
        std::uint32_t mPlayerId = 0;
        Vec3 mPosition;
        std::string mSound; // Serialized sound id; if empty, mFile is played
        std::string mFile;
        float mVolume = 1;
        float mPitch = 1;
        std::uint8_t mVoice = 0; // said, as Say: lips move, and the subtitle shows if the client wants it
        std::string mSubtitle;
        std::uint8_t mLoop = 0; // 1: loops on mObject until a 2 for the same sound
        std::uint8_t mMode = 0; // the engine's play mode bits, for loops
    };

    struct ActorEffect
    {
        std::uint8_t mAttach = 1; // 1 on mObject, 2 on player mPlayerId
        RefNum mObject;
        std::uint32_t mPlayerId = 0;
        std::uint8_t mRemove = 0; // 1: remove mEffectId, or all if empty
        std::string mModel;
        std::string mEffectId;
        std::string mBone;
        std::string mTexture;
        std::uint8_t mLoop = 0;
        std::uint8_t mAmbientLight = 1;
    };

    /// As the savegame stores it
    struct ActiveEffectState
    {
        std::string mEffectId; // Serialized magic effect id
        std::string mArg; // Serialized skill or attribute id, or empty
        float mMagnitude = 0;
        float mDuration = 0;
        float mTimeLeft = 0;
        std::int32_t mIndex = 0;
    };

    struct ActiveSpellState
    {
        std::string mId; // Server's id for this instance
        std::string mSource; // Serialized spell, potion or item id
        std::string mName;
        std::uint32_t mFlags = 0; // ESM::ActiveSpells::Flags
        std::vector<ActiveEffectState> mEffects;
    };

    /// Temporary spells only; the client gets the rest from spells and equipment
    struct PlayerActiveSpells
    {
        std::vector<ActiveSpellState> mSpells;
    };

    struct WorldEffect
    {
        std::string mModel;
        std::string mTexture; // Particle texture override, may be empty
        Vec3 mPosition;
        float mScale = 1;
        std::uint8_t mMagic = 0;
        std::uint8_t mAmbientLight = 1;
    };

    /// Sent for each NPC in a cell coming into view, and on change
    struct ActorEquipment
    {
        RefNum mActor; // Server's number
        std::vector<InventoryItem> mItems;
    };

    using ClientMessage
        = std::variant<Hello, Input, Activate, UseItem, Unequip, Drop, ContainerMove, ContainerClose, SelectMagic, Talk,
            DialogueAction, TestConsole, ChoiceAnswer, UseTool, Rest, LevelUp, MapPiece, Trade, ServiceUse,
            ChargenChoice>;
    using ServerMessage = std::variant<Welcome, Reject, PlayerJoined, PlayerLeft, Snapshot, InventoryState,
        ObjectsRemoved, ObjectPlaced, ContainerContents, CharacterStats, PlayerEquipment,
        WorldSound, WorldEffect, ActorEffect, PlayerActiveSpells, ActorEquipment, AccountInfo, DialogueReply, Notice,
        JournalState, PhaseState, LockStates, ObjectsRestored, ResetTimes, JailSentence, Choice, ObjectMoves,
        RestMenu, LevelUpReady, SkillRaised, CastOutcome, MapPiece, Rested, ServiceOpen, TradeResult, ServiceDone,
        Records, PickpocketState, WorldClock, PlayerAppearance, ChargenMenu, ControlState>;

    std::vector<std::byte> encode(const ClientMessage& message);
    std::vector<std::byte> encode(const ServerMessage& message);

    /// Throws DecodeError for anything malformed.
    ClientMessage decodeClient(std::span<const std::byte> bytes);
    ServerMessage decodeServer(std::span<const std::byte> bytes);
}

#endif
