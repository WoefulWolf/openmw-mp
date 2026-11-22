#ifndef OPENMW_MWMECHANICS_ACTORUTIL_H
#define OPENMW_MWMECHANICS_ACTORUTIL_H

#include <vector>

#include <osg/Vec3f>

#include <components/esm/refid.hpp>

namespace MWWorld
{
    class Ptr;
}

namespace MWMechanics
{
    MWWorld::Ptr getPlayer();

    /// The local player or a remote player
    bool isPlayerControlled(const MWWorld::Ptr& actor);
    bool isPlayerInCombat();
    bool canActorMoveByZAxis(const MWWorld::Ptr& actor);
    bool hasWaterWalking(const MWWorld::Ptr& actor);
    bool isTargetMagicallyHidden(const MWWorld::Ptr& actor);

    /// Every player's position, local and remote; built once per update
    class PlayerAnchors
    {
    public:
        PlayerAnchors();

        /// Largest float if no player is in the actor's worldspace
        float distanceSqToNearest(const MWWorld::Ptr& actor) const;

    private:
        struct Anchor
        {
            ESM::RefId mWorldspace;
            osg::Vec3f mPosition;
        };
        std::vector<Anchor> mAnchors;
    };
}

#endif
