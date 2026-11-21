#include "cellownership.hpp"

#include <algorithm>
#include <set>

namespace OMWServer
{
    CellOwnership::CellOwnership(std::string processId)
        : mProcessId(std::move(processId))
    {
    }

    CellOwnership::Changes CellOwnership::update(const std::vector<ESM::RefId>& activeCells)
    {
        Changes changes;
        const std::set<ESM::RefId> active(activeCells.begin(), activeCells.end());

        for (auto it = mOwners.begin(); it != mOwners.end();)
        {
            if (active.contains(it->first) || it->second != mProcessId)
            {
                ++it;
                continue;
            }
            it = mOwners.erase(it);
            ++changes.mReleased;
        }

        for (const ESM::RefId& cell : active)
        {
            if (mOwners.emplace(cell, mProcessId).second)
                ++changes.mClaimed;
        }
        return changes;
    }

    const std::string* CellOwnership::ownerOf(const ESM::RefId& cell) const
    {
        const auto it = mOwners.find(cell);
        return it == mOwners.end() ? nullptr : &it->second;
    }

    bool CellOwnership::verify(const std::vector<ESM::RefId>& activeCells) const
    {
        const bool allOwned = std::all_of(activeCells.begin(), activeCells.end(),
            [&](const ESM::RefId& cell) { return ownerOf(cell) != nullptr; });
        return allOwned && mOwners.size() == std::set<ESM::RefId>(activeCells.begin(), activeCells.end()).size();
    }
}
