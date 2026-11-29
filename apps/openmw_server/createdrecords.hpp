#ifndef OPENMW_SERVER_CREATEDRECORDS_H
#define OPENMW_SERVER_CREATEDRECORDS_H

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace OMWServer
{
    /// Records the game makes as it runs (a spell made, an enchanted item, a potion brewed), each packed as a small
    /// save so the world keeps them and clients read them as a savegame's
    class CreatedRecords
    {
    public:
        /// Marks where the engine's next generated ids start
        void begin();

        /// The records made since begin(), by storage key
        std::vector<std::pair<std::string, std::vector<std::byte>>> takeNew();

        /// The next generated id, as a save's dynamic counter
        static std::vector<std::byte> counter();

        /// Reads packed records into the store; rebuildIdsIndex() after a batch
        static void apply(std::span<const std::byte> data);

        /// The store's dynamic counter is at least this
        static void raiseCounter(std::uint64_t next);

    private:
        std::uint64_t mFrom = 0;
    };
}

#endif
