#ifndef OPENMW_SERVER_REMOTEPLAYERS_H
#define OPENMW_SERVER_REMOTEPLAYERS_H

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <components/esm/exteriorcelllocation.hpp>
#include <components/esm/position.hpp>
#include <components/esm3/cellref.hpp>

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

        bool isPlaced(Id id) const;

        void remove(Id id);

        /// Empty if not placed or not in a cell
        MWWorld::Ptr find(Id id) const;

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
        };

        void place(Body& body);
        void publishGrids();
        const Body* get(Id id) const;

        std::vector<Body> mBodies;
        Id mNextId = 1;
        ESM::RefId mStartClass;
    };
}

#endif
