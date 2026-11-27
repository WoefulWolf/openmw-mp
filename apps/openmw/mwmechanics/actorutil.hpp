#ifndef OPENMW_MWMECHANICS_ACTORUTIL_H
#define OPENMW_MWMECHANICS_ACTORUTIL_H

#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include <osg/Vec3f>

#include <components/esm3/refnum.hpp>
#include <components/esm/refid.hpp>

namespace MWWorld
{
    class Ptr;
}

namespace MWMechanics
{
    MWWorld::Ptr getPlayer();

    /// Multiplayer: getPlayer() returns this actor, followed by RefNum; empty Ptr clears it
    void setPlayerContext(const MWWorld::Ptr& actor);

    /// Makes getPlayer() this remote player while alive; no-op for other actors
    class RemotePlayerScope
    {
    public:
        explicit RemotePlayerScope(const MWWorld::Ptr& actor);
        ~RemotePlayerScope();
        RemotePlayerScope(const RemotePlayerScope&) = delete;
        RemotePlayerScope& operator=(const RemotePlayerScope&) = delete;

    private:
        bool mSet = false;
        std::optional<ESM::RefNum> mPrevious;
    };

    /// Multiplayer: RefNum pairs in different phases; read by physics threads too
    using ApartPairs = std::set<std::pair<ESM::RefNum, ESM::RefNum>>;
    void setApart(std::shared_ptr<const ApartPairs> pairs);
    bool anyApart();
    bool areApart(const MWWorld::Ptr& a, const MWWorld::Ptr& b);

    /// The local player or a remote player
    bool isPlayerControlled(const MWWorld::Ptr& actor);
    bool isPlayerInCombat();

    /// Multiplayer: off in a client, where the server decides melee hits
    void setLocalHitsEnabled(bool enabled);
    bool areLocalHitsEnabled();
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
