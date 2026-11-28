#ifndef OPENMW_SERVER_LOOTRULES_H
#define OPENMW_SERVER_LOOTRULES_H

#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <unordered_set>

#include <components/esm/refid.hpp>
#include <components/esm3/refnum.hpp>

namespace MWWorld
{
    class ESMStore;
}

namespace OMWServer
{
    /// Unique and quest items, worked out from the loaded content, never a list per mod.
    /// Unique: one source, never levelled. Quest item: unique and named by a script or dialogue.
    class LootRules
    {
    public:
        /// The item's placement, or the container or actor holding it
        struct Source
        {
            ESM::RefNum mObject;
            int mCount = 1;
            bool mInside = false;
        };

        /// Reads every cell's references, once at start
        void classify(const MWWorld::ESMStore& store);

        const Source* uniqueSource(const ESM::RefId& item) const;
        bool isQuestItem(const ESM::RefId& item) const { return mQuest.contains(item); }

        /// object is the item's placement or whatever holds it
        bool isSource(const ESM::RefId& item, const ESM::RefNum& object) const;

        /// Level and locked; (0, false) if none
        std::pair<int, bool> contentLock(const ESM::RefNum& refNum) const;

        /// Trap spell; empty if none
        ESM::RefId contentTrap(const ESM::RefNum& refNum) const;

        bool isContentContainer(const ESM::RefNum& refNum) const { return mContentContainers.contains(refNum); }

        /// 0 if the reference isn't an item
        int contentCount(const ESM::RefNum& refNum) const;

        /// Dialogue checks its death, a journal script names it, or its script updates the journal
        bool isQuestActor(const ESM::RefId& record, const ESM::RefId& script) const;

        /// Has a hostile actor from the content: a dungeon, camp or lair
        bool isDangerous(const ESM::RefId& cell) const { return mDangerous.contains(cell); }

        /// Fight 70 or more, or a levelled creature
        static bool isHostile(const MWWorld::ESMStore& store, const ESM::RefId& record);

        std::size_t uniqueCount() const { return mUnique.size(); }
        std::size_t questCount() const { return mQuest.size(); }

    private:
        std::unordered_map<ESM::RefId, Source> mUnique;
        std::unordered_set<ESM::RefId> mQuest;
        std::map<ESM::RefNum, std::pair<int, bool>> mContentLocks;
        std::map<ESM::RefNum, ESM::RefId> mContentTraps;
        std::map<ESM::RefNum, int> mContentCounts; // of items placed in the world
        std::set<ESM::RefNum> mContentContainers;
        std::unordered_set<std::string> mQuestActors; // lower case
        std::unordered_set<ESM::RefId> mJournalScripts;
        std::set<ESM::RefId> mDangerous;
    };
}

#endif
