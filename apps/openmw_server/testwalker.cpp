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

    TestWalker::TestWalker(Route route)
        : mRoute(std::move(route))
    {
    }

    void TestWalker::reportStatus() const
    {
        MWWorld::Ptr player = MWBase::Environment::get().getWorld()->getPlayerPtr();
        if (player.isEmpty() || !player.isInCell())
            return;
        const osg::Vec3f position = player.getRefData().getPosition().asVec3();
        const MWWorld::Cell& cell = *player.getCell()->getCell();
        Log(Debug::Info) << "walker: at (" << static_cast<int>(position.x()) << ", " << static_cast<int>(position.y())
                         << ", " << static_cast<int>(position.z()) << ") in cell (" << cell.getGridX() << ", "
                         << cell.getGridY() << "), heading for waypoint " << mNext << ", unstick teleports "
                         << mTeleports
                         << (player.getClass().getCreatureStats(player).isDead() ? ", DEAD" : "");
    }

    void TestWalker::update(float dt)
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        MWWorld::Ptr player = world.getPlayerPtr();
        if (mFinished || player.isEmpty() || !player.isInCell() || !player.getCell()->isExterior())
            return;

        MWMechanics::Movement& movement = player.getClass().getMovementSettings(player);
        const osg::Vec3f position = player.getRefData().getPosition().asVec3();
        const osg::Vec2f here(position.x(), position.y());

        while (mNext < mRoute.mWaypoints.size() && (mRoute.mWaypoints[mNext] - here).length() < arrivalRadius)
        {
            Log(Debug::Info) << "walker: reached waypoint " << mNext << " of " << mRoute.mName;
            ++mNext;
        }
        if (mNext >= mRoute.mWaypoints.size())
        {
            mFinished = true;
            movement.mPosition[1] = 0;
            Log(Debug::Info) << "walker: finished " << mRoute.mName << " with " << mTeleports << " unstick teleports";
            return;
        }

        const osg::Vec2f toTarget = mRoute.mWaypoints[mNext] - here;
        const float yaw = std::atan2(toTarget.x(), toTarget.y());
        world.rotateObject(player, osg::Vec3f(0.f, 0.f, yaw), MWBase::RotationFlag_none);

        movement.mPosition[0] = 0;
        movement.mPosition[1] = 1;
        movement.mPosition[2] = 0;
        player.getClass().getCreatureStats(player).setMovementFlag(MWMechanics::CreatureStats::Flag_Run, true);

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
                osg::Vec3f(step.x(), step.y(), 0.f), player.getCell()->getCell()->getWorldSpace());
            const osg::Vec3f target(step.x(), step.y(), std::max(ground, position.z()) + 128.f + reach);
            // As SetPos does: moveObject alone leaves the physics body behind
            const MWWorld::Ptr moved = world.moveObjectBy(player, target - position, false);
            ++mTeleports;
            const osg::Vec3f after = moved.getRefData().getPosition().asVec3();
            Log(Debug::Info) << "walker: stuck at (" << position.x() << ", " << position.y() << ", " << position.z()
                             << "), stepped to (" << target.x() << ", " << target.y() << ", " << target.z() << "), now ("
                             << after.x() << ", " << after.y() << ", " << after.z() << ")";
        }
        else
            mConsecutiveStuck = 0;
        mProgressMark = here;
    }
}
