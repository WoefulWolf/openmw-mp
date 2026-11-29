#ifndef MWGUI_SERVICEHOOK_H
#define MWGUI_SERVICEHOOK_H

#include <functional>

#include <components/esm/refid.hpp>

#include "../mwworld/ptr.hpp"

namespace MWGui
{
    /// A service the player picked in its window: a skill to train, a spell to buy, an item to repair, or a
    /// destination (its index in the actor's list)
    struct ServiceUse
    {
        int mService = 0; // MWBase::DialogueManager::ServiceType
        ESM::RefId mId;
        MWWorld::Ptr mItem;
        int mIndex = -1;
    };

    /// If it returns true, the service is done elsewhere instead of here
    using ServiceHook = std::function<bool(const MWWorld::Ptr& actor, const ServiceUse& use)>;

    inline ServiceHook& serviceHook()
    {
        static ServiceHook hook;
        return hook;
    }
}

#endif
