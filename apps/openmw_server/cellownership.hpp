#ifndef OPENMW_SERVER_CELLOWNERSHIP_H
#define OPENMW_SERVER_CELLOWNERSHIP_H

#include <cstddef>
#include <map>
#include <string>
#include <vector>

#include <components/esm/refid.hpp>

namespace OMWServer
{
    /// Which process owns each cell; only the owner changes it, so the world can later split
    /// across region servers. With one server this process owns every active cell.
    class CellOwnership
    {
    public:
        explicit CellOwnership(std::string processId);

        struct Changes
        {
            std::size_t mClaimed = 0;
            std::size_t mReleased = 0;
        };

        Changes update(const std::vector<ESM::RefId>& activeCells);

        /// nullptr if unowned
        const std::string* ownerOf(const ESM::RefId& cell) const;

        /// Every active cell has exactly one owner and no unloaded cell is held
        bool verify(const std::vector<ESM::RefId>& activeCells) const;

        std::size_t ownedCount() const { return mOwners.size(); }
        const std::string& processId() const { return mProcessId; }

    private:
        std::string mProcessId;
        std::map<ESM::RefId, std::string> mOwners;
    };
}

#endif
