#ifndef OPENMW_SERVER_REMOTEPLAYERS_H
#define OPENMW_SERVER_REMOTEPLAYERS_H

#include <chrono>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <components/esm/exteriorcelllocation.hpp>
#include <components/esm/position.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/loadnpc.hpp>

#include "../openmw/mwworld/ptr.hpp"

namespace OMWServer
{
    /// Bodies of the other players. Each is an actor registered with World::addRemotePlayer,
    /// with its own 3x3 grid. Its cells load like any grid change, so joining doesn't stall the tick.
    class RemotePlayers
    {
    public:
        using Id = std::uint32_t;

        /// At a named exterior location, as for --start. Throws if unknown.
        Id requestSpawn(const std::string& name, const std::string& location);

        /// Places a returning character where it left, built from its own record
        Id requestReturn(const std::string& name, const ESM::NPC& record, const ESM::Position& position,
            const std::optional<ESM::RefId>& interior);

        bool isPlaced(Id id) const;

        void remove(Id id);

        /// Empty if not placed or not in a cell
        MWWorld::Ptr find(Id id) const;

        /// Bodies are saved with their character, not the cell
        bool isBody(const ESM::RefNum& refNum) const;
        /// Each body has its own record; also true while it's being placed
        bool isBodyRecord(const ESM::RefId& id) const { return mBodyRecords.contains(id); }

        std::optional<ESM::RefId> interior(Id id) const;

        std::optional<ESM::ExteriorCellLocation> gridCenter(Id id) const;

        /// New bodies are level 1 in this class with engine stats; empty keeps the record's own
        void setStartClass(const ESM::RefId& classId) { mStartClass = classId; }

        /// Places loaded bodies and recentres grids like the engine does for the player. Once per tick.
        void update();

    private:
        struct Body
        {
            Id mId;
            std::string mName;
            std::optional<ESM::RefNum> mRefNum; // set once placed
            ESM::Position mSpawnPosition;
            std::optional<ESM::ExteriorCellLocation> mGridCenter; // outside
            std::optional<ESM::RefId> mInterior; // inside
            std::optional<ESM::NPC> mRecord; // a returning character's own
            std::optional<std::chrono::steady_clock::time_point> mWaitingSince; // for the cells around
        };

        void place(Body& body);
        MWWorld::CellStore& spawnCell(const Body& body) const;
        bool readyToPlace(Body& body) const;
        void publishGrids();
        void updateNavigator();
        const Body* get(Id id) const;

        std::vector<Body> mBodies;
        std::set<ESM::RefId> mBodyRecords;
        Id mNextId = 1;
        ESM::RefId mStartClass;
        std::chrono::steady_clock::time_point mNavigatorLogged;
    };
}

#endif
