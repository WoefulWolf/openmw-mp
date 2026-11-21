#ifndef OPENMW_SERVER_REMOTEPLAYERS_H
#define OPENMW_SERVER_REMOTEPLAYERS_H

#include <optional>
#include <string>
#include <vector>

#include <components/esm/exteriorcelllocation.hpp>
#include <components/esm3/cellref.hpp>

#include "../openmw/mwworld/ptr.hpp"

namespace OMWServer
{
    /// Bodies of players other than the engine's own, each with its own 3x3 grid of active cells
    class RemotePlayers
    {
    public:
        struct Body
        {
            std::string mName;
            ESM::RefNum mRefNum;
            std::optional<ESM::ExteriorCellLocation> mGridCenter;
        };

        /// At a town name, as for --start. Throws if unknown
        ESM::RefNum spawn(const std::string& name, const std::string& location);

        /// Empty if not in a cell
        MWWorld::Ptr find(ESM::RefNum refNum) const;

        /// Recentres each body's grid as the engine does for the player
        void updateGrids();

        const std::vector<Body>& bodies() const { return mBodies; }

    private:
        void publishGrids();

        std::vector<Body> mBodies;
    };
}

#endif
