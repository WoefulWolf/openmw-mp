#include "respawn.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <set>
#include <string>

#include <components/debug/debuglog.hpp>
#include <components/esm/defs.hpp>
#include <components/esm3/loadcont.hpp>
#include <components/esm3/loadlevlist.hpp>

#include "../openmw/mwbase/environment.hpp"
#include "../openmw/mwbase/windowmanager.hpp"
#include "../openmw/mwbase/world.hpp"
#include "../openmw/mwclass/creaturelevlist.hpp"
#include "../openmw/mwmechanics/creaturestats.hpp"
#include "../openmw/mwworld/cell.hpp"
#include "../openmw/mwworld/cellstore.hpp"
#include "../openmw/mwworld/class.hpp"
#include "../openmw/mwworld/containerstore.hpp"
#include "../openmw/mwworld/esmstore.hpp"
#include "../openmw/mwworld/localscripts.hpp"
#include "../openmw/mwworld/ptr.hpp"
#include "../openmw/mwworld/worldmodel.hpp"

#include "lootrules.hpp"

namespace OMWServer
{
    namespace
    {
        constexpr int hostileMinutes = 60;
        constexpr int friendlyMinutes = 15;
        constexpr int dungeonMinutes = 60; // and outside
        constexpr int otherInteriorMinutes = 15;

        std::string describe(const MWWorld::Ptr& ptr)
        {
            const ESM::RefNum refNum = ptr.getCellRef().getRefNum();
            return "\"" + ptr.getCellRef().getRefId().toString() + "\" (" + std::to_string(refNum.mIndex) + ":"
                + std::to_string(refNum.mContentFile) + ")";
        }

        bool isDead(const MWWorld::Ptr& actor)
        {
            return actor.getCellRef().getCount() == 0 || actor.getClass().getCreatureStats(actor).isDead();
        }

        // Deaths with no killer belong to the content and stay
        bool isKilled(const MWWorld::Ptr& actor)
        {
            if (actor.getCellRef().getCount() == 0)
                return false; // corpse cleared before it was seen
            const MWMechanics::CreatureStats& stats = actor.getClass().getCreatureStats(actor);
            return stats.isDead() && stats.getKiller().isSet();
        }

        // Most of each item the content can put in a container, levelled lists included
        void addContent(const MWWorld::ESMStore& store, const ESM::RefId& item, int count,
            std::map<ESM::RefId, int>& most, std::set<ESM::RefId>& seen)
        {
            if (const ESM::ItemLevList* list = store.get<ESM::ItemLevList>().search(item))
            {
                if (!seen.insert(item).second)
                    return;
                for (const ESM::LevelledListBase::LevelItem& entry : list->mList)
                    addContent(store, entry.mId, count, most, seen);
                return;
            }
            most[item] += count;
        }
    }

    Respawns::Clock::duration Respawns::delay(const MWWorld::Ptr& ptr, Kind kind) const
    {
        int minutes = friendlyMinutes;
        if (kind == Kind_Actor)
        {
            const ESM::RefId& record = ptr.getCellRef().getRefId();
            if (mLoot.isNamed(record))
                minutes = friendlyMinutes; // quest-important: back soon
            else if (LootRules::isHostile(*MWBase::Environment::get().getESMStore(), record))
                minutes = hostileMinutes;
        }
        else
        {
            const MWWorld::Cell& cell = *ptr.getCell()->getCell();
            minutes = cell.isExterior() || mLoot.isDungeon(cell.getId()) ? dungeonMinutes : otherInteriorMinutes;
        }
        return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(minutes * mMinuteSeconds));
    }

    void Respawns::stamp(const MWWorld::Ptr& ptr, Kind kind, Clock::time_point now)
    {
        const ESM::RefNum refNum = ptr.getCellRef().getRefNum();
        const Clock::time_point due = now + delay(ptr, kind);
        const auto [it, added] = mPending.try_emplace(refNum, Pending{ due, 0 });
        if ((it->second.mKinds & kind) != 0)
            return;
        // Several changes: it comes back whole when the last is due
        it->second.mDue = std::max(it->second.mDue, due);
        it->second.mKinds |= kind;
        mChanged = true;
        static const char* const names[] = { "", "killed", "taken", "", "emptied", "", "", "", "unlocked" };
        Log(Debug::Info) << "Respawn: " << describe(ptr) << " " << names[kind] << " in "
                         << ptr.getCell()->getCell()->getDescription() << "; it comes back in "
                         << std::chrono::duration_cast<std::chrono::seconds>(due - now).count() << " s";
    }

    void Respawns::notice(MWWorld::CellStore& cell, Clock::time_point now)
    {
        std::vector<std::pair<MWWorld::Ptr, Kind>> changed;
        cell.forEach(
            [&](const MWWorld::Ptr& ptr) {
                const MWWorld::CellRef& ref = ptr.getCellRef();
                if (!ref.hasContentFile())
                    return true; // placed by a player or a script
                const auto pending = mPending.find(ref.getRefNum());
                const std::uint8_t kinds = pending == mPending.end() ? 0 : pending->second.mKinds;
                const MWWorld::Class& cls = ptr.getClass();
                if ((kinds & Kind_Actor) == 0)
                {
                    if (cls.isActor())
                    {
                        if (isKilled(ptr))
                            changed.emplace_back(ptr, Kind_Actor);
                    }
                    else if (ptr.getType() == ESM::CreatureLevList::sRecordId)
                    {
                        const MWWorld::Ptr spawned = MWClass::CreatureLevList::getSpawned(ptr);
                        if (!spawned.isEmpty() && isKilled(spawned))
                            changed.emplace_back(ptr, Kind_Actor);
                    }
                }
                if ((kinds & Kind_Item) == 0 && ref.getCount(false) == 0 && cls.isItem(ptr)
                    && mLoot.contentCount(ref.getRefNum()) > 0)
                    changed.emplace_back(ptr, Kind_Item);
                if ((kinds & Kind_Lock) == 0 && mLoot.contentLock(ref.getRefNum()).second && !ref.isLocked())
                    changed.emplace_back(ptr, Kind_Lock);
                return true;
            },
            true);
        for (const auto& [ptr, kind] : changed)
            stamp(ptr, kind, now);
    }

    void Respawns::noticeTaken(const MWWorld::Ptr& ptr, Clock::time_point now)
    {
        if (!ptr.getCellRef().hasContentFile() || ptr.getClass().isActor())
            return;
        if (ptr.getClass().isItem(ptr))
        {
            if (mLoot.contentCount(ptr.getCellRef().getRefNum()) > 0)
                stamp(ptr, Kind_Item, now);
        }
        else if (ptr.getClass().hasInventoryStore(ptr) || ptr.getType() == ESM::Container::sRecordId)
            stamp(ptr, Kind_Container, now);
    }

    void Respawns::restoreActor(const MWWorld::Ptr& ptr) const
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        if (ptr.getType() == ESM::CreatureLevList::sRecordId)
        {
            // The engine rolls a new creature as the cell enters the scene
            const MWWorld::Ptr spawned = MWClass::CreatureLevList::getSpawned(ptr);
            if (!spawned.isEmpty() && spawned.getCellRef().getCount() > 0)
                world.deleteObject(spawned);
            MWClass::CreatureLevList::spawnAgain(ptr);
            return;
        }
        if (!isDead(ptr))
            return; // revived some other way, like a script
        // Like the engine's own respawn: fresh stats and inventory at the original spot
        if (ptr.getCellRef().getCount() == 0)
        {
            ptr.getCellRef().setCount(1);
            const ESM::RefId& script = ptr.getClass().getScript(ptr);
            if (!script.empty())
                world.getLocalScripts().add(script, ptr);
        }
        world.removeContainerScripts(ptr);
        MWBase::Environment::get().getWindowManager()->onDeleteCustomData(ptr);
        ptr.getRefData().setCustomData(nullptr);
        const MWWorld::Ptr moved
            = world.moveObject(ptr, ptr.getCell()->getOriginCell(ptr), ptr.getCellRef().getPosition().asVec3());
        world.rotateObject(moved, ptr.getCellRef().getPosition().asRotationVec3(), MWBase::RotationFlag_none);
    }

    void Respawns::restoreContainer(const MWWorld::Ptr& ptr) const
    {
        if (!ptr.getRefData().getCustomData())
            return; // never opened since it was last filled
        const MWWorld::ESMStore& store = *MWBase::Environment::get().getESMStore();
        const ESM::Container* record = store.get<ESM::Container>().search(ptr.getCellRef().getRefId());
        if (record == nullptr)
            return;
        std::map<ESM::RefId, int> most;
        std::set<ESM::RefId> seen;
        for (const ESM::ContItem& item : record->mInventory.mList)
            addContent(store, item.mItem, std::abs(item.mCount), most, seen);

        // Anything beyond what the content can put there was added by players and stays
        std::map<ESM::RefId, int> added;
        for (const MWWorld::Ptr& item : ptr.getClass().getContainerStore(ptr))
            added[item.getCellRef().getRefId()] += item.getCellRef().getCount();
        for (auto& [item, count] : added)
            count -= most[item];

        MWBase::World& world = *MWBase::Environment::get().getWorld();
        world.removeContainerScripts(ptr);
        MWBase::Environment::get().getWindowManager()->onDeleteCustomData(ptr);
        ptr.getRefData().setCustomData(nullptr);
        MWWorld::ContainerStore& refilled = ptr.getClass().getContainerStore(ptr);
        for (const auto& [item, count] : added)
            if (count > 0)
                refilled.add(item, count, false);
    }

    std::vector<ESM::RefNum> Respawns::restore(MWWorld::CellStore& cell, Clock::time_point now)
    {
        std::vector<ESM::RefNum> restored;
        std::vector<std::pair<MWWorld::Ptr, std::uint8_t>> due;
        cell.forEach(
            [&](const MWWorld::Ptr& ptr) {
                if (!ptr.getCellRef().hasContentFile())
                    return true;
                const auto pending = mPending.find(ptr.getCellRef().getRefNum());
                if (pending != mPending.end() && pending->second.mDue <= now)
                    due.emplace_back(ptr, pending->second.mKinds);
                return true;
            },
            true);
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        for (const auto& [ptr, kinds] : due)
        {
            const ESM::RefNum refNum = ptr.getCellRef().getRefNum();
            if ((kinds & Kind_Actor) != 0)
                restoreActor(ptr);
            if ((kinds & Kind_Item) != 0 && ptr.getCellRef().getCount(false) == 0)
            {
                ptr.getCellRef().setCount(mLoot.contentCount(refNum));
                worldModel.registerPtr(ptr); // the taken copy has its own RefNum
            }
            if ((kinds & Kind_Container) != 0)
                restoreContainer(ptr);
            if ((kinds & Kind_Lock) != 0)
            {
                const auto [level, locked] = mLoot.contentLock(refNum);
                if (locked)
                    ptr.getCellRef().lock(level);
            }
            mPending.erase(refNum);
            mChanged = true;
            restored.push_back(refNum);
            Log(Debug::Info) << "Respawn: " << describe(ptr) << " is back in " << cell.getCell()->getDescription();
        }
        return restored;
    }

    std::vector<std::byte> Respawns::encode() const
    {
        std::vector<std::byte> data;
        const auto put = [&](std::uint64_t value, int bytes) {
            for (int i = 0; i < bytes; ++i)
                data.push_back(static_cast<std::byte>((value >> (8 * i)) & 0xff));
        };
        for (const auto& [refNum, pending] : mPending)
        {
            put(refNum.mIndex, 4);
            put(static_cast<std::uint32_t>(refNum.mContentFile), 4);
            put(static_cast<std::uint64_t>(
                    std::chrono::duration_cast<std::chrono::seconds>(pending.mDue.time_since_epoch()).count()),
                8);
            put(pending.mKinds, 1);
        }
        return data;
    }

    void Respawns::decode(std::span<const std::byte> data)
    {
        mPending.clear();
        const auto get = [&](std::size_t at, int bytes) {
            std::uint64_t value = 0;
            for (int i = 0; i < bytes; ++i)
                value |= std::to_integer<std::uint64_t>(data[at + i]) << (8 * i);
            return value;
        };
        constexpr std::size_t size = 17;
        for (std::size_t at = 0; at + size <= data.size(); at += size)
        {
            ESM::RefNum refNum;
            refNum.mIndex = static_cast<std::uint32_t>(get(at, 4));
            refNum.mContentFile = static_cast<std::int32_t>(static_cast<std::uint32_t>(get(at + 4, 4)));
            Pending pending;
            pending.mDue
                = Clock::time_point(std::chrono::seconds(static_cast<std::int64_t>(get(at + 8, 8))));
            pending.mKinds = static_cast<std::uint8_t>(get(at + 16, 1));
            mPending[refNum] = pending;
        }
    }
}
