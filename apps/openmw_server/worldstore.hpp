#ifndef OPENMW_SERVER_WORLDSTORE_H
#define OPENMW_SERVER_WORLDSTORE_H

#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace MWWorld
{
    class CellStore;
    struct LiveCellRefBase;
}

namespace OMWServer
{
    std::string cellKey(const MWWorld::CellStore& cell);

    /// Cell state as a savegame writes it, minus the references skip matches
    std::vector<std::byte> encodeCell(MWWorld::CellStore& cell, const std::vector<std::string>& contentFiles,
        const std::function<bool(const MWWorld::LiveCellRefBase&)>& skip);

    /// Throws if the data can't be read
    void restoreCell(std::span<const std::byte> data, const std::vector<std::string>& contentFiles);

    /// Game time and crime ids
    std::vector<std::byte> encodeWorld(const std::vector<std::string>& contentFiles);
    void restoreWorld(std::span<const std::byte> data, const std::vector<std::string>& contentFiles);
}

#endif
