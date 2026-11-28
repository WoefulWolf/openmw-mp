#ifndef OPENMW_SERVER_CONTAINERS_H
#define OPENMW_SERVER_CONTAINERS_H

#include <vector>

#include <components/esm/refid.hpp>
#include <components/multiplayer/protocol/messages.hpp>

#include "../openmw/mwworld/ptr.hpp"

namespace MWWorld
{
    class ContainerStore;
}

/// Looting: access, contents, and moving items with their state
namespace OMWServer::Containers
{
    /// Includes dead actors, which loot like containers
    bool isContainer(const MWWorld::Ptr& ptr);

    enum class Access
    {
        Open,
        Locked, // and the actor has no key
        Trapped, // activating it sets off the trap instead
    };

    /// Vanilla rule: locked unless the actor has the key; a trap goes off first
    Access access(const MWWorld::Ptr& container, const MWWorld::Ptr& actor);

    /// Resolves levelled lists on first look, like the engine
    std::vector<Multiplayer::Protocol::InventoryItem> contentsOf(const MWWorld::Ptr& container);

    /// As clients see it; wear (condition, charge, soul) keeps stacks apart
    Multiplayer::Protocol::InventoryItem itemOf(const MWWorld::Ptr& item, int slot = -1);

    /// Moves up to count items, keeping each stack's state. Returns how many moved.
    /// allowAutoEquip: NPCs and corpses put on given clothing or armour, like the container window
    int moveItems(MWWorld::ContainerStore& from, MWWorld::ContainerStore& to, const ESM::RefId& record, int count,
        bool allowAutoEquip);
}

#endif
