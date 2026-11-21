#include "remoteplayers.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include <components/debug/debuglog.hpp>
#include <components/esm/util.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadnpc.hpp>

#include "../openmw/mwbase/environment.hpp"
#include "../openmw/mwbase/world.hpp"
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

    ESM::RefNum RemotePlayers::spawn(const std::string& name, const std::string& location)
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        ESM::Position position;
        if (world.findExteriorPosition(location, position).empty())
            throw std::runtime_error("Unknown exterior location for a remote player: " + location);

        const ESM::ExteriorCellLocation cellLocation = ESM::positionToExteriorCellLocation(
            position.pos[0], position.pos[1], ESM::Cell::sDefaultWorldspaceId);

        // Its cell must be active first, or the body lands outside the scene
        mBodies.push_back(Body{ name, {}, cellLocation });
        publishGrids();

        MWWorld::ESMStore& store = world.getStore();
        ESM::NPC record = *store.get<ESM::NPC>().find(ESM::RefId::stringRefId("player"));
        record.mName = name;
        const ESM::NPC* created = store.insert(record);

        MWWorld::CellStore& cell = MWBase::Environment::get().getWorldModel()->getExterior(cellLocation);
        MWWorld::ManualRef ref(store, created->mId);
        const MWWorld::Ptr placed = world.placeObject(ref.getPtr(), &cell, position);
        world.addRemotePlayer(placed);
        mBodies.back().mRefNum = placed.getCellRef().getRefNum();
        Log(Debug::Info) << "Remote player " << name << " joined at " << location << " (" << cellLocation.mX << ", "
                         << cellLocation.mY << ")";
        return mBodies.back().mRefNum;
    }

    MWWorld::Ptr RemotePlayers::find(ESM::RefNum refNum) const
    {
        MWWorld::Ptr ptr = MWBase::Environment::get().getWorldModel()->getPtr(refNum);
        if (ptr.isEmpty() || !ptr.isInCell())
            return {};
        return ptr;
    }

    void RemotePlayers::updateGrids()
    {
        bool changed = false;
        for (Body& body : mBodies)
        {
            const MWWorld::Ptr ptr = find(body.mRefNum);
            if (ptr.isEmpty() || !ptr.getCell()->isExterior())
            {
                changed |= body.mGridCenter.has_value();
                body.mGridCenter.reset();
                continue;
            }
            const osg::Vec3f position = ptr.getRefData().getPosition().asVec3();
            const ESM::RefId worldspace = ptr.getCell()->getCell()->getWorldSpace();
            if (body.mGridCenter && body.mGridCenter->mWorldspace == worldspace)
            {
                const osg::Vec2f center = ESM::indexToPosition(*body.mGridCenter, true);
                const float distance
                    = std::max(std::abs(center.x() - position.x()), std::abs(center.y() - position.y()));
                if (distance <= ESM::getCellSize(worldspace) / 2 + cellLoadingThreshold)
                    continue;
            }
            body.mGridCenter = ESM::positionToExteriorCellLocation(position.x(), position.y(), worldspace);
            changed = true;
        }
        if (changed)
            publishGrids();
    }

    void RemotePlayers::publishGrids()
    {
        std::vector<ESM::ExteriorCellLocation> centers;
        for (const Body& body : mBodies)
        {
            if (body.mGridCenter)
                centers.push_back(*body.mGridCenter);
        }
        MWBase::Environment::get().getWorldScene()->setRemoteGridCenters(std::move(centers));
    }
}
