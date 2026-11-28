#include "containers.hpp"

#include <algorithm>

#include <components/esm3/loadcont.hpp>
#include <components/esm3/loadligh.hpp>

#include "../openmw/mwbase/environment.hpp"
#include "../openmw/mwbase/world.hpp"
#include "../openmw/mwmechanics/creaturestats.hpp"
#include "../openmw/mwworld/class.hpp"
#include "../openmw/mwworld/containerstore.hpp"

namespace OMWServer::Containers
{
    bool isContainer(const MWWorld::Ptr& ptr)
    {
        if (ptr.getType() == ESM::Container::sRecordId)
            return true;
        // Players respawn with their items, so their bodies aren't loot
        return ptr.getClass().isActor() && ptr.getClass().getCreatureStats(ptr).isDead()
            && !MWBase::Environment::get().getWorld()->isRemotePlayer(ptr);
    }

    Access access(const MWWorld::Ptr& container, const MWWorld::Ptr& actor)
    {
        const ESM::RefId& key = container.getCellRef().getKey();
        const bool hasKey = !key.empty() && actor.getClass().getContainerStore(actor).count(key) > 0;
        if (container.getCellRef().isLocked() && !hasKey)
            return Access::Locked;
        if (!container.getCellRef().getTrap().empty())
            return Access::Trapped;
        return Access::Open;
    }

    std::vector<Multiplayer::Protocol::InventoryItem> contentsOf(const MWWorld::Ptr& container)
    {
        MWWorld::ContainerStore& store = container.getClass().getContainerStore(container);
        store.resolve();
        std::vector<Multiplayer::Protocol::InventoryItem> items;
        for (MWWorld::ContainerStoreIterator it = store.begin(); it != store.end(); ++it)
            items.push_back(itemOf(*it));
        return items;
    }

    Multiplayer::Protocol::InventoryItem itemOf(const MWWorld::Ptr& item, int slot)
    {
        const MWWorld::CellRef& ref = item.getCellRef();
        Multiplayer::Protocol::InventoryItem state;
        state.mRecord = ref.getRefId().serializeText();
        state.mCount = ref.getCount();
        state.mSlot = static_cast<std::int8_t>(slot);
        if (item.getClass().hasItemHealth(item)) // condition or tool uses; a light's charge is its burn time
            state.mCharge = ref.getCharge();
        state.mEnchantCharge = ref.getEnchantmentCharge();
        if (!ref.getSoul().empty())
            state.mSoul = ref.getSoul().serializeText();
        return state;
    }

    int moveItems(MWWorld::ContainerStore& from, MWWorld::ContainerStore& to, const ESM::RefId& record, int count,
        bool allowAutoEquip)
    {
        std::vector<MWWorld::Ptr> stacks;
        for (MWWorld::ContainerStoreIterator it = from.begin(); it != from.end(); ++it)
        {
            if (it->getCellRef().getRefId() == record)
                stacks.push_back(*it);
        }
        int moved = 0;
        for (const MWWorld::Ptr& stack : stacks)
        {
            if (moved == count)
                break;
            const int n = std::min(count - moved, stack.getCellRef().getCount());
            to.add(stack, n, allowAutoEquip);
            from.remove(stack, n);
            moved += n;
        }
        return moved;
    }
}
