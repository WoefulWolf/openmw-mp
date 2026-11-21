#include "testwalker.hpp"

#include <algorithm>
#include <cmath>

#include <components/debug/debuglog.hpp>

#include "../openmw/mwbase/environment.hpp"
#include "../openmw/mwbase/world.hpp"
#include "../openmw/mwmechanics/creaturestats.hpp"
#include "../openmw/mwmechanics/movement.hpp"
#include "../openmw/mwworld/cellstore.hpp"
#include "../openmw/mwworld/class.hpp"
#include "../openmw/mwworld/ptr.hpp"

namespace OMWServer
{
    namespace
    {
        constexpr float arrivalRadius = 256.f;
        constexpr float stuckInterval = 3.f; // seconds
        constexpr float stuckDistance = 64.f;
        constexpr float unstickStep = 384.f;

        void keepAlive(const MWWorld::Ptr& actor)
        {
            MWMechanics::CreatureStats& stats = actor.getClass().getCreatureStats(actor);
            if (stats.isDead())
                return;
            MWMechanics::DynamicStat<float> health = stats.getHealth();
            health.setCurrent(health.getModified());
            stats.setHealth(health);
            MWMechanics::DynamicStat<float> fatigue = stats.getFatigue();
            fatigue.setCurrent(fatigue.getModified());
            stats.setFatigue(fatigue);
        }
    }

    bool TestWalker::findRoute(const std::string& name, Route& route)
    {
        // Exterior coordinates, 8192 units per cell
        if (name == "seyda-neen-balmora")
        {
            route.mName = name;
            route.mStartCell = "Seyda Neen";
            route.mWaypoints = {
                { -10200.f, -70300.f },
                { -6500.f, -64500.f },
                { 300.f, -57600.f },
                { -2500.f, -44000.f },
                { -8500.f, -30000.f },
                { -15500.f, -20000.f },
                { -20500.f, -12500.f },
            };
            return true;
        }
        return false;
    }

    TestWalker::Route TestWalker::makeLoop(std::string name, const osg::Vec2f& start, float side)
    {
        Route route;
        route.mName = std::move(name);
        route.mWaypoints = {
            start + osg::Vec2f(side, 0.f),
            start + osg::Vec2f(side, side),
            start + osg::Vec2f(0.f, side),
            start,
        };
        route.mLoop = true;
        return route;
    }

    TestWalker::TestWalker(std::string label, Route route, ActorSource actor)
        : mLabel(std::move(label))
        , mRoute(std::move(route))
        , mActor(std::move(actor))
    {
    }

    void TestWalker::reportStatus() const
    {
        const MWWorld::Ptr actor = mActor();
        if (actor.isEmpty() || !actor.isInCell())
        {
            Log(Debug::Info) << "walker " << mLabel << ": not in a cell";
            return;
        }
        const osg::Vec3f position = actor.getRefData().getPosition().asVec3();
        const MWWorld::Cell& cell = *actor.getCell()->getCell();
        Log(Debug::Info) << "walker " << mLabel << ": at (" << static_cast<int>(position.x()) << ", "
                         << static_cast<int>(position.y()) << ", " << static_cast<int>(position.z()) << ") in cell ("
                         << cell.getGridX() << ", " << cell.getGridY() << "), waypoint " << mNext << ", laps "
                         << mLaps << ", unstick teleports " << mTeleports
                         << (actor.getClass().getCreatureStats(actor).isDead() ? ", DEAD" : "");
    }

    void TestWalker::update(float dt)
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        const MWWorld::Ptr actor = mActor();
        if (mFinished || actor.isEmpty() || !actor.isInCell() || !actor.getCell()->isExterior())
            return;

        keepAlive(actor);

        MWMechanics::Movement& movement = actor.getClass().getMovementSettings(actor);
        const osg::Vec3f position = actor.getRefData().getPosition().asVec3();
        const osg::Vec2f here(position.x(), position.y());

        while (mNext < mRoute.mWaypoints.size() && (mRoute.mWaypoints[mNext] - here).length() < arrivalRadius)
        {
            Log(Debug::Info) << "walker " << mLabel << ": reached waypoint " << mNext << " of " << mRoute.mName;
            ++mNext;
            if (mNext >= mRoute.mWaypoints.size() && mRoute.mLoop)
            {
                mNext = 0;
                ++mLaps;
                break;
            }
        }
        if (mNext >= mRoute.mWaypoints.size())
        {
            mFinished = true;
            movement.mPosition[1] = 0;
            Log(Debug::Info) << "walker " << mLabel << ": finished " << mRoute.mName << " with " << mTeleports
                             << " unstick teleports";
            return;
        }

        const osg::Vec2f toTarget = mRoute.mWaypoints[mNext] - here;
        const float yaw = std::atan2(toTarget.x(), toTarget.y());
        world.rotateObject(actor, osg::Vec3f(0.f, 0.f, yaw), MWBase::RotationFlag_none);

        movement.mPosition[0] = 0;
        movement.mPosition[1] = 1;
        movement.mPosition[2] = 0;
        actor.getClass().getCreatureStats(actor).setMovementFlag(MWMechanics::CreatureStats::Flag_Run, true);

        // The engine's movement can wedge on rocks and fences; step past them
        if (!mHasMark)
        {
            mProgressMark = here;
            mHasMark = true;
        }
        mProgressTimer += dt;
        if (mProgressTimer < stuckInterval)
            return;
        mProgressTimer = 0;
        if ((here - mProgressMark).length() < stuckDistance)
        {
            osg::Vec2f direction = toTarget;
            direction.normalize();
            // Farther and higher each try, since physics puts an actor that lands in geometry back
            ++mConsecutiveStuck;
            const float reach = unstickStep * static_cast<float>(mConsecutiveStuck);
            const osg::Vec2f step = here + direction * reach;
            const float ground = world.getTerrainHeightAt(
                osg::Vec3f(step.x(), step.y(), 0.f), actor.getCell()->getCell()->getWorldSpace());
            const osg::Vec3f target(step.x(), step.y(), std::max(ground, position.z()) + 128.f + reach);
            // Like SetPos: moveObjectBy also moves the physics body, or the next step puts it back
            world.moveObjectBy(actor, target - position, false);
            ++mTeleports;
            Log(Debug::Verbose) << "walker " << mLabel << ": stuck at (" << position.x() << ", " << position.y()
                                << "), stepped " << reach;
        }
        else
            mConsecutiveStuck = 0;
        mProgressMark = here;
    }
}
