#include "story.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

#include <components/debug/debuglog.hpp>
#include <components/misc/strings/algorithm.hpp>
#include <components/esm/defs.hpp>
#include <components/esm/fourcc.hpp>
#include <components/esm3/esmreader.hpp>
#include <components/esm3/esmwriter.hpp>
#include <components/esm3/journalentry.hpp>
#include <components/esm3/loadcont.hpp>
#include <components/esm3/loadglob.hpp>
#include <components/esm3/queststate.hpp>
#include <components/esm3/loadscpt.hpp>
#include <components/esm3/locals.hpp>
#include <components/loadinglistener/loadinglistener.hpp>

#include "../openmw/mwbase/mechanicsmanager.hpp"
#include "../openmw/mwbase/environment.hpp"
#include "../openmw/mwbase/scriptmanager.hpp"
#include "../openmw/mwbase/world.hpp"
#include "../openmw/mwmechanics/actorutil.hpp"
#include "../openmw/mwmechanics/npcstats.hpp"
#include "../openmw/mwscript/interpretercontext.hpp"
#include "../openmw/mwworld/cellstore.hpp"
#include "../openmw/mwworld/class.hpp"
#include "../openmw/mwworld/containerstore.hpp"
#include "../openmw/mwworld/esmstore.hpp"
#include "../openmw/mwworld/player.hpp"
#include "../openmw/mwworld/worldmodel.hpp"

#include "savefile.hpp"

namespace OMWServer
{
    namespace
    {
        // Shared by every story, never one character's
        constexpr std::array<MWWorld::GlobalVariableName, 6> calendar{ MWWorld::Globals::sGameHour,
            MWWorld::Globals::sDaysPassed, MWWorld::Globals::sDay, MWWorld::Globals::sMonth, MWWorld::Globals::sYear,
            MWWorld::Globals::sTimeScale };

        // RefNum, script, then the locals as vanilla saves an object's
        constexpr std::uint32_t recordObjectLocals = ESM::fourCC("MPLC");

        // RefNum and enabled
        constexpr std::uint32_t recordPhase = ESM::fourCC("MPPH");

        // RefNum, level and locked
        constexpr std::uint32_t recordLock = ESM::fourCC("MPLK");

        constexpr std::uint32_t recordLootedUnique = ESM::fourCC("MPLU");

        // Holder, item and count
        constexpr std::uint32_t recordQuestCopy = ESM::fourCC("MPQC");

        // Original and the character's copy
        constexpr std::uint32_t recordObjectCopy = ESM::fourCC("MPOC");
        // Actor and count
        constexpr std::uint32_t recordDeathCount = ESM::fourCC("MPDC");
        constexpr std::uint32_t recordCrimes = ESM::fourCC("MPCR");
        // As vanilla saves the player's
        constexpr std::uint32_t recordStolenItems = ESM::fourCC("MPST");
        // Actor, disposition, crime disposition and id, gold, restock time
        constexpr std::uint32_t recordAcquaintance = ESM::fourCC("MPAQ");
        // Cell and position of its Mark
        constexpr std::uint32_t recordMark = ESM::fourCC("MPMK");
        // The birthsign chosen in character creation
        constexpr std::uint32_t recordBirthsign = ESM::fourCC("MPBS");

        Story::Acquaintance acquaintanceOf(const MWWorld::Ptr& actor)
        {
            Story::Acquaintance values;
            const MWMechanics::CreatureStats& stats = actor.getClass().getCreatureStats(actor);
            values.mGold = stats.getGoldPool();
            values.mRestocked = stats.getLastRestockTime();
            values.mFight = stats.getAiSetting(MWMechanics::AiSetting::Fight).getBase();
            if (actor.getClass().isNpc())
            {
                const MWMechanics::NpcStats& npc = actor.getClass().getNpcStats(actor);
                values.mDisposition = npc.getBaseDisposition();
                values.mCrimeDisposition = npc.getCrimeDispositionModifier();
                values.mCrimeId = npc.getCrimeId();
            }
            return values;
        }

        // Actors swapped in by a scope or a swap now; one swap at a time each
        std::set<ESM::RefNum> sSwappedActors;

        std::function<std::optional<bool>(const ESM::RefNum&)> sBaseline;

        // A crime this character has paid for no longer weighs with its witness (Actors::update's reset)
        void freshen(const MWWorld::Ptr& actor, Story::Acquaintance& values)
        {
            if (values.mCrimeId == -1
                || !MWBase::Environment::get().getWorld()->getPlayer().isCrimePaid(values.mCrimeId))
                return;
            values.mCrimeDisposition = 0;
            values.mCrimeId = -1;
            values.mFight = actor.getClass().getBaseFightRating(actor);
        }

        void setAcquaintance(const MWWorld::Ptr& actor, const Story::Acquaintance& values)
        {
            MWMechanics::CreatureStats& stats = actor.getClass().getCreatureStats(actor);
            stats.setGoldPool(values.mGold);
            stats.setLastRestockTime(values.mRestocked);
            stats.setAiSetting(MWMechanics::AiSetting::Fight, values.mFight);
            if (actor.getClass().isNpc())
            {
                MWMechanics::NpcStats& npc = actor.getClass().getNpcStats(actor);
                npc.setBaseDisposition(values.mDisposition);
                npc.setCrimeDispositionModifier(values.mCrimeDisposition);
                npc.setCrimeId(values.mCrimeId);
            }
        }

        // A nested scope would restore the wrong state
        bool sInScope = false;
    }

    Story::Story(const Compiler::Extensions& extensions, Translation::Storage& translations)
        : mDialogue(extensions, translations)
        , mScripts(*MWBase::Environment::get().getESMStore())
    {
        mGlobals.fill(*MWBase::Environment::get().getESMStore());
    }

    void Story::begin(bool chargen)
    {
        // As a vanilla new game: Main starts CharGen, Startup and VampireCheck when CharGenState is 1
        mGlobals[MWWorld::Globals::sCharGenState].setInteger(chargen ? 1 : -1);
        mScripts.addStartup();
        if (chargen)
            return;
        // What Main starts on a new game besides CharGen: Startup disables who waits for a quest (Tarhiel, the
        // Dreamers), each in this character's world
        for (const char* script : { "Startup", "VampireCheck" })
            if (MWBase::Environment::get().getESMStore()->get<ESM::Script>().search(ESM::RefId::stringRefId(script)))
                mScripts.addScript(ESM::RefId::stringRefId(script));
    }

    bool Story::inChargen() const
    {
        return mGlobals[MWWorld::Globals::sCharGenState].getInteger() != -1;
    }

    void Story::write(ESM::ESMWriter& writer) const
    {
        Loading::Listener progress;
        mJournal.write(writer, progress);
        mDialogue.write(writer, progress);
        mGlobals.write(writer, progress);
        mScripts.write(writer, progress);
        for (const auto& [refNum, object] : mObjectLocals)
        {
            ESM::Locals locals;
            if (!object.mLocals.write(locals, object.mScript))
                continue;
            writer.startRecord(recordObjectLocals);
            writer.writeFormId(refNum, true, "FRMR");
            writer.writeHNRefId("SCRI", object.mScript);
            locals.save(writer);
            writer.endRecord(recordObjectLocals);
        }
        for (const auto& [refNum, enabled] : mPhase)
        {
            writer.startRecord(recordPhase);
            writer.writeFormId(refNum, true, "FRMR");
            writer.writeHNT("ENAB", static_cast<std::int32_t>(enabled ? 1 : 0));
            writer.endRecord(recordPhase);
        }
        for (const auto& [refNum, lock] : mLocks)
        {
            writer.startRecord(recordLock);
            writer.writeFormId(refNum, true, "FRMR");
            writer.writeHNT("LEVL", static_cast<std::int32_t>(lock.mLevel));
            writer.writeHNT("LOCK", static_cast<std::int32_t>(lock.mLocked ? 1 : 0));
            writer.endRecord(recordLock);
        }
        if (!mBirthsign.empty())
        {
            writer.startRecord(recordBirthsign);
            writer.writeHNRefId("NAME", mBirthsign);
            writer.endRecord(recordBirthsign);
        }
        if (mMark)
        {
            writer.startRecord(recordMark);
            writer.writeHNRefId("CELL", mMark->mCell);
            writer.writeNamedComposite("POS_", mMark->mPosition);
            writer.endRecord(recordMark);
        }
        for (const ESM::RefId& item : mLootedUniques)
        {
            writer.startRecord(recordLootedUnique);
            writer.writeHNRefId("NAME", item);
            writer.endRecord(recordLootedUnique);
        }
        for (const auto& [original, copy] : mCopies)
        {
            writer.startRecord(recordObjectCopy);
            writer.writeFormId(original, true, "FRMR");
            writer.writeFormId(copy, true, "COPY");
            writer.endRecord(recordObjectCopy);
        }
        for (const auto& [where, count] : mQuestCopies)
        {
            if (count <= 0)
                continue;
            writer.startRecord(recordQuestCopy);
            writer.writeFormId(where.first, true, "FRMR");
            writer.writeHNRefId("NAME", where.second);
            writer.writeHNT("COUN", static_cast<std::int32_t>(count));
            writer.endRecord(recordQuestCopy);
        }
        for (const auto& [actor, count] : mDeathCounts)
        {
            if (count <= 0)
                continue;
            writer.startRecord(recordDeathCount);
            writer.writeHNRefId("NAME", actor);
            writer.writeHNT("COUN", static_cast<std::int32_t>(count));
            writer.endRecord(recordDeathCount);
        }
        if (!mCrimes.empty())
        {
            writer.startRecord(recordCrimes);
            for (const int id : mCrimes)
                writer.writeHNT("CRID", static_cast<std::int32_t>(id));
            writer.endRecord(recordCrimes);
        }
        if (!mStolenItems.mStolenItems.empty())
        {
            writer.startRecord(recordStolenItems);
            mStolenItems.write(writer);
            writer.endRecord(recordStolenItems);
        }
        for (const auto& [refNum, actor] : mAcquaintances)
        {
            writer.startRecord(recordAcquaintance);
            writer.writeFormId(refNum, true, "FRMR");
            writer.writeHNT("DISP", static_cast<std::int32_t>(actor.mDisposition));
            writer.writeHNT("CRDI", static_cast<std::int32_t>(actor.mCrimeDisposition));
            writer.writeHNT("CRID", static_cast<std::int32_t>(actor.mCrimeId));
            writer.writeHNT("GOLD", static_cast<std::int32_t>(actor.mGold));
            writer.writeHNT("RSHR", actor.mRestocked.getHour());
            writer.writeHNT("RSDY", static_cast<std::int32_t>(actor.mRestocked.getDay()));
            writer.writeHNT("FGHT", static_cast<std::int32_t>(actor.mFight));
            writer.endRecord(recordAcquaintance);
        }
    }

    bool Story::readRecord(ESM::ESMReader& reader, std::uint32_t type)
    {
        switch (type)
        {
            case ESM::REC_JOUR:
            case ESM::REC_QUES:
                mJournal.readRecord(reader, type);
                break;
            case ESM::REC_DIAS:
                mDialogue.readRecord(reader, type);
                break;
            case recordObjectLocals:
            {
                ESM::RefNum refNum = reader.getFormId(true, "FRMR");
                const ESM::RefId script = reader.getHNRefId("SCRI");
                ESM::Locals locals;
                locals.load(reader);
                // Drop locals whose content file or script is gone
                if (!reader.applyContentFileMapping(refNum)
                    || MWBase::Environment::get().getESMStore()->get<ESM::Script>().search(script) == nullptr)
                    break;
                ObjectLocals& object = mObjectLocals[refNum];
                object.mScript = script;
                object.mLocals.read(locals, script);
                break;
            }
            case recordPhase:
            {
                ESM::RefNum refNum = reader.getFormId(true, "FRMR");
                std::int32_t enabled = 1;
                reader.getHNT(enabled, "ENAB");
                if (reader.applyContentFileMapping(refNum))
                    mPhase[refNum] = enabled != 0;
                break;
            }
            case recordLock:
            {
                ESM::RefNum refNum = reader.getFormId(true, "FRMR");
                std::int32_t level = 0;
                std::int32_t locked = 0;
                reader.getHNT(level, "LEVL");
                reader.getHNT(locked, "LOCK");
                if (reader.applyContentFileMapping(refNum))
                    mLocks[refNum] = Lock{ level, locked != 0 };
                break;
            }
            case recordObjectCopy:
            {
                ESM::RefNum original = reader.getFormId(true, "FRMR");
                ESM::RefNum copy = reader.getFormId(true, "COPY");
                if (reader.applyContentFileMapping(original) && reader.applyContentFileMapping(copy))
                    mCopies[original] = copy;
                break;
            }
            case recordLootedUnique:
                mLootedUniques.insert(reader.getHNRefId("NAME"));
                break;
            case recordBirthsign:
                mBirthsign = reader.getHNRefId("NAME");
                break;
            case recordMark:
            {
                Mark mark;
                mark.mCell = reader.getHNRefId("CELL");
                reader.getOptionalComposite("POS_", mark.mPosition);
                mMark = mark;
                break;
            }
            case recordDeathCount:
            {
                const ESM::RefId actor = reader.getHNRefId("NAME");
                std::int32_t count = 0;
                reader.getHNT(count, "COUN");
                mDeathCounts[actor] = count;
                break;
            }
            case recordCrimes:
                while (reader.isNextSub("CRID"))
                {
                    std::int32_t id = 0;
                    reader.getHT(id);
                    mCrimes.insert(id);
                }
                break;
            case recordStolenItems:
                mStolenItems.load(reader);
                break;
            case recordAcquaintance:
            {
                ESM::RefNum refNum = reader.getFormId(true, "FRMR");
                std::int32_t disposition = 0;
                std::int32_t crimeDisposition = 0;
                std::int32_t crimeId = -1;
                std::int32_t gold = 0;
                float hour = 0;
                std::int32_t day = 0;
                reader.getHNT(disposition, "DISP");
                reader.getHNT(crimeDisposition, "CRDI");
                reader.getHNT(crimeId, "CRID");
                reader.getHNT(gold, "GOLD");
                std::int32_t fight = 0;
                reader.getHNT(hour, "RSHR");
                reader.getHNT(day, "RSDY");
                reader.getHNT(fight, "FGHT");
                if (reader.applyContentFileMapping(refNum))
                    mAcquaintances[refNum] = Acquaintance{ disposition, crimeDisposition, crimeId, gold,
                        MWWorld::TimeStamp(hour, day), fight };
                break;
            }
            case recordQuestCopy:
            {
                ESM::RefNum refNum = reader.getFormId(true, "FRMR");
                const ESM::RefId item = reader.getHNRefId("NAME");
                std::int32_t count = 0;
                reader.getHNT(count, "COUN");
                if (reader.applyContentFileMapping(refNum))
                    mQuestCopies[{ refNum, item }] = count;
                break;
            }
            default:
                if (!mGlobals.readRecord(reader, type) && !mScripts.readRecord(reader, type))
                    return false;
        }
        mRead = true;
        return true;
    }

    namespace
    {
        const std::vector<std::string>& contentFiles()
        {
            return MWBase::Environment::get().getWorld()->getContentFiles();
        }

        std::map<ESM::RefId, ESM::Variant> valuesOf(const MWWorld::Globals& globals)
        {
            SaveWriter written(contentFiles());
            Loading::Listener progress;
            globals.write(written.writer(), progress);
            const std::vector<std::byte> data = written.finish();
            SaveReader read(data, contentFiles());
            ESM::ESMReader& reader = read.reader();
            std::map<ESM::RefId, ESM::Variant> values;
            while (reader.hasMoreRecs())
            {
                const ESM::NAME name = reader.getRecName();
                reader.getRecHeader();
                if (name.toInt() != ESM::REC_GLOB)
                {
                    reader.skipRecord();
                    continue;
                }
                ESM::Global global;
                bool deleted = false;
                global.load(reader, deleted);
                values[global.mId] = global.mValue;
            }
            return values;
        }
    }

    Story::Snapshot Story::snapshot() const
    {
        Snapshot snapshot;
        for (const auto& [id, quest] : mJournal.getQuests())
            snapshot.mQuests[id] = Snapshot::Quest{ quest.getIndex(), quest.isFinished(),
                static_cast<std::size_t>(std::distance(quest.begin(), quest.end())) };
        snapshot.mDiary = mJournal.getEntries().size();
        snapshot.mGlobals = valuesOf(mGlobals);
        return snapshot;
    }

    Story::Undo Story::changesSince(const Snapshot& before) const
    {
        Undo undo;
        for (const auto& [id, quest] : mJournal.getQuests())
        {
            const auto was = before.mQuests.find(id);
            const Snapshot::Quest old = was == before.mQuests.end() ? Snapshot::Quest{} : was->second;
            const std::size_t entries = static_cast<std::size_t>(std::distance(quest.begin(), quest.end()));
            if (old.mIndex != quest.getIndex() || old.mFinished != quest.isFinished() || old.mEntries != entries)
                undo.mQuests[id] = old;
        }
        undo.mDiaryFrom = before.mDiary;
        undo.mDiaryTo = mJournal.getEntries().size();
        for (const auto& [id, value] : valuesOf(mGlobals))
        {
            // Time that passed stays passed
            if (std::any_of(calendar.begin(), calendar.end(), [&](const MWWorld::GlobalVariableName name) {
                    return Misc::StringUtils::ciEqual(name.getValue(), id.getRefIdString());
                }))
                continue;
            const auto was = before.mGlobals.find(id);
            if (was != before.mGlobals.end() && !(was->second == value))
                undo.mGlobals[id] = was->second;
        }
        return undo;
    }

    void Story::undo(const Undo& undo)
    {
        // Round-trip the journal through save records, dropping what was added
        SaveWriter written(contentFiles());
        Loading::Listener progress;
        mJournal.write(written.writer(), progress);
        const std::vector<std::byte> data = written.finish();
        SaveReader read(data, contentFiles());
        ESM::ESMReader& reader = read.reader();
        SaveWriter kept(contentFiles());
        std::size_t diary = 0;
        std::map<ESM::RefId, std::size_t> questEntries;
        while (reader.hasMoreRecs())
        {
            const ESM::NAME name = reader.getRecName();
            reader.getRecHeader();
            if (name.toInt() == ESM::REC_QUES)
            {
                ESM::QuestState state;
                state.load(reader);
                if (const auto old = undo.mQuests.find(state.mTopic); old != undo.mQuests.end())
                {
                    if (old->second.mIndex < 0)
                        continue; // Not started before
                    state.mState = old->second.mIndex;
                    state.mFinished = old->second.mFinished ? 1 : 0;
                }
                kept.writer().startRecord(ESM::REC_QUES);
                state.save(kept.writer());
                kept.writer().endRecord(ESM::REC_QUES);
            }
            else if (name.toInt() == ESM::REC_JOUR)
            {
                ESM::JournalEntry entry;
                entry.load(reader);
                if (entry.mType == ESM::JournalEntry::Type_Journal)
                {
                    const std::size_t at = diary++;
                    if (at >= undo.mDiaryFrom && at < undo.mDiaryTo)
                        continue;
                }
                else if (entry.mType == ESM::JournalEntry::Type_Quest)
                {
                    const std::size_t at = questEntries[entry.mTopic]++;
                    const auto old = undo.mQuests.find(entry.mTopic);
                    if (old != undo.mQuests.end() && at >= old->second.mEntries)
                        continue;
                }
                kept.writer().startRecord(ESM::REC_JOUR);
                entry.save(kept.writer());
                kept.writer().endRecord(ESM::REC_JOUR);
            }
            else
                reader.skipRecord();
        }
        const std::vector<std::byte> keptData = kept.finish();
        mJournal.clear();
        SaveReader again(keptData, contentFiles());
        ESM::ESMReader& rereader = again.reader();
        while (rereader.hasMoreRecs())
        {
            const ESM::NAME name = rereader.getRecName();
            rereader.getRecHeader();
            mJournal.readRecord(rereader, name.toInt());
        }
        for (const auto& [id, value] : undo.mGlobals)
            mGlobals[MWWorld::GlobalVariableName(id.getRefIdString())] = value;
    }

    StoryScope::StoryScope(MWBase::Environment& environment, Story& story, const MWWorld::Ptr& body)
        : mEnvironment(environment)
        , mStory(story)
        , mPhase(story)
        , mJournal(environment.getJournal())
        , mDialogue(environment.getDialogueManager())
    {
        if (sInScope)
            throw std::logic_error("one story at a time");
        sInScope = true;
        MWBase::World& world = *mEnvironment.getWorld();
        for (const MWWorld::GlobalVariableName name : calendar)
        {
            if (world.getGlobalVariableType(name) == 'f')
                story.globals()[name].setFloat(world.getGlobalFloat(name));
            else
                story.globals()[name].setInteger(world.getGlobalInt(name));
        }
        world.setGlobalVariablesOverride(&story.globals());
        mEnvironment.getScriptManager()->setGlobalScriptsOverride(&story.scripts());
        mEnvironment.setJournal(story.journal());
        mEnvironment.setDialogueManager(story.dialogue());
        MWMechanics::setPlayerContext(body);
        // Count this character's kills of respawned actors again while it runs
        MWBase::MechanicsManager& mechanics = *mEnvironment.getMechanicsManager();
        for (const auto& [actor, count] : story.deathCounts())
            mechanics.setDeathCount(actor, mechanics.countDeaths(actor) + count);
        mLastGenerated = mEnvironment.getWorldModel()->getLastGeneratedRefNum();
        MWScript::setMemberLocalsHook([this](const MWWorld::Ptr& object) { useLocals(object); });
        mPhase.mScope = this;
        MWScript::setPhaseHook(&mPhase);
    }

    bool StoryScope::Phase::setEnabled(const MWWorld::Ptr& object, bool enabled)
    {
        // Only content objects and what this story placed; the rest stay the world's
        if (object.isEmpty() || !object.isInCell())
            return false;
        const ESM::RefNum refNum = object.getCellRef().getRefNum();
        if (!refNum.hasContentFile() && !mStory.phase().contains(refNum))
            return false;
        // An actor appearing for this character is its own: it lives, dies and is looted in this story alone
        if (enabled && refNum.hasContentFile() && object.getClass().isActor() && isEnabled(object) != 1
            && (isEnabled(object) == 0 || !object.getRefData().isEnabled()))
        {
            const MWWorld::Ptr copy = own(object);
            if (copy != object)
            {
                MWBase::Environment::get().getWorld()->enable(copy);
                mStory.phase()[copy.getCellRef().getRefNum()] = true;
                return true;
            }
        }
        mStory.phase()[refNum] = enabled;
        return true;
    }

    int StoryScope::Phase::isEnabled(const MWWorld::Ptr& object) const
    {
        if (object.isEmpty())
            return -1;
        const auto found = mStory.phase().find(object.getCellRef().getRefNum());
        return found == mStory.phase().end() ? -1 : (found->second ? 1 : 0);
    }

    bool StoryScope::Phase::setLock(const MWWorld::Ptr& object, const Lock& lock)
    {
        // Content objects only
        if (object.isEmpty() || !object.isInCell() || !object.getCellRef().getRefNum().hasContentFile())
            return false;
        mStory.locks()[object.getCellRef().getRefNum()] = lock;
        return true;
    }

    bool StoryScope::Phase::getLock(const MWWorld::Ptr& object, Lock& lock) const
    {
        if (object.isEmpty())
            return false;
        const auto found = mStory.locks().find(object.getCellRef().getRefNum());
        if (found == mStory.locks().end())
            return false;
        lock = found->second;
        return true;
    }

    void Story::setBaseline(std::function<std::optional<bool>(const ESM::RefNum&)> baseline)
    {
        sBaseline = std::move(baseline);
    }

    MWWorld::Ptr StoryScope::Phase::own(const MWWorld::Ptr& object)
    {
        // Content objects only, never a player; what a story placed is its own already
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        if (object.isEmpty() || !object.isInCell() || object.mRef->isDeleted()
            || !object.getCellRef().getRefNum().hasContentFile() || object == world.getPlayerPtr()
            || world.isRemotePlayer(object))
            return object;
        const ESM::RefNum original = object.getCellRef().getRefNum();
        if (const auto known = mStory.copies().find(original); known != mStory.copies().end())
        {
            const MWWorld::Ptr copy = MWBase::Environment::get().getWorldModel()->getPtr(known->second);
            if (!copy.isEmpty() && !copy.mRef->isDeleted())
                return copy;
        }
        // The original leaves this character's phase and stays for everyone else. A copy of a reference in the
        // scene would share its scene node (and be skipped as already there), so the original steps out meanwhile
        const bool inScene = object.getRefData().isEnabled() && object.getRefData().getBaseNode() != nullptr;
        if (inScene)
            world.disable(object);
        const MWWorld::Ptr copy = world.placeObject(object, object.getCell(), object.getRefData().getPosition());
        if (inScene)
            world.enable(object);
        // Seen as this character sees the original, which another's copy may have taken out of the world
        bool seen = object.getRefData().isEnabled();
        if (const auto phased = mStory.phase().find(original); phased != mStory.phase().end())
            seen = phased->second;
        else if (const std::optional<bool> baseline = sBaseline ? sBaseline(original) : std::nullopt)
            seen = *baseline;
        if (seen)
            world.enable(copy);
        else
            world.disable(copy);
        // placeObject briefly registered the copy under the original's number
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        worldModel.registerPtr(object);
        worldModel.registerPtr(copy);
        // Its things were copied with the original's numbers; taking one would hide the original's
        if (object.getClass().isActor() || object.getType() == ESM::Container::sRecordId)
        {
            // A script adding to a container never resolved changes its record, and so every copy
            if (!object.getClass().isActor())
                copy.getClass().getContainerStore(copy).resolve();
            for (const MWWorld::Ptr& item : copy.getClass().getContainerStore(copy))
            {
                item.getCellRef().unsetRefNum();
                worldModel.registerPtr(item);
            }
            for (const MWWorld::Ptr& item : object.getClass().getContainerStore(object))
                worldModel.registerPtr(item);
        }
        const ESM::RefNum copyRefNum = copy.getCellRef().getRefNum();
        mStory.copies()[original] = copyRefNum;
        mStory.phase()[original] = false;
        mStory.phase()[copyRefNum] = seen;
        Log(Debug::Info) << "Story: its own " << object.getCellRef().getRefId() << " (" << copyRefNum.mIndex << ":"
                         << copyRefNum.mContentFile << ") at z " << copy.getRefData().getPosition().pos[2];
        return copy;
    }

    MWWorld::Ptr StoryScope::Phase::resolve(const MWWorld::Ptr& object) const
    {
        MWWorld::Ptr resolved = object;
        if (const auto known = mStory.copies().find(object.getCellRef().getRefNum()); known != mStory.copies().end())
        {
            const MWWorld::Ptr copy = MWBase::Environment::get().getWorldModel()->getPtr(known->second);
            if (!copy.isEmpty() && !copy.mRef->isDeleted())
                resolved = copy;
        }
        if (mScope != nullptr)
            mScope->useActor(resolved);
        return resolved;
    }

    void Story::relation(const MWWorld::Ptr& actor, const MWWorld::Ptr& body, int& disposition, int& fight)
    {
        if (sSwappedActors.contains(actor.getCellRef().getRefNum()))
            return; // a story's own already
        const auto known = mAcquaintances.find(actor.getCellRef().getRefNum());
        if (known != mAcquaintances.end())
            freshen(actor, known->second);
        const Story::Acquaintance world = acquaintanceOf(actor);
        // Its Fight against this character, with the world's modifiers (Frenzy, Calm) kept
        if (known != mAcquaintances.end())
            fight += known->second.mFight - world.mFight;
        if (!actor.getClass().isNpc())
            return;
        // Its disposition as getDerivedDisposition reckons it for this character (race, personality, bounty)
        if (known != mAcquaintances.end())
            setAcquaintance(actor, known->second);
        {
            const MWMechanics::RemotePlayerScope character(body);
            disposition = MWBase::Environment::get().getMechanicsManager()->getDerivedDisposition(actor);
        }
        if (known != mAcquaintances.end())
            setAcquaintance(actor, world);
    }

    bool Story::forgiven(const MWWorld::Ptr& actor)
    {
        if (sSwappedActors.contains(actor.getCellRef().getRefNum()))
            return false; // a story's own now
        const auto known = mAcquaintances.find(actor.getCellRef().getRefNum());
        if (known == mAcquaintances.end() || known->second.mCrimeId == -1)
            return false;
        freshen(actor, known->second);
        return known->second.mCrimeId == -1;
    }

    namespace
    {
        void swapIn(Story& story, const MWWorld::Ptr& actor,
            std::vector<std::pair<ESM::RefNum, Story::Acquaintance>>& world)
        {
            if (actor.isEmpty() || !actor.getClass().isActor() || actor.mRef->isDeleted())
                return;
            const ESM::RefNum refNum = actor.getCellRef().getRefNum();
            if (!refNum.isSet() || MWBase::Environment::get().getWorld()->isRemotePlayer(actor)
                || !sSwappedActors.insert(refNum).second)
                return;
            const Story::Acquaintance values = acquaintanceOf(actor);
            const auto [own, first] = story.acquaintances().try_emplace(refNum, values);
            freshen(actor, own->second);
            setAcquaintance(actor, own->second);
            world.emplace_back(refNum, values);
        }

        void swapOut(Story& story, std::vector<std::pair<ESM::RefNum, Story::Acquaintance>>& world)
        {
            MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
            for (const auto& [refNum, values] : world)
            {
                sSwappedActors.erase(refNum);
                const MWWorld::Ptr actor = worldModel.getPtr(refNum);
                if (actor.isEmpty())
                    continue;
                story.acquaintances()[refNum] = acquaintanceOf(actor);
                setAcquaintance(actor, values);
            }
            world.clear();
        }
    }

    void ActorSwap::use(const MWWorld::Ptr& actor)
    {
        swapIn(mStory, actor, mWorld);
    }

    ActorSwap::~ActorSwap()
    {
        swapOut(mStory, mWorld);
    }

    void StoryScope::useActor(const MWWorld::Ptr& actor)
    {
        swapIn(mStory, actor, mActors);
    }

    void StoryScope::useLocals(const MWWorld::Ptr& object)
    {
        if (object.isEmpty() || object.mRef->isDeleted())
            return;
        const ESM::RefId& script = object.getClass().getScript(object);
        if (script.empty())
            return;
        const ESM::RefNum refNum = object.getCellRef().getRefNum();
        if (!refNum.isSet() || std::find(mSwapped.begin(), mSwapped.end(), refNum) != mSwapped.end())
            return;
        const ESM::Script* record = mEnvironment.getESMStore()->get<ESM::Script>().search(script);
        if (record == nullptr)
            return;
        object.getRefData().setLocals(*record); // The world's, if not yet made
        Story::ObjectLocals& copy = mStory.objectLocals()[refNum];
        if (copy.mScript != script)
        {
            // First meeting or the script changed: start from the world's
            copy.mScript = script;
            copy.mLocals = object.getRefData().getLocals();
        }
        std::swap(copy.mLocals, object.getRefData().getLocals());
        mSwapped.push_back(refNum);
    }

    StoryScope::~StoryScope()
    {
        MWScript::setPhaseHook(nullptr);
        MWScript::setMemberLocalsHook({});
        MWWorld::WorldModel& worldModel = *mEnvironment.getWorldModel();
        // What the story placed goes in its phase
        const ESM::RefNum lastGenerated = worldModel.getLastGeneratedRefNum();
        for (std::uint32_t index = mLastGenerated.mIndex + 1;
             index <= lastGenerated.mIndex && lastGenerated.mContentFile == mLastGenerated.mContentFile; ++index)
        {
            const ESM::RefNum refNum{ index, lastGenerated.mContentFile };
            const MWWorld::Ptr object = worldModel.getPtr(refNum);
            if (!object.isEmpty() && object.isInCell() && !object.mRef->isDeleted())
                mStory.phase().try_emplace(refNum, object.getRefData().isEnabled()); // a copy's is set already
        }
        // The story keeps how actors stand with it; the world's go back
        swapOut(mStory, mActors);
        // By RefNum, as a script may have moved the object
        for (const ESM::RefNum& refNum : mSwapped)
        {
            const MWWorld::Ptr object = worldModel.getPtr(refNum);
            const auto copy = mStory.objectLocals().find(refNum);
            if (!object.isEmpty() && copy != mStory.objectLocals().end())
                std::swap(copy->second.mLocals, object.getRefData().getLocals());
        }
        MWMechanics::setPlayerContext(MWWorld::Ptr());
        MWBase::MechanicsManager& mechanics = *mEnvironment.getMechanicsManager();
        for (const auto& [actor, count] : mStory.deathCounts())
            mechanics.setDeathCount(actor, std::max(0, mechanics.countDeaths(actor) - count));
        mEnvironment.setDialogueManager(*mDialogue);
        mEnvironment.setJournal(*mJournal);
        mEnvironment.getScriptManager()->setGlobalScriptsOverride(nullptr);
        mEnvironment.getWorld()->setGlobalVariablesOverride(nullptr);
        sInScope = false;
    }
}
