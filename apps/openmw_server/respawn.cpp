#include "respawn.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <set>
#include <string>

#include <components/debug/debuglog.hpp>
#include <components/esm/defs.hpp>
#include <components/esm3/loadcont.hpp>
#include <components/esm3/loadlevlist.hpp>

#include "../openmw/mwbase/environment.hpp"
#include "../openmw/mwbase/mechanicsmanager.hpp"
#include "../openmw/mwbase/windowmanager.hpp"
#include "../openmw/mwbase/world.hpp"
#include "../openmw/mwclass/creaturelevlist.hpp"
#include "../openmw/mwmechanics/creaturestats.hpp"
#include "../openmw/mwworld/cell.hpp"
#include "../openmw/mwworld/cellstore.hpp"
#include "../openmw/mwworld/class.hpp"
#include "../openmw/mwworld/containerstore.hpp"
#include "../openmw/mwworld/esmstore.hpp"
#include "../openmw/mwworld/inventorystore.hpp"
#include "../openmw/mwworld/localscripts.hpp"
#include "../openmw/mwworld/ptr.hpp"
#include "../openmw/mwworld/scene.hpp"
#include "../openmw/mwworld/worldmodel.hpp"

#include "lootrules.hpp"

namespace OMWServer
{
    namespace
    {
        constexpr int longMinutes = 60;
        constexpr int shortMinutes = 15; // friendly actors and quest enemies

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

        bool isLevelledSpawn(const MWWorld::Ptr& ptr)
        {
            return ptr.getType() == ESM::CreatureLevList::sRecordId;
        }

        bool isFriendly(const MWWorld::Ptr& actor)
        {
            return !isLevelledSpawn(actor)
                && !LootRules::isHostile(*MWBase::Environment::get().getESMStore(), actor.getCellRef().getRefId());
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

        MWBase::World& world()
        {
            return *MWBase::Environment::get().getWorld();
        }
    }

    int Respawns::minutes(const MWWorld::Ptr& ptr, Kind kind) const
    {
        if (kind != Kind_Actor || isLevelledSpawn(ptr))
            return longMinutes;
        if (isFriendly(ptr))
            return shortMinutes;
        // Quest enemies come back soon so nobody else's quest waits long
        return mLoot.isQuestActor(ptr.getCellRef().getRefId(), ptr.getClass().getScript(ptr)) ? shortMinutes
                                                                                                : longMinutes;
    }

    bool Respawns::mayComeBackInFront(const MWWorld::Ptr& ptr, Kind kind) const
    {
        switch (kind)
        {
            case Kind_Actor:
                return isFriendly(ptr); // enemies wait for everyone to leave
            case Kind_Lock:
                return true; // once nobody is on either side
            default:
                return !mLoot.isDangerous(ptr.getCell()->getCell()->getId()); // dangerous cells wait
        }
    }

    void Respawns::stamp(const MWWorld::Ptr& ptr, Kind kind, Clock::time_point now)
    {
        const ESM::RefNum refNum = ptr.getCellRef().getRefNum();
        const auto delay = [&](int minutes) {
            return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(minutes * mMinuteSeconds));
        };
        const Clock::time_point due = now + delay(minutes(ptr, kind));
        const bool inFront = mayComeBackInFront(ptr, kind);
        const auto [it, added]
            = mPending.try_emplace(refNum, Pending{ due, 0, inFront, ptr.getCell()->getCell()->getId() });
        if ((it->second.mKinds & kind) != 0)
            return;
        // Several changes: it comes back whole when the last is due
        it->second.mDue = std::max(it->second.mDue, due);
        it->second.mKinds |= kind;
        it->second.mInFront = it->second.mInFront && inFront;
        if (kind == Kind_Actor && isFriendly(ptr))
            it->second.mFriendly = true;
        // Quest actors come back for everyone but stay dead for their killer
        if (kind == Kind_Actor && !isLevelledSpawn(ptr) && mPlayers.mCharacterOf
            && mLoot.isQuestActor(ptr.getCellRef().getRefId(), ptr.getClass().getScript(ptr)))
            it->second.mKiller = mPlayers.mCharacterOf(ptr.getClass().getCreatureStats(ptr).getKiller());
        mChanged = true;
        // A friendly actor's goods come back later
        if (kind == Kind_Actor && isFriendly(ptr))
            mGoods[refNum] = Goods{ now + delay(longMinutes), {} };
        static const char* const names[] = { "", "killed", "taken", "", "emptied", "", "", "", "unlocked" };
        Log(Debug::Info) << "Respawn: " << describe(ptr) << " " << names[kind] << " in "
                         << ptr.getCell()->getCell()->getDescription() << "; it comes back in "
                         << std::chrono::duration_cast<std::chrono::seconds>(due - now).count() << " s"
                         << (inFront ? "" : ", once nobody has the cell loaded")
                         << (it->second.mKiller.empty() ? "" : "; killed by " + it->second.mKiller);
    }

    void Respawns::cameBack(const MWWorld::Ptr& ptr, const Pending& pending)
    {
        if (pending.mKiller.empty() || (pending.mKinds & Kind_Actor) == 0)
            return;
        // Undo the death so dialogue and scripts count it alive; its killer keeps it dead
        const ESM::RefId& record = ptr.getCellRef().getRefId();
        MWBase::MechanicsManager& mechanics = *MWBase::Environment::get().getMechanicsManager();
        mechanics.setDeathCount(record, std::max(0, mechanics.countDeaths(record) - 1));
        const ESM::RefNum refNum = ptr.getCellRef().getRefNum();
        if (!mPlayers.mKillerKeepsDead || !mPlayers.mKillerKeepsDead(pending.mKiller, refNum, record))
            mKeptDead[pending.mKiller].emplace_back(refNum, record);
        Log(Debug::Info) << "Respawn: " << describe(ptr) << " stays dead for " << pending.mKiller;
    }

    std::vector<std::pair<ESM::RefNum, ESM::RefId>> Respawns::takeKeptDead(const std::string& character)
    {
        const auto found = mKeptDead.find(character);
        if (found == mKeptDead.end())
            return {};
        std::vector<std::pair<ESM::RefNum, ESM::RefId>> result = std::move(found->second);
        mKeptDead.erase(found);
        mChanged = true;
        return result;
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
                    else if (isLevelledSpawn(ptr))
                    {
                        const MWWorld::Ptr spawned = MWClass::CreatureLevList::getSpawned(ptr);
                        if (!spawned.isEmpty() && isKilled(spawned))
                            changed.emplace_back(ptr, Kind_Actor);
                    }
                }
                if ((kinds & Kind_Item) == 0 && ref.getCount(false) == 0 && cls.isItem(ptr)
                    && mLoot.contentCount(ref.getRefNum()) > 0)
                    changed.emplace_back(ptr, Kind_Item);
                // Lock and trap come back together
                if ((kinds & Kind_Lock) == 0
                    && ((mLoot.contentLock(ref.getRefNum()).second && !ref.isLocked())
                        || (!mLoot.contentTrap(ref.getRefNum()).empty() && ref.getTrap().empty())))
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
        else if (ptr.getType() == ESM::Container::sRecordId)
            stamp(ptr, Kind_Container, now);
    }

    void Respawns::relock(const MWWorld::Ptr& ptr, const ESM::RefNum& refNum) const
    {
        const std::pair<int, bool> lock = mLoot.contentLock(refNum);
        if (lock.second)
            ptr.getCellRef().lock(lock.first);
        const ESM::RefId trap = mLoot.contentTrap(refNum);
        if (!trap.empty())
            ptr.getCellRef().setTrap(trap);
    }

    bool Respawns::lockFree(const MWWorld::Ptr& ptr) const
    {
        if (!mPlayers.mIn)
            return true;
        // Never relock behind someone: nobody in the cell or past the door
        if (mPlayers.mIn(ptr.getCell()->getCell()->getId()))
            return false;
        if (ptr.getCellRef().getTeleport() && !ptr.getCellRef().getDestCell().empty()
            && mPlayers.mIn(ptr.getCellRef().getDestCell()))
            return false;
        // Not while the door stands open
        if (ptr.getClass().isDoor()
            && (ptr.getClass().getDoorState(ptr) != MWWorld::DoorState::Idle
                || std::abs(ptr.getRefData().getPosition().rot[2] - ptr.getCellRef().getPosition().rot[2]) > 0.01f))
            return false;
        return true;
    }

    void Respawns::reviveLoading(const MWWorld::Ptr& ptr) const
    {
        if (isLevelledSpawn(ptr))
        {
            // The engine rolls a new creature as the cell enters the scene
            const MWWorld::Ptr spawned = MWClass::CreatureLevList::getSpawned(ptr);
            if (!spawned.isEmpty() && spawned.getCellRef().getCount() > 0)
                world().deleteObject(spawned);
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
                world().getLocalScripts().add(script, ptr);
        }
        world().removeContainerScripts(ptr);
        MWBase::Environment::get().getWindowManager()->onDeleteCustomData(ptr);
        ptr.getRefData().setCustomData(nullptr);
        const MWWorld::Ptr moved
            = world().moveObject(ptr, ptr.getCell()->getOriginCell(ptr), ptr.getCellRef().getPosition().asVec3());
        world().rotateObject(moved, ptr.getCellRef().getPosition().asRotationVec3(), MWBase::RotationFlag_none);
    }

    bool Respawns::reviveInScene(const MWWorld::Ptr& ptr) const
    {
        if (isLevelledSpawn(ptr) || !isDead(ptr))
            return true;
        // Remove the body; the actor comes back fresh at its original spot
        if (ptr.getCellRef().getCount() > 0)
            world().deleteObject(ptr);
        MWBase::Environment::get().getWindowManager()->onDeleteCustomData(ptr);
        ptr.getRefData().setCustomData(nullptr);
        world().undeleteObject(ptr);
        const MWWorld::Ptr moved
            = world().moveObject(ptr, ptr.getCell()->getOriginCell(ptr), ptr.getCellRef().getPosition().asVec3());
        world().rotateObject(moved, ptr.getCellRef().getPosition().asRotationVec3(), MWBase::RotationFlag_none);
        return true;
    }

    void Respawns::afterRevival(const MWWorld::Ptr& ptr, Clock::time_point now)
    {
        if (ptr.isEmpty())
            return;
        const auto goods = mGoods.find(ptr.getCellRef().getRefNum());
        if (goods == mGoods.end())
            return;
        if (goods->second.mDue <= now || isLevelledSpawn(ptr) || isDead(ptr))
        {
            mGoods.erase(goods); // back with everything
            return;
        }
        // Back with what it wears; the rest follows later
        MWWorld::ContainerStore& store = ptr.getClass().getContainerStore(ptr);
        MWWorld::InventoryStore* inventory
            = ptr.getClass().hasInventoryStore(ptr) ? &ptr.getClass().getInventoryStore(ptr) : nullptr;
        std::vector<MWWorld::Ptr> carried;
        for (const MWWorld::Ptr& item : store)
            if (inventory == nullptr || !inventory->isEquipped(item))
                carried.push_back(item);
        for (const MWWorld::Ptr& item : carried)
        {
            const int count = item.getCellRef().getCount();
            goods->second.mItems.emplace_back(item.getCellRef().getRefId(), count);
            store.remove(item, count);
        }
        mChanged = true;
    }

    void Respawns::giveGoodsBack(const MWWorld::Ptr& ptr, Goods& goods) const
    {
        if (ptr.isEmpty() || isDead(ptr))
            return; // killed again, comes back with everything next time
        MWWorld::ContainerStore& store = ptr.getClass().getContainerStore(ptr);
        for (const auto& [item, count] : goods.mItems)
            store.add(item, count, false);
        Log(Debug::Info) << "Respawn: " << describe(ptr) << " has its goods back";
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

        world().removeContainerScripts(ptr);
        MWBase::Environment::get().getWindowManager()->onDeleteCustomData(ptr);
        ptr.getRefData().setCustomData(nullptr);
        MWWorld::ContainerStore& refilled = ptr.getClass().getContainerStore(ptr);
        for (const auto& [item, count] : added)
            if (count > 0)
                refilled.add(item, count, false);
    }

    std::vector<ESM::RefNum> Respawns::restore(MWWorld::CellStore& cell, Clock::time_point now)
    {
        std::vector<MWWorld::Ptr> due;
        std::vector<MWWorld::Ptr> goodsDue;
        cell.forEach(
            [&](const MWWorld::Ptr& ptr) {
                if (!ptr.getCellRef().hasContentFile())
                    return true;
                const ESM::RefNum refNum = ptr.getCellRef().getRefNum();
                if (const auto pending = mPending.find(refNum); pending != mPending.end() && pending->second.mDue <= now)
                    due.push_back(ptr);
                if (const auto goods = mGoods.find(refNum); goods != mGoods.end() && goods->second.mDue <= now)
                    goodsDue.push_back(ptr);
                return true;
            },
            true);
        std::vector<ESM::RefNum> restored;
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        for (const MWWorld::Ptr& ptr : due)
        {
            const ESM::RefNum refNum = ptr.getCellRef().getRefNum();
            Pending& pending = mPending.at(refNum);
            std::uint8_t waiting = 0;
            if ((pending.mKinds & Kind_Actor) != 0)
            {
                reviveLoading(ptr);
                afterRevival(ptr, now);
                cameBack(ptr, pending);
            }
            if ((pending.mKinds & Kind_Item) != 0 && ptr.getCellRef().getCount(false) == 0)
            {
                ptr.getCellRef().setCount(mLoot.contentCount(refNum));
                worldModel.registerPtr(ptr); // the taken copy has its own RefNum
            }
            if ((pending.mKinds & Kind_Container) != 0)
                restoreContainer(ptr);
            if ((pending.mKinds & Kind_Lock) != 0)
            {
                if (lockFree(ptr))
                    relock(ptr, refNum);
                else
                    waiting |= Kind_Lock;
            }
            mChanged = true;
            if (waiting == pending.mKinds)
                continue;
            restored.push_back(refNum);
            Log(Debug::Info) << "Respawn: " << describe(ptr) << " is back in " << cell.getCell()->getDescription();
            if (waiting != 0)
                pending.mKinds = waiting;
            else
                mPending.erase(refNum);
        }
        for (const MWWorld::Ptr& ptr : goodsDue)
        {
            const auto goods = mGoods.find(ptr.getCellRef().getRefNum());
            if (goods == mGoods.end())
                continue;
            giveGoodsBack(ptr, goods->second);
            mGoods.erase(goods);
            mChanged = true;
        }
        return restored;
    }

    std::map<ESM::RefId, Respawns::Clock::time_point> Respawns::resetTimes() const
    {
        std::map<ESM::RefId, Clock::time_point> times;
        for (const auto& [refNum, pending] : mPending)
        {
            if (pending.mCell.empty() || pending.mFriendly || pending.mCell.is<ESM::ESM3ExteriorCellRefId>())
                continue;
            const auto [it, added] = times.try_emplace(pending.mCell, pending.mDue);
            if (!added)
                it->second = std::max(it->second, pending.mDue);
        }
        return times;
    }

    std::map<ESM::RefNum, Respawns::Clock::time_point> Respawns::objectTimes() const
    {
        std::map<ESM::RefNum, Clock::time_point> times;
        for (const auto& [refNum, pending] : mPending)
            if (pending.mFriendly
                || (pending.mCell.is<ESM::ESM3ExteriorCellRefId>() && mLoot.isContentContainer(refNum)))
                times.emplace(refNum, pending.mDue);
        return times;
    }

    Respawns::Restored Respawns::restoreInPlace(Clock::time_point now)
    {
        Restored result;
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        MWWorld::Scene& scene = *MWBase::Environment::get().getWorldScene();
        const auto loaded = [&](const MWWorld::Ptr& ptr) {
            return !ptr.isEmpty() && ptr.isInCell() && scene.isCellActive(*ptr.getCell());
        };
        for (auto it = mPending.begin(); it != mPending.end();)
        {
            Pending& pending = it->second;
            const ESM::RefNum refNum = it->first;
            const MWWorld::Ptr ptr
                = pending.mInFront && pending.mDue <= now ? worldModel.getPtr(refNum) : MWWorld::Ptr();
            if (!loaded(ptr))
            {
                ++it;
                continue; // not due, waits for a reload, or not loaded
            }
            std::uint8_t waiting = 0;
            if ((pending.mKinds & Kind_Actor) != 0)
            {
                if (mPlayers.mInTheWay && mPlayers.mInTheWay(ptr))
                    waiting |= Kind_Actor;
                else if (reviveInScene(ptr))
                {
                    afterRevival(worldModel.getPtr(refNum), now);
                    cameBack(worldModel.getPtr(refNum), pending);
                }
            }
            if ((pending.mKinds & Kind_Item) != 0 && ptr.getCellRef().getCount(false) == 0)
            {
                worldModel.registerPtr(ptr);
                world().undeleteObject(ptr);
                ptr.getCellRef().setCount(mLoot.contentCount(refNum));
            }
            if ((pending.mKinds & Kind_Container) != 0)
            {
                restoreContainer(ptr);
                result.mContainers.push_back(ptr);
            }
            if ((pending.mKinds & Kind_Lock) != 0)
            {
                if (lockFree(ptr))
                    relock(ptr, refNum);
                else
                    waiting |= Kind_Lock;
            }
            if (waiting == pending.mKinds)
            {
                ++it;
                continue;
            }
            mChanged = true;
            result.mObjects.push_back(refNum);
            Log(Debug::Info) << "Respawn: " << describe(ptr) << " is back in "
                             << ptr.getCell()->getCell()->getDescription() << ", in view";
            if (waiting != 0)
            {
                pending.mKinds = waiting;
                ++it;
            }
            else
                it = mPending.erase(it);
        }
        for (auto it = mGoods.begin(); it != mGoods.end();)
        {
            const MWWorld::Ptr ptr = it->second.mDue <= now ? worldModel.getPtr(it->first) : MWWorld::Ptr();
            if (!loaded(ptr) || mPending.contains(it->first))
            {
                ++it; // not due, not loaded, or the actor isn't back yet
                continue;
            }
            giveGoodsBack(ptr, it->second);
            it = mGoods.erase(it);
            mChanged = true;
        }
        return result;
    }

    namespace
    {
        void put(std::vector<std::byte>& data, std::uint64_t value, int bytes)
        {
            for (int i = 0; i < bytes; ++i)
                data.push_back(static_cast<std::byte>((value >> (8 * i)) & 0xff));
        }

        void putRefNum(std::vector<std::byte>& data, const ESM::RefNum& refNum)
        {
            put(data, refNum.mIndex, 4);
            put(data, static_cast<std::uint32_t>(refNum.mContentFile), 4);
        }

        void putTime(std::vector<std::byte>& data, Respawns::Clock::time_point time)
        {
            put(data,
                static_cast<std::uint64_t>(
                    std::chrono::duration_cast<std::chrono::seconds>(time.time_since_epoch()).count()),
                8);
        }

        struct Reader
        {
            std::span<const std::byte> mData;
            std::size_t mAt = 0;

            bool has(std::size_t bytes) const { return mAt + bytes <= mData.size(); }

            std::uint64_t get(int bytes)
            {
                std::uint64_t value = 0;
                for (int i = 0; i < bytes; ++i)
                    value |= std::to_integer<std::uint64_t>(mData[mAt + i]) << (8 * i);
                mAt += static_cast<std::size_t>(bytes);
                return value;
            }

            ESM::RefNum refNum()
            {
                ESM::RefNum result;
                result.mIndex = static_cast<std::uint32_t>(get(4));
                result.mContentFile = static_cast<std::int32_t>(static_cast<std::uint32_t>(get(4)));
                return result;
            }

            Respawns::Clock::time_point time()
            {
                return Respawns::Clock::time_point(std::chrono::seconds(static_cast<std::int64_t>(get(8))));
            }
        };

        constexpr std::uint32_t formatWithoutCells = 0x32505352; // "RSP2"
        constexpr std::uint32_t formatWithoutFriendly = 0x33505352; // "RSP3", adds cells
        constexpr std::uint32_t formatWithoutKillers = 0x34505352; // "RSP4", adds the friendly flag
        constexpr std::uint32_t format = 0x35505352; // "RSP5", adds the quest killer

        void putString(std::vector<std::byte>& data, const std::string& text)
        {
            put(data, text.size(), 2);
            for (char c : text)
                data.push_back(static_cast<std::byte>(c));
        }
    }

    std::vector<std::byte> Respawns::encode() const
    {
        std::vector<std::byte> data;
        put(data, format, 4);
        put(data, mPending.size(), 4);
        for (const auto& [refNum, pending] : mPending)
        {
            putRefNum(data, refNum);
            putTime(data, pending.mDue);
            put(data, pending.mKinds, 1);
            put(data, pending.mInFront ? 1 : 0, 1);
            putString(data, pending.mCell.serializeText());
            put(data, pending.mFriendly ? 1 : 0, 1);
            putString(data, pending.mKiller);
        }
        put(data, mGoods.size(), 4);
        for (const auto& [refNum, goods] : mGoods)
        {
            putRefNum(data, refNum);
            putTime(data, goods.mDue);
            put(data, goods.mItems.size(), 4);
            for (const auto& [item, count] : goods.mItems)
            {
                const std::string id = item.serializeText();
                put(data, id.size(), 2);
                for (char c : id)
                    data.push_back(static_cast<std::byte>(c));
                put(data, static_cast<std::uint32_t>(count), 4);
            }
        }
        put(data, mKeptDead.size(), 4);
        for (const auto& [character, actors] : mKeptDead)
        {
            putString(data, character);
            put(data, actors.size(), 4);
            for (const auto& [refNum, record] : actors)
            {
                putRefNum(data, refNum);
                putString(data, record.serializeText());
            }
        }
        return data;
    }

    void Respawns::decode(std::span<const std::byte> data)
    {
        mPending.clear();
        mGoods.clear();
        Reader r{ data };
        if (!r.has(8))
            return;
        const std::uint64_t stored = r.get(4);
        if (stored != format && stored != formatWithoutKillers && stored != formatWithoutFriendly
            && stored != formatWithoutCells)
            return; // older format: drop the waits, objects reset at their next change
        for (std::uint64_t n = r.get(4); n > 0 && r.has(18); --n)
        {
            const ESM::RefNum refNum = r.refNum();
            Pending pending;
            pending.mDue = r.time();
            pending.mKinds = static_cast<std::uint8_t>(r.get(1));
            pending.mInFront = r.get(1) != 0;
            if (stored != formatWithoutCells && r.has(2))
            {
                const std::size_t length = static_cast<std::size_t>(r.get(2));
                if (!r.has(length))
                    return;
                std::string id(length, '\0');
                for (char& c : id)
                    c = static_cast<char>(r.get(1));
                pending.mCell = ESM::RefId::deserializeText(id);
            }
            if ((stored == format || stored == formatWithoutKillers) && r.has(1))
                pending.mFriendly = r.get(1) != 0;
            if (stored == format && r.has(2))
            {
                const std::size_t length = static_cast<std::size_t>(r.get(2));
                if (!r.has(length))
                    return;
                pending.mKiller.resize(length);
                for (char& c : pending.mKiller)
                    c = static_cast<char>(r.get(1));
            }
            mPending[refNum] = pending;
        }
        if (!r.has(4))
            return;
        for (std::uint64_t n = r.get(4); n > 0 && r.has(20); --n)
        {
            const ESM::RefNum refNum = r.refNum();
            Goods goods;
            goods.mDue = r.time();
            for (std::uint64_t items = r.get(4); items > 0 && r.has(2); --items)
            {
                const std::size_t length = static_cast<std::size_t>(r.get(2));
                if (!r.has(length + 4))
                    return;
                std::string id(length, '\0');
                for (char& c : id)
                    c = static_cast<char>(r.get(1));
                const int count = static_cast<int>(static_cast<std::uint32_t>(r.get(4)));
                goods.mItems.emplace_back(ESM::RefId::deserializeText(id), count);
            }
            mGoods[refNum] = std::move(goods);
        }
        if (stored != format || !r.has(4))
            return;
        const auto getString = [&](std::string& text) {
            if (!r.has(2))
                return false;
            const std::size_t length = static_cast<std::size_t>(r.get(2));
            if (!r.has(length))
                return false;
            text.resize(length);
            for (char& c : text)
                c = static_cast<char>(r.get(1));
            return true;
        };
        for (std::uint64_t n = r.get(4); n > 0; --n)
        {
            std::string character;
            if (!getString(character) || !r.has(4))
                return;
            for (std::uint64_t actors = r.get(4); actors > 0; --actors)
            {
                if (!r.has(8))
                    return;
                const ESM::RefNum refNum = r.refNum();
                std::string record;
                if (!getString(record))
                    return;
                mKeptDead[character].emplace_back(refNum, ESM::RefId::deserializeText(record));
            }
        }
    }
}
