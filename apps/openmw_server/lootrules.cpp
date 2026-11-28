#include "lootrules.hpp"

#include <chrono>
#include <map>
#include <string>
#include <vector>

#include <components/debug/debuglog.hpp>
#include <components/esm/defs.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/loadalch.hpp>
#include <components/esm3/loadappa.hpp>
#include <components/esm3/loadarmo.hpp>
#include <components/esm3/loadbook.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadclot.hpp>
#include <components/esm3/loadcont.hpp>
#include <components/esm3/loadcrea.hpp>
#include <components/esm3/loaddial.hpp>
#include <components/esm3/loadinfo.hpp>
#include <components/esm3/loadingr.hpp>
#include <components/esm3/loadlevlist.hpp>
#include <components/esm3/loadligh.hpp>
#include <components/esm3/loadlock.hpp>
#include <components/esm3/loadmisc.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/esm3/loadprob.hpp>
#include <components/esm3/loadrepa.hpp>
#include <components/esm3/loadweap.hpp>
#include <components/esm3/loadscpt.hpp>
#include <components/esm3/readerscache.hpp>
#include <components/misc/strings/lower.hpp>

#include "../openmw/mwworld/esmstore.hpp"

namespace OMWServer
{
    namespace
    {
        template <class T>
        bool scripted(const MWWorld::ESMStore& store, const ESM::RefId& id)
        {
            const T* record = store.get<T>().search(id);
            return record != nullptr && !record->mScript.empty();
        }

        bool hasOwnScript(const MWWorld::ESMStore& store, const ESM::RefId& id)
        {
            switch (store.find(id))
            {
                case ESM::REC_ALCH:
                    return scripted<ESM::Potion>(store, id);
                case ESM::REC_APPA:
                    return scripted<ESM::Apparatus>(store, id);
                case ESM::REC_ARMO:
                    return scripted<ESM::Armor>(store, id);
                case ESM::REC_BOOK:
                    return scripted<ESM::Book>(store, id);
                case ESM::REC_CLOT:
                    return scripted<ESM::Clothing>(store, id);
                case ESM::REC_INGR:
                    return scripted<ESM::Ingredient>(store, id);
                case ESM::REC_LIGH:
                    return scripted<ESM::Light>(store, id);
                case ESM::REC_LOCK:
                    return scripted<ESM::Lockpick>(store, id);
                case ESM::REC_MISC:
                    return scripted<ESM::Miscellaneous>(store, id);
                case ESM::REC_PROB:
                    return scripted<ESM::Probe>(store, id);
                case ESM::REC_REPA:
                    return scripted<ESM::Repair>(store, id);
                case ESM::REC_WEAP:
                    return scripted<ESM::Weapon>(store, id);
                default:
                    return false;
            }
        }

        bool isItemRecord(const MWWorld::ESMStore& store, const ESM::RefId& id)
        {
            switch (store.find(id))
            {
                case ESM::REC_ALCH:
                case ESM::REC_APPA:
                case ESM::REC_ARMO:
                case ESM::REC_BOOK:
                case ESM::REC_CLOT:
                case ESM::REC_INGR:
                case ESM::REC_LOCK:
                case ESM::REC_MISC:
                case ESM::REC_PROB:
                case ESM::REC_REPA:
                case ESM::REC_WEAP:
                    return true;
                case ESM::REC_LIGH:
                {
                    const ESM::Light* light = store.get<ESM::Light>().search(id);
                    return light != nullptr && (light->mData.mFlags & ESM::Light::Carry) != 0;
                }
                default:
                    return false;
            }
        }

        // Names a script mentions: quoted strings and bare words, lower case
        void collectNames(std::string_view text, std::unordered_set<std::string>& names)
        {
            const std::string lower = Misc::StringUtils::lowerCase(text);
            std::size_t at = 0;
            while (at < lower.size())
            {
                const char c = lower[at];
                if (c == '"')
                {
                    const std::size_t end = lower.find('"', at + 1);
                    if (end == std::string::npos)
                        break;
                    names.insert(lower.substr(at + 1, end - at - 1));
                    at = end + 1;
                    continue;
                }
                const auto isNameChar = [](char ch) {
                    return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.'
                        || ch == '\'' || static_cast<unsigned char>(ch) >= 0x80;
                };
                if (!isNameChar(c))
                {
                    ++at;
                    continue;
                }
                std::size_t end = at;
                while (end < lower.size() && isNameChar(lower[end]))
                    ++end;
                // "->" is not part of a name
                std::string word = lower.substr(at, end - at);
                while (!word.empty() && word.back() == '-')
                    word.pop_back();
                names.insert(std::move(word));
                at = end;
            }
        }
    }

    void LootRules::classify(const MWWorld::ESMStore& store)
    {
        const auto started = std::chrono::steady_clock::now();
        mUnique.clear();
        mQuest.clear();
        mContentLocks.clear();
        mContentTraps.clear();
        mContentCounts.clear();
        mContentContainers.clear();
        mQuestActors.clear();
        mJournalScripts.clear();
        mDangerous.clear();

        // Every content reference by RefNum; a later file's deletion or replacement wins
        struct Placed
        {
            ESM::RefId mRecord;
            int mCount;
        };
        std::map<ESM::RefNum, Placed> placed;
        ESM::ReadersCache readers;
        const MWWorld::Store<ESM::Cell>& cells = store.get<ESM::Cell>();
        for (std::size_t i = 0; i < cells.getSize(); ++i)
        {
            const ESM::Cell& cell = *cells.at(i);
            for (std::size_t context = 0; context < cell.mContextList.size(); ++context)
            {
                try
                {
                    const ESM::ReadersCache::BusyItem reader
                        = readers.get(static_cast<std::size_t>(cell.mContextList[context].index));
                    cell.restore(*reader, static_cast<int>(context));
                    ESM::CellRef ref;
                    ESM::MovedCellRef movedRef;
                    bool deleted = false;
                    bool moved = false;
                    while (ESM::Cell::getNextRef(*reader, ref, deleted, movedRef, moved))
                    {
                        if (moved)
                            continue; // read where it was placed
                        if (deleted)
                        {
                            placed.erase(ref.mRefNum);
                            mContentLocks.erase(ref.mRefNum);
                            mContentTraps.erase(ref.mRefNum);
                            continue;
                        }
                        placed[ref.mRefNum] = Placed{ ref.mRefID, std::max(1, ref.mCount) };
                        if (isHostile(store, ref.mRefID))
                            mDangerous.insert(cell.mId);
                        if (ref.mLockLevel != 0 || ref.mIsLocked)
                            mContentLocks[ref.mRefNum] = { ref.mLockLevel, ref.mIsLocked };
                        else
                            mContentLocks.erase(ref.mRefNum);
                        if (!ref.mTrap.empty())
                            mContentTraps[ref.mRefNum] = ref.mTrap;
                        else
                            mContentTraps.erase(ref.mRefNum);
                    }
                }
                catch (const std::exception& e)
                {
                    Log(Debug::Warning) << "Loot: cannot read the references of " << cell.getDescription() << ": "
                                        << e.what();
                }
            }
        }

        // Sources of each item: its placements, and each placement of a holder
        std::unordered_map<ESM::RefId, std::vector<ESM::RefNum>> placements; // of every record
        for (const auto& [refNum, ref] : placed)
            placements[ref.mRecord].push_back(refNum);
        std::unordered_map<ESM::RefId, int> sources;
        std::unordered_map<ESM::RefId, Source> lastSource;
        for (const auto& [refNum, ref] : placed)
        {
            if (store.get<ESM::Container>().search(ref.mRecord) != nullptr)
                mContentContainers.insert(refNum);
            if (!isItemRecord(store, ref.mRecord))
                continue;
            mContentCounts[refNum] = ref.mCount;
            ++sources[ref.mRecord];
            lastSource[ref.mRecord] = Source{ refNum, ref.mCount, false };
        }
        const auto addInventory = [&](const ESM::RefId& holder, const ESM::InventoryList& inventory) {
            const auto holderPlacements = placements.find(holder);
            if (holderPlacements == placements.end())
                return; // never placed by the content
            for (const ESM::ContItem& item : inventory.mList)
            {
                if (!isItemRecord(store, item.mItem))
                    continue; // a levelled list, or something gone
                sources[item.mItem] += static_cast<int>(holderPlacements->second.size());
                lastSource[item.mItem] = Source{ holderPlacements->second.front(), std::abs(item.mCount), true };
            }
        };
        for (const ESM::Container& container : store.get<ESM::Container>())
            addInventory(container.mId, container.mInventory);
        for (const ESM::NPC& npc : store.get<ESM::NPC>())
            addInventory(npc.mId, npc.mInventory);
        for (const ESM::Creature& creature : store.get<ESM::Creature>())
            addInventory(creature.mId, creature.mInventory);

        // Anything a levelled list can roll is not unique.
        std::unordered_set<ESM::RefId> levelled;
        for (const ESM::ItemLevList& list : store.get<ESM::ItemLevList>())
            for (const ESM::LevelledListBase::LevelItem& entry : list.mList)
                levelled.insert(entry.mId);

        for (const auto& [item, count] : sources)
        {
            if (count == 1 && !levelled.contains(item))
                {
                mUnique.emplace(item, lastSource[item]);
                Log(Debug::Verbose) << "Loot: unique item " << item << " in " << lastSource[item].mObject.mIndex << ":"
                                    << lastSource[item].mObject.mContentFile;
            }
        }

        // Unique and named by a script or dialogue, or with a script of its own (a story it runs): a quest item
        std::unordered_set<std::string> names;
        for (const ESM::Script& script : store.get<ESM::Script>())
        {
            collectNames(script.mScriptText, names);
            // Actors named by a journal script are quest actors
            if (Misc::StringUtils::lowerCase(script.mScriptText).find("journal") != std::string::npos)
            {
                mJournalScripts.insert(script.mId);
                collectNames(script.mScriptText, mQuestActors);
            }
        }
        for (const ESM::Dialogue& dialogue : store.get<ESM::Dialogue>())
        {
            for (const ESM::DialInfo& info : dialogue.mInfo)
            {
                collectNames(info.mResultScript, names);
                for (const ESM::DialogueCondition& condition : info.mSelects)
                {
                    if (condition.mFunction == ESM::DialogueCondition::Function_Item)
                        names.insert(Misc::StringUtils::lowerCase(condition.mVariable));
                    else if (condition.mFunction == ESM::DialogueCondition::Function_Dead)
                        mQuestActors.insert(Misc::StringUtils::lowerCase(condition.mVariable));
                }
            }
        }
        for (const auto& [item, source] : mUnique)
        {
            if (!names.contains(Misc::StringUtils::lowerCase(item.toString())) && !hasOwnScript(store, item))
                continue;
            mQuest.insert(item);
            Log(Debug::Verbose) << "Loot: quest item " << item << (source.mInside ? " inside " : " placed as ")
                                << source.mObject.mIndex << ":" << source.mObject.mContentFile << " x"
                                << source.mCount;
        }

        const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
        Log(Debug::Info) << "Loot: " << placed.size() << " references read; " << mUnique.size() << " unique items, "
                         << mQuest.size() << " of them quest items; " << mDangerous.size() << " cells with hostiles ("
                         << took.count() << " ms)";
    }

    int LootRules::contentCount(const ESM::RefNum& refNum) const
    {
        const auto found = mContentCounts.find(refNum);
        return found == mContentCounts.end() ? 0 : found->second;
    }

    bool LootRules::isQuestActor(const ESM::RefId& record, const ESM::RefId& script) const
    {
        return mQuestActors.contains(Misc::StringUtils::lowerCase(record.toString()))
            || (!script.empty() && mJournalScripts.contains(script));
    }

    bool LootRules::isHostile(const MWWorld::ESMStore& store, const ESM::RefId& record)
    {
        constexpr int hostileFight = 70;
        switch (store.find(record))
        {
            case ESM::REC_NPC_:
            {
                const ESM::NPC* npc = store.get<ESM::NPC>().search(record);
                return npc != nullptr && npc->mAiData.mFight >= hostileFight;
            }
            case ESM::REC_CREA:
            {
                const ESM::Creature* creature = store.get<ESM::Creature>().search(record);
                return creature != nullptr && creature->mAiData.mFight >= hostileFight;
            }
            case ESM::REC_LEVC:
                return true;
            default:
                return false;
        }
    }

    const LootRules::Source* LootRules::uniqueSource(const ESM::RefId& item) const
    {
        const auto found = mUnique.find(item);
        return found == mUnique.end() ? nullptr : &found->second;
    }

    std::pair<int, bool> LootRules::contentLock(const ESM::RefNum& refNum) const
    {
        const auto found = mContentLocks.find(refNum);
        return found == mContentLocks.end() ? std::pair<int, bool>{ 0, false } : found->second;
    }

    ESM::RefId LootRules::contentTrap(const ESM::RefNum& refNum) const
    {
        const auto found = mContentTraps.find(refNum);
        return found == mContentTraps.end() ? ESM::RefId() : found->second;
    }

    bool LootRules::isSource(const ESM::RefId& item, const ESM::RefNum& object) const
    {
        const Source* source = uniqueSource(item);
        return source != nullptr && source->mObject == object;
    }
}
