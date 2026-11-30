#include "actorutil.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "../mwbase/environment.hpp"
#include "../mwbase/windowmanager.hpp"
#include "../mwbase/world.hpp"

#include "../mwworld/cellstore.hpp"
#include "../mwworld/class.hpp"
#include "../mwworld/player.hpp"
#include "../mwworld/worldmodel.hpp"

#include <atomic>
#include <mutex>
#include <optional>

#include "../mwmechanics/creaturestats.hpp"
#include "../mwmechanics/magiceffects.hpp"

#include <components/esm3/loadmgef.hpp>

namespace MWMechanics
{
    namespace
    {
        std::optional<ESM::RefNum> sPlayerContext;
    }

    MWWorld::Ptr getPlayer()
    {
        if (sPlayerContext)
        {
            const MWWorld::Ptr actor = MWBase::Environment::get().getWorldModel()->getPtr(*sPlayerContext);
            if (!actor.isEmpty())
                return actor;
        }
        return MWBase::Environment::get().getWorld()->getPlayerPtr();
    }

    namespace
    {
        std::atomic<bool> sAnyApart{ false };
        std::mutex sApartMutex;
        std::shared_ptr<const ApartPairs> sApart;
    }

    namespace
    {
        bool sPresented = false;
    }

    PresentedSounds::PresentedSounds()
        : mPrevious(sPresented)
    {
        sPresented = true;
    }

    PresentedSounds::~PresentedSounds()
    {
        sPresented = mPrevious;
    }

    bool soundsPresented()
    {
        return sPresented;
    }

    void setApart(std::shared_ptr<const ApartPairs> pairs)
    {
        const bool any = pairs && !pairs->empty();
        {
            std::lock_guard lock(sApartMutex);
            sApart = std::move(pairs);
        }
        sAnyApart.store(any, std::memory_order_release);
    }

    bool anyApart()
    {
        return sAnyApart.load(std::memory_order_acquire);
    }

    bool areApart(const MWWorld::Ptr& a, const MWWorld::Ptr& b)
    {
        if (!anyApart() || a.isEmpty() || b.isEmpty())
            return false;
        std::shared_ptr<const ApartPairs> pairs;
        {
            std::lock_guard lock(sApartMutex);
            pairs = sApart;
        }
        return pairs && pairs->contains({ a.getCellRef().getRefNum(), b.getCellRef().getRefNum() });
    }

    ESM::RefId getWorldspace(const MWWorld::Ptr& ptr)
    {
        if (ptr.isEmpty() || ptr.getCell() == nullptr)
            return ESM::RefId();
        return ptr.getCell()->getCell()->getWorldSpace();
    }

    void setPlayerContext(const MWWorld::Ptr& actor)
    {
        if (actor.isEmpty())
            sPlayerContext.reset();
        else
            sPlayerContext = actor.getCellRef().getRefNum();
    }

    RemotePlayerScope::RemotePlayerScope(const MWWorld::Ptr& actor)
    {
        if (actor.isEmpty() || !MWBase::Environment::get().getWorld()->isRemotePlayer(actor))
            return;
        mSet = true;
        mPrevious = sPlayerContext;
        sPlayerContext = actor.getCellRef().getRefNum();
    }

    RemotePlayerScope::~RemotePlayerScope()
    {
        if (mSet)
            sPlayerContext = mPrevious;
    }

    bool isPlayerInCombat()
    {
        return MWBase::Environment::get().getWorld()->getPlayer().isInCombat();
    }

    bool canActorMoveByZAxis(const MWWorld::Ptr& actor)
    {
        MWBase::World* world = MWBase::Environment::get().getWorld();
        return (actor.getClass().canSwim(actor) && world->isSwimming(actor)) || world->isFlying(actor);
    }

    bool hasWaterWalking(const MWWorld::Ptr& actor)
    {
        const MWMechanics::MagicEffects& effects = actor.getClass().getCreatureStats(actor).getMagicEffects();
        return effects.getOrDefault(ESM::MagicEffect::WaterWalking).getMagnitude() > 0;
    }

    bool isTargetMagicallyHidden(const MWWorld::Ptr& actor)
    {
        const MagicEffects& magicEffects = actor.getClass().getCreatureStats(actor).getMagicEffects();
        return (magicEffects.getOrDefault(ESM::MagicEffect::Invisibility).getMagnitude() > 0)
            || (magicEffects.getOrDefault(ESM::MagicEffect::Chameleon).getMagnitude() >= 75);
    }

    namespace
    {
        bool sLocalHitsEnabled = true;
    }

    void setLocalHitsEnabled(bool enabled)
    {
        sLocalHitsEnabled = enabled;
    }

    bool areLocalHitsEnabled()
    {
        return sLocalHitsEnabled;
    }

    namespace
    {
        ToolTarget& toolTargetHook()
        {
            static ToolTarget hook;
            return hook;
        }

        ToolResult& toolResultHook()
        {
            static ToolResult hook;
            return hook;
        }
    }

    void setToolHooks(ToolTarget target, ToolResult result)
    {
        toolTargetHook() = std::move(target);
        toolResultHook() = std::move(result);
    }

    MWWorld::Ptr toolTarget(const MWWorld::Ptr& actor)
    {
        if (toolTargetHook())
            return toolTargetHook()(actor);
        return MWBase::Environment::get().getWorld()->getFocusObject();
    }

    void toolResult(const MWWorld::Ptr& actor, const MWWorld::Ptr& target, std::string_view message)
    {
        if (toolResultHook())
            toolResultHook()(actor, target, message);
        else if (!message.empty())
            MWBase::Environment::get().getWindowManager()->messageBox(message);
    }

    bool isPlayerControlled(const MWWorld::Ptr& actor)
    {
        return actor == getPlayer() || MWBase::Environment::get().getWorld()->isRemotePlayer(actor);
    }

    namespace
    {
        ActorMessage& actorMessageHook()
        {
            static ActorMessage hook;
            return hook;
        }
    }

    void setActorMessageHook(ActorMessage hook)
    {
        actorMessageHook() = std::move(hook);
    }

    namespace
    {
        CrimeWitnesses& crimeWitnesses()
        {
            static CrimeWitnesses hook;
            return hook;
        }
    }

    void setCrimeWitnessesHook(CrimeWitnesses hook)
    {
        crimeWitnesses() = std::move(hook);
    }

    const CrimeWitnesses& crimeWitnessesHook()
    {
        return crimeWitnesses();
    }

    namespace
    {
        MarkHook& markHookStorage()
        {
            static MarkHook hook;
            return hook;
        }

        RecallHook& recallHookStorage()
        {
            static RecallHook hook;
            return hook;
        }
    }

    void setMarkHooks(MarkHook mark, RecallHook recall)
    {
        markHookStorage() = std::move(mark);
        recallHookStorage() = std::move(recall);
    }

    const MarkHook& markHook()
    {
        return markHookStorage();
    }

    const RecallHook& recallHook()
    {
        return recallHookStorage();
    }

    bool messageFor(const MWWorld::Ptr& actor, std::string_view message)
    {
        if (actor.isEmpty() || message.empty())
            return false;
        if (actorMessageHook() && actorMessageHook()(actor, message))
            return true;
        if (actor != getPlayer())
            return false;
        MWBase::Environment::get().getWindowManager()->messageBox(message);
        return true;
    }

    PlayerAnchors::PlayerAnchors()
    {
        MWBase::World* world = MWBase::Environment::get().getWorld();
        const auto add = [&](const MWWorld::Ptr& ptr) {
            if (!ptr.isEmpty() && ptr.isInCell())
                mAnchors.push_back(Anchor{ ptr.getCell()->getCell()->getWorldSpace(),
                    ptr.getRefData().getPosition().asVec3() });
        };
        add(world->getPlayerPtr());
        for (const MWWorld::Ptr& remote : world->getRemotePlayers())
            add(remote);
    }

    float PlayerAnchors::distanceSqToNearest(const MWWorld::Ptr& actor) const
    {
        float nearest = std::numeric_limits<float>::max();
        if (!actor.isInCell())
            return nearest;
        const ESM::RefId worldspace = actor.getCell()->getCell()->getWorldSpace();
        const osg::Vec3f position = actor.getRefData().getPosition().asVec3();
        for (const Anchor& anchor : mAnchors)
        {
            if (anchor.mWorldspace == worldspace)
                nearest = std::min(nearest, (anchor.mPosition - position).length2());
        }
        return nearest;
    }
}
