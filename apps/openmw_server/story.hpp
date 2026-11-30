#ifndef OPENMW_SERVER_STORY_H
#define OPENMW_SERVER_STORY_H

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include <components/esm/position.hpp>
#include <components/esm3/refnum.hpp>
#include <components/esm3/stolenitems.hpp>
#include <components/esm/refid.hpp>

#include "../openmw/mwdialogue/dialoguemanagerimp.hpp"
#include "../openmw/mwdialogue/journalimp.hpp"
#include "../openmw/mwscript/globalscripts.hpp"
#include "../openmw/mwscript/interpretercontext.hpp"
#include "../openmw/mwscript/locals.hpp"
#include "../openmw/mwworld/globals.hpp"
#include "../openmw/mwworld/ptr.hpp"
#include "../openmw/mwworld/timestamp.hpp"

namespace MWBase
{
    class Environment;
}

namespace ESM
{
    class ESMReader;
    class ESMWriter;
}

namespace OMWServer
{
    /// One character's journal, dialogue, globals, global scripts and object locals, using the
    /// engine's own classes. The calendar stays the world's and is copied in each time it runs.
    class Story
    {
    public:
        /// Read a saved story into it, or begin()
        Story(const Compiler::Extensions& extensions, Translation::Storage& translations);

        /// Runs the startup scripts for a new character: with character creation (as a vanilla new game), or with
        /// it done (skipped)
        void begin(bool chargen = false);

        /// Until Sellus Gravius gives the duty to see Caius Cosades (CharGenState -1)
        bool inChargen() const;

        /// How the world had an object before any story changed it (others' phases may have it hidden now)
        static void setBaseline(std::function<std::optional<bool>(const ESM::RefNum&)> baseline);
        /// What it chose in character creation's menus; the birthsign is kept
        struct Chargen
        {
            bool mRaceChosen = false;
            bool mClassChosen = false;
        };
        Chargen& chargen() { return mChargen; }
        ESM::RefId& birthsign() { return mBirthsign; }

        bool wasRead() const { return mRead; }

        void write(ESM::ESMWriter& writer) const;

        /// False if the record isn't a story record
        bool readRecord(ESM::ESMReader& reader, std::uint32_t type);

        MWDialogue::Journal& journal() { return mJournal; }
        MWDialogue::DialogueManager& dialogue() { return mDialogue; }
        MWWorld::Globals& globals() { return mGlobals; }
        MWScript::GlobalScripts& scripts() { return mScripts; }

        struct ObjectLocals
        {
            ESM::RefId mScript;
            MWScript::Locals mLocals;
        };
        std::map<ESM::RefNum, ObjectLocals>& objectLocals() { return mObjectLocals; }

        /// Content objects its story enabled or disabled, plus what it placed, seen only by it
        std::map<ESM::RefNum, bool>& phase() { return mPhase; }
        const std::map<ESM::RefNum, bool>& phase() const { return mPhase; }

        /// Uniques are looted once per character
        std::set<ESM::RefId>& lootedUniques() { return mLootedUniques; }

        /// Where its Mark spell was cast, for Recall
        struct Mark
        {
            ESM::RefId mCell;
            ESM::Position mPosition;
        };
        std::optional<Mark>& mark() { return mMark; }

        /// Kills of quest NPCs that respawned for everyone else; its scripts still count them
        std::map<ESM::RefId, int>& deathCounts() { return mDeathCounts; }

        /// How many of each quest item it took its own copy of, by holder and item
        std::map<std::pair<ESM::RefNum, ESM::RefId>, int>& questCopies() { return mQuestCopies; }

        /// Unpaid crime ids, as of the last save
        std::set<int>& crimes() { return mCrimes; }
        ESM::StolenItems& stolenItems() { return mStolenItems; }

        /// Quests, diary and globals before a dialogue step, so the step can be undone
        struct Snapshot
        {
            struct Quest
            {
                int mIndex = -1; // -1 not started
                bool mFinished = false;
                std::size_t mEntries = 0;
            };
            std::map<ESM::RefId, Quest> mQuests;
            std::size_t mDiary = 0;
            std::map<ESM::RefId, ESM::Variant> mGlobals;
        };
        Snapshot snapshot() const;

        /// Old quest and global values, and the range of diary entries added
        struct Undo
        {
            std::map<ESM::RefId, Snapshot::Quest> mQuests;
            std::size_t mDiaryFrom = 0;
            std::size_t mDiaryTo = 0;
            std::map<ESM::RefId, ESM::Variant> mGlobals;
            bool empty() const { return mQuests.empty() && mDiaryFrom == mDiaryTo && mGlobals.empty(); }
        };
        Undo changesSince(const Snapshot& before) const;

        /// Later changes to other quests and globals stay
        void undo(const Undo& undo);

        /// Content objects its story moved instantly, mapped to its own copy; the original stays
        std::map<ESM::RefNum, ESM::RefNum>& copies() { return mCopies; }
        const std::map<ESM::RefNum, ESM::RefNum>& copies() const { return mCopies; }

        /// How an actor stands with this character: its disposition, and a merchant's gold for it
        struct Acquaintance
        {
            int mDisposition = 0; // base, as NpcStats keeps it
            int mCrimeDisposition = 0;
            int mCrimeId = -1;
            int mGold = 0;
            MWWorld::TimeStamp mRestocked;
            int mFight = 0; // base, as taunts and intimidation move it; getFightTerm reads it per target
        };
        std::map<ESM::RefNum, Acquaintance>& acquaintances() { return mAcquaintances; }

        /// The actor's disposition towards this character's body and its Fight against it, for getFightTerm
        void relation(const MWWorld::Ptr& actor, const MWWorld::Ptr& body, int& disposition, int& fight);

        /// True if the actor witnessed a crime of this character's that is paid now; it no longer holds it
        bool forgiven(const MWWorld::Ptr& actor);

        /// Per-character MWWorld::RefData activation flags. Not saved, as vanilla doesn't.
        std::map<ESM::RefNum, unsigned int>& activationStates() { return mActivationStates; }

        /// Content locks its story changed; the rest have the world's
        using Lock = MWScript::PhaseHook::Lock;
        std::map<ESM::RefNum, Lock>& locks() { return mLocks; }
        const std::map<ESM::RefNum, Lock>& locks() const { return mLocks; }

    private:
        MWDialogue::Journal mJournal;
        MWDialogue::DialogueManager mDialogue;
        MWWorld::Globals mGlobals;
        MWScript::GlobalScripts mScripts;
        std::map<ESM::RefNum, ObjectLocals> mObjectLocals;
        std::map<ESM::RefNum, Acquaintance> mAcquaintances;
        std::map<ESM::RefNum, bool> mPhase;
        std::map<ESM::RefNum, Lock> mLocks;
        std::set<ESM::RefId> mLootedUniques;
        std::optional<Mark> mMark;
        Chargen mChargen;
        ESM::RefId mBirthsign;
        std::map<ESM::RefNum, unsigned int> mActivationStates;
        std::map<ESM::RefNum, ESM::RefNum> mCopies;
        std::map<std::pair<ESM::RefNum, ESM::RefId>, int> mQuestCopies;
        std::map<ESM::RefId, int> mDeathCounts;
        std::set<int> mCrimes;
        ESM::StolenItems mStolenItems;
        bool mRead = false;
    };

    /// How actors stand with a character, swapped in while it lives outside a story scope (a crime's witnesses react)
    class ActorSwap
    {
    public:
        explicit ActorSwap(Story& story)
            : mStory(story)
        {
        }
        ~ActorSwap();
        ActorSwap(const ActorSwap&) = delete;
        ActorSwap& operator=(const ActorSwap&) = delete;

        void use(const MWWorld::Ptr& actor);

    private:
        Story& mStory;
        std::vector<std::pair<ESM::RefNum, Story::Acquaintance>> mWorld;
    };

    /// Swaps the character's story into the engine while it lives, so scripts and dialogue act
    /// for it. Object locals are swapped in as they're touched.
    class StoryScope
    {
    public:
        StoryScope(MWBase::Environment& environment, Story& story, const MWWorld::Ptr& body);
        ~StoryScope();

        StoryScope(const StoryScope&) = delete;
        StoryScope& operator=(const StoryScope&) = delete;

        /// Copied from the world's on first meeting. Scripts reaching objects by name do this.
        void useLocals(const MWWorld::Ptr& object);

        /// The actor's disposition towards this character and its gold for it, from the world's on first meeting
        void useActor(const MWWorld::Ptr& actor);

        /// The story's own copy of a content object, made now if it has none
        MWWorld::Ptr own(const MWWorld::Ptr& object) { return mPhase.own(object); }

    private:
        // Enable, Disable, Lock and Unlock on content objects go to the story
        class Phase final : public MWScript::PhaseHook
        {
        public:
            explicit Phase(Story& story)
                : mStory(story)
            {
            }
            bool setEnabled(const MWWorld::Ptr& object, bool enabled) override;
            int isEnabled(const MWWorld::Ptr& object) const override;
            bool setLock(const MWWorld::Ptr& object, const Lock& lock) override;
            bool getLock(const MWWorld::Ptr& object, Lock& lock) const override;
            MWWorld::Ptr own(const MWWorld::Ptr& object) override;
            MWWorld::Ptr resolve(const MWWorld::Ptr& object) const override;

            StoryScope* mScope = nullptr; // an actor a script names stands with this character

        private:
            Story& mStory;
        };

        MWBase::Environment& mEnvironment;
        Story& mStory;
        Phase mPhase;
        MWBase::Journal* mJournal;
        MWBase::DialogueManager* mDialogue;
        std::vector<ESM::RefNum> mSwapped;
        std::vector<std::pair<ESM::RefNum, Story::Acquaintance>> mActors; // with the world's, to put back
        ESM::RefNum mLastGenerated; // Objects made after this while the story runs are its own
    };
}

#endif
