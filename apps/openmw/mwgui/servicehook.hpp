#ifndef MWGUI_SERVICEHOOK_H
#define MWGUI_SERVICEHOOK_H

#include <functional>
#include <string>
#include <vector>

#include <components/esm/refid.hpp>
#include <components/esm3/effectlist.hpp>

#include "../mwworld/ptr.hpp"

namespace MWGui
{
    /// Brewing, which isn't a dialogue service
    constexpr int sAlchemy = 100;
    /// Repairing with one's own tool, and recharging with a soul gem
    constexpr int sSelfRepair = 101;
    constexpr int sRecharge = 102;
    /// Asking what to do with a filled soul gem
    constexpr int sSoulGem = 103;

    /// A service the player picked in its window: a skill to train, a spell to buy, an item to repair, a
    /// destination, a spell made, an item enchanted, or potions brewed
    struct ServiceUse
    {
        int mService = 0; // MWBase::DialogueManager::ServiceType, or sAlchemy
        ESM::RefId mId;
        MWWorld::Ptr mItem; // repaired or enchanted
        int mIndex = -1;
        std::string mName; // of the spell, item or potion made
        ESM::EffectList mEffects;
        MWWorld::Ptr mGem; // or the repair tool
        int mCastStyle = 0;
        std::vector<MWWorld::Ptr> mIngredients;
        int mCount = 1;
    };

    /// If it returns true, the service is done elsewhere instead of here
    using ServiceHook = std::function<bool(const MWWorld::Ptr& actor, const ServiceUse& use)>;

    inline ServiceHook& serviceHook()
    {
        static ServiceHook hook;
        return hook;
    }

    /// Set while the alchemy window closes to open again over a rebuilt inventory: it keeps what was picked
    inline bool& alchemyReopening()
    {
        static bool reopening = false;
        return reopening;
    }
}

#endif
