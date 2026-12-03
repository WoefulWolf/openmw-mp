#include "remoteplayers.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <stdexcept>

#include <components/debug/debuglog.hpp>
#include <components/detournavigator/navigator.hpp>
#include <components/detournavigator/guardednavmeshcacheitem.hpp>
#include <components/misc/guarded.hpp>
#include <components/detournavigator/navmeshcacheitem.hpp>
#include <components/detournavigator/stats.hpp>
#include <components/esm/util.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadnpc.hpp>

#include "../openmw/mwbase/environment.hpp"
#include "../openmw/mwbase/world.hpp"
#include "../openmw/mwmechanics/creaturestats.hpp"
#include "../openmw/mwworld/class.hpp"
#include "../openmw/mwworld/cellstore.hpp"
#include "../openmw/mwworld/esmstore.hpp"
#include "../openmw/mwworld/manualref.hpp"
#include "../openmw/mwworld/scene.hpp"
#include "../openmw/mwworld/worldmodel.hpp"

namespace OMWServer
{
    namespace
    {
        // As MWWorld::Scene does for the player: recentre past half a cell plus this
        constexpr float cellLoadingThreshold = 1024.f;
    }

    RemotePlayers::Id RemotePlayers::requestSpawn(const std::string& name, const std::string& location)
    {
        ESM::Position position{};
        // "x,y,z" is an exact exterior position; otherwise a town or cell, at its marker or centre
        float exact[3];
        int read = 0;
        if (std::sscanf(location.c_str(), "%f,%f,%f%n", &exact[0], &exact[1], &exact[2], &read) == 3
            && read == static_cast<int>(location.size()))
            std::copy(std::begin(exact), std::end(exact), position.pos);
        else if (MWBase::Environment::get().getWorld()->findExteriorPosition(location, position).empty())
            throw std::runtime_error("Unknown exterior location for a remote player: " + location);

        Body body;
        body.mId = mNextId++;
        body.mName = name;
        body.mSpawnPosition = position;
        body.mGridCenter = ESM::positionToExteriorCellLocation(
            position.pos[0], position.pos[1], ESM::Cell::sDefaultWorldspaceId);
        mBodies.push_back(std::move(body));
        publishGrids();
        Log(Debug::Info) << "Remote player " << name << " is joining at " << location;
        return mBodies.back().mId;
    }

    RemotePlayers::Id RemotePlayers::requestReturn(const std::string& name, const ESM::NPC& record,
        const ESM::Position& position, const std::optional<ESM::RefId>& interior)
    {
        Body body;
        body.mId = mNextId++;
        body.mName = name;
        body.mSpawnPosition = position;
        body.mRecord = record;
        if (interior)
            body.mInterior = interior;
        else
            body.mGridCenter = ESM::positionToExteriorCellLocation(
                position.pos[0], position.pos[1], ESM::Cell::sDefaultWorldspaceId);
        mBodies.push_back(std::move(body));
        publishGrids();
        Log(Debug::Info) << "Remote player " << name << " is returning";
        return mBodies.back().mId;
    }

    MWWorld::CellStore& RemotePlayers::spawnCell(const Body& body) const
    {
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        return body.mInterior ? worldModel.getCell(*body.mInterior) : worldModel.getExterior(*body.mGridCenter);
    }

    namespace
    {
        constexpr auto cellsAroundTimeout = std::chrono::seconds(10);
        constexpr float teleportDistance = 1024.f; // further in one tick is no walk

        bool cellsAroundLoaded(const ESM::ExteriorCellLocation& center)
        {
            const MWWorld::Store<ESM::Cell>& cells = MWBase::Environment::get().getESMStore()->get<ESM::Cell>();
            MWWorld::WorldModel& model = *MWBase::Environment::get().getWorldModel();
            MWWorld::Scene& scene = *MWBase::Environment::get().getWorldScene();
            for (int dx = -1; dx <= 1; ++dx)
                for (int dy = -1; dy <= 1; ++dy)
                    if (cells.search(center.mX + dx, center.mY + dy) != nullptr
                        && !scene.isCellActive(
                            model.getExterior({ center.mX + dx, center.mY + dy, center.mWorldspace }, false)))
                        return false;
            return true;
        }

        // The grid's centre moves once the body is past its centre cell by the threshold, as stock's
        ESM::ExteriorCellLocation gridFor(
            const std::optional<ESM::ExteriorCellLocation>& center, const osg::Vec3f& position, ESM::RefId worldspace)
        {
            if (center && center->mWorldspace == worldspace)
            {
                const osg::Vec2f middle = ESM::indexToPosition(*center, true);
                const float distance
                    = std::max(std::abs(middle.x() - position.x()), std::abs(middle.y() - position.y()));
                if (distance <= ESM::getCellSize(worldspace) / 2 + cellLoadingThreshold)
                    return *center;
            }
            return ESM::positionToExteriorCellLocation(position.x(), position.y(), worldspace);
        }
    }

    bool RemotePlayers::holdAdjust(const MWWorld::Ptr& ptr)
    {
        if (!ptr.isInCell() || !ptr.getCell()->isExterior())
            return false;
        const ESM::RefNum refNum = ptr.getCellRef().getRefNum();
        for (Body& body : mBodies)
        {
            if (body.mRefNum != refNum)
                continue;
            if (body.mLettingGo)
                return false;
            if (body.mHold)
            {
                body.mHold->mAt = ptr.getRefData().getPosition().asVec3(); // moved again
                return true;
            }
            if (cellsAroundLoaded(gridFor(body.mGridCenter, ptr.getRefData().getPosition().asVec3(),
                    ptr.getCell()->getCell()->getWorldSpace())))
                return false;
            body.mHold = Body::Hold{ ptr.getRefData().getPosition().asVec3(), std::chrono::steady_clock::now() };
            return true;
        }
        return false;
    }

    void RemotePlayers::updateHold(Body& body, const MWWorld::Ptr& ptr)
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        const osg::Vec3f position = ptr.getRefData().getPosition().asVec3();
        // Measured from where it is held, so a second move (a respawn's, after the shrine) is the new spot
        const std::optional<osg::Vec3f> from = body.mHold ? std::optional(body.mHold->mAt) : body.mLastSpot;
        const bool jumped = from && (position - *from).length() > teleportDistance;
        body.mLastSpot = position;
        // The cells this body's grid loads (update() moved it already)
        const ESM::ExteriorCellLocation grid
            = gridFor(body.mGridCenter, position, ptr.getCell()->getCell()->getWorldSpace());
        if (jumped && (body.mHold || !cellsAroundLoaded(grid)))
            body.mHold = Body::Hold{ position, std::chrono::steady_clock::now() };
        if (!body.mHold)
            return;
        const auto waited = std::chrono::steady_clock::now() - body.mHold->mSince;
        const bool ready = cellsAroundLoaded(grid);
        if (!ready && waited < cellsAroundTimeout)
        {
            // No gravity while collision is off; kept where it arrived
            world.setActorCollisionMode(ptr, false, false);
            if ((position - body.mHold->mAt).length2() > 1.f)
                world.moveObject(ptr, body.mHold->mAt);
            return;
        }
        const osg::Vec3f at = body.mHold->mAt;
        body.mHold.reset();
        body.mLettingGo = true;
        const MWWorld::Ptr moved = world.moveObject(ptr, at);
        world.setActorCollisionMode(moved, true, true);
        world.adjustPosition(moved, false);
        body.mLettingGo = false;
        body.mLastSpot = moved.getRefData().getPosition().asVec3();
        const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(waited).count();
        if (ready)
            Log(Debug::Info) << "Remote player " << body.mName << " waited " << ms << " ms for the cells around";
        else
            Log(Debug::Warning) << "Remote player " << body.mName << " let go before the cells around loaded";
    }

    bool RemotePlayers::readyToPlace(Body& body) const
    {
        MWWorld::Scene& scene = *MWBase::Environment::get().getWorldScene();
        if (!scene.isCellActive(spawnCell(body)))
            return false;
        if (!body.mGridCenter)
            return true;
        // What it stood on may belong to a neighbouring cell (a large rock); placing before that loads drops it
        // through to the ground
        const auto now = std::chrono::steady_clock::now();
        if (!body.mWaitingSince)
            body.mWaitingSince = now;
        if (now - *body.mWaitingSince > cellsAroundTimeout)
        {
            Log(Debug::Warning) << "Remote player " << body.mName << " placed before the cells around it loaded";
            return true;
        }
        return cellsAroundLoaded(*body.mGridCenter);
    }

    void RemotePlayers::place(Body& body)
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        MWWorld::ESMStore& store = world.getStore();
        ESM::NPC record = body.mRecord ? *body.mRecord : *store.get<ESM::NPC>().find(ESM::RefId::stringRefId("player"));
        record.mName = body.mName;
        // Own record: ESMStore::insert with the player's id overwrites the player, and Lua treats
        // that id as the player, so actor scripts never run and hits never land.
        record.mId = ESM::RefId();
        if (!mStartClass.empty() && !body.mRecord)
        {
            record.mClass = mStartClass;
            record.mFlags |= ESM::NPC::Autocalc;
            record.mNpdtType = ESM::NPC::NPC_WITH_AUTOCALCULATED_STATS;
            record.mNpdt.mLevel = 1;
        }
        const ESM::NPC* created = store.insert(record);
        mBodyRecords.insert(created->mId); // before it enters the scene, where its Lua scripts start

        MWWorld::CellStore& cell = spawnCell(body);
        MWWorld::ManualRef ref(store, created->mId);
        const MWWorld::Ptr placed = world.placeObject(ref.getPtr(), &cell, body.mSpawnPosition);
        world.addRemotePlayer(placed);
        placed.getClass().getCreatureStats(placed).recalculateMagicka(); // as a player's, now it is one
        body.mRefNum = placed.getCellRef().getRefNum();
        body.mRecord.reset();
        Log(Debug::Info) << "Remote player " << body.mName << " placed in " << cell.getCell()->getId();
    }

    const RemotePlayers::Body* RemotePlayers::get(Id id) const
    {
        const auto it = std::find_if(mBodies.begin(), mBodies.end(), [&](const Body& body) { return body.mId == id; });
        return it == mBodies.end() ? nullptr : &*it;
    }

    bool RemotePlayers::isPlaced(Id id) const
    {
        const Body* body = get(id);
        return body != nullptr && body->mRefNum.has_value();
    }

    void RemotePlayers::remove(Id id)
    {
        const auto it = std::find_if(mBodies.begin(), mBodies.end(), [&](const Body& body) { return body.mId == id; });
        if (it == mBodies.end())
            return;
        const MWWorld::Ptr ptr = find(id);
        if (!ptr.isEmpty())
        {
            MWBase::World& world = *MWBase::Environment::get().getWorld();
            world.removeRemotePlayer(ptr);
            world.deleteObject(ptr);
        }
        Log(Debug::Info) << "Remote player " << it->mName << " removed";
        mBodies.erase(it);
        publishGrids();
    }

    bool RemotePlayers::isBody(const ESM::RefNum& refNum) const
    {
        return std::any_of(
            mBodies.begin(), mBodies.end(), [&](const Body& body) { return body.mRefNum == refNum; });
    }

    MWWorld::Ptr RemotePlayers::find(Id id) const
    {
        const Body* body = get(id);
        if (body == nullptr || !body->mRefNum)
            return {};
        MWWorld::Ptr ptr = MWBase::Environment::get().getWorldModel()->getPtr(*body->mRefNum);
        if (ptr.isEmpty() || !ptr.isInCell())
            return {};
        return ptr;
    }

    std::optional<ESM::RefId> RemotePlayers::interior(Id id) const
    {
        const Body* body = get(id);
        return body == nullptr ? std::nullopt : body->mInterior;
    }

    std::optional<ESM::ExteriorCellLocation> RemotePlayers::gridCenter(Id id) const
    {
        const Body* body = get(id);
        return body == nullptr ? std::nullopt : body->mGridCenter;
    }

    void RemotePlayers::update()
    {
        MWWorld::Scene& scene = *MWBase::Environment::get().getWorldScene();
        bool changed = false;
        for (Body& body : mBodies)
        {
            if (!body.mRefNum)
            {
                if (readyToPlace(body))
                    place(body);
                continue;
            }
            const MWWorld::Ptr ptr = find(body.mId);
            if (ptr.isEmpty())
            {
                changed |= body.mGridCenter.has_value() || body.mInterior.has_value();
                body.mGridCenter.reset();
                body.mInterior.reset();
                continue;
            }
            if (!ptr.getCell()->isExterior())
            {
                body.mLastSpot.reset();
                // The interior stays loaded; a teleported body enters the scene with it
                const ESM::RefId cell = ptr.getCell()->getCell()->getId();
                if (body.mInterior != cell)
                {
                    body.mInterior = cell;
                    body.mGridCenter.reset();
                    changed = true;
                }
                continue;
            }
            if (body.mInterior)
            {
                body.mInterior.reset();
                body.mGridCenter.reset();
                changed = true;
            }
            // A teleport centres the grid on where it lands, as stock's; only walking keeps the old centre
            const osg::Vec3f position = ptr.getRefData().getPosition().asVec3();
            const std::optional<osg::Vec3f> from = body.mHold ? std::optional(body.mHold->mAt) : body.mLastSpot;
            const bool jumped = from && (position - *from).length() > teleportDistance;
            const ESM::ExteriorCellLocation grid = gridFor(
                jumped ? std::nullopt : body.mGridCenter, position, ptr.getCell()->getCell()->getWorldSpace());
            if (body.mGridCenter != grid)
            {
                body.mGridCenter = grid;
                changed = true;
            }
            updateHold(body, ptr);
        }
        if (changed)
            publishGrids();
        updateNavigator();
    }

    void RemotePlayers::updateNavigator()
    {
        // Navmesh around each player outside, sharing tiles
        std::vector<osg::Vec3f> centres;
        for (const Body& body : mBodies)
        {
            const MWWorld::Ptr ptr = find(body.mId);
            if (!ptr.isEmpty() && ptr.getCell()->isExterior()
                && ptr.getCell()->getCell()->getWorldSpace() == ESM::Cell::sDefaultWorldspaceId)
                centres.push_back(ptr.getRefData().getPosition().asVec3());
        }
        DetourNavigator::Navigator& navigator = *MWBase::Environment::get().getWorld()->getNavigator();
        {
            const auto start = std::chrono::steady_clock::now();
            const DetourNavigator::ScopedUpdateGuard guard = navigator.makeUpdateGuard();
            navigator.setCentres(ESM::Cell::sDefaultWorldspaceId, centres, guard.get());
            const auto spent = std::chrono::steady_clock::now() - start;
            if (spent > std::chrono::milliseconds(2))
                Log(Debug::Info) << "Navmesh: moving its centres took "
                                 << std::chrono::duration_cast<std::chrono::microseconds>(spent).count() << " us";
        }

        const auto now = std::chrono::steady_clock::now();
        if (centres.empty() || now - mNavigatorLogged < std::chrono::seconds(10))
            return;
        mNavigatorLogged = now;
        std::size_t tiles = 0;
        for (const auto& [agent, navMesh] : navigator.getNavMeshes())
            navMesh->lockConst()->forEachTilePosition([&](const auto&) { ++tiles; });
        const DetourNavigator::Stats stats = navigator.getStats();
        Log(Debug::Info) << "Navmesh: " << centres.size() << " players outside; " << tiles << " tiles for "
                         << navigator.getNavMeshes().size() << " kinds of actor, " << stats.mUpdater.mJobs
                         << " jobs waiting; " << stats.mRecast.mObjects << " objects, " << stats.mRecast.mHeightfields
                         << " heightfields";
    }

    void RemotePlayers::publishGrids()
    {
        std::vector<ESM::ExteriorCellLocation> centers;
        std::vector<ESM::RefId> interiors;
        for (const Body& body : mBodies)
        {
            if (body.mGridCenter)
                centers.push_back(*body.mGridCenter);
            if (body.mInterior)
                interiors.push_back(*body.mInterior);
        }
        MWBase::Environment::get().getWorldScene()->setRemoteCells(std::move(centers), std::move(interiors));
    }
}
