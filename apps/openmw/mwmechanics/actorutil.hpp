#ifndef OPENMW_MWMECHANICS_ACTORUTIL_H
#define OPENMW_MWMECHANICS_ACTORUTIL_H

#include <functional>
#include <memory>
#include <string_view>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include <osg/Vec3f>

#include <components/esm/position.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/refnum.hpp>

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

    /// Multiplayer: while one lives, the sounds played are ones clients can't play themselves (a fall's landing)
    class PresentedSounds
    {
    public:
        PresentedSounds();
        ~PresentedSounds();
        PresentedSounds(const PresentedSounds&) = delete;
        PresentedSounds& operator=(const PresentedSounds&) = delete;

    private:
        bool mPrevious;
    };
    bool soundsPresented();
    void setApart(std::shared_ptr<const ApartPairs> pairs);
    bool anyApart();
    bool areApart(const MWWorld::Ptr& a, const MWWorld::Ptr& b);
    /// Empty for no object
    ESM::RefId getWorldspace(const MWWorld::Ptr& ptr);

    /// The local player or a remote player
    bool isPlayerControlled(const MWWorld::Ptr& actor);
    bool isPlayerInCombat();

    /// Multiplayer: off in a client, where the server decides melee hits
    void setLocalHitsEnabled(bool enabled);
    bool areLocalHitsEnabled();

    /// Multiplayer: lockpick and probe target and result; empty functions restore the default
    using ToolTarget = std::function<MWWorld::Ptr(const MWWorld::Ptr& actor)>;
    using ToolResult
        = std::function<void(const MWWorld::Ptr& actor, const MWWorld::Ptr& target, std::string_view message)>;
    void setToolHooks(ToolTarget target, ToolResult result);

    /// Multiplayer: a message for a non-player actor goes to the hook (true: it took it)
    using ActorMessage = std::function<bool(const MWWorld::Ptr& actor, std::string_view message)>;
    void setActorMessageHook(ActorMessage hook);

    /// Multiplayer: told before and after a crime's witnesses react, so how they stand with the offender is its own
    using CrimeWitnesses
        = std::function<void(const MWWorld::Ptr& offender, const std::vector<MWWorld::Ptr>& witnesses, bool begin)>;
    void setCrimeWitnessesHook(CrimeWitnesses hook);
    const CrimeWitnesses& crimeWitnessesHook();

    /// Multiplayer: Mark and Recall of a player-controlled actor other than the player keep its own place
    using MarkHook = std::function<void(const MWWorld::Ptr& actor)>;
    using RecallHook = std::function<std::optional<std::pair<ESM::RefId, ESM::Position>>(const MWWorld::Ptr& actor)>;
    void setMarkHooks(MarkHook mark, RecallHook recall);
    const MarkHook& markHook();
    const RecallHook& recallHook();
    bool messageFor(const MWWorld::Ptr& actor, std::string_view message);
    MWWorld::Ptr toolTarget(const MWWorld::Ptr& actor);
    void toolResult(const MWWorld::Ptr& actor, const MWWorld::Ptr& target, std::string_view message);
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
