#ifndef OPENMW_SERVER_CHARACTERSTORE_H
#define OPENMW_SERVER_CHARACTERSTORE_H

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <components/esm/position.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/esm3/npcstate.hpp>

#include "../openmw/mwworld/ptr.hpp"

namespace OMWServer
{
    class Story;

    /// NPC record and savegame NPC state, kept between visits
    struct StoredCharacter
    {
        ESM::NPC mRecord;
        std::shared_ptr<ESM::NpcState> mState; // Not copyable, so shared
        std::optional<ESM::RefId> mInterior;

        const ESM::Position& position() const { return mState->mPosition; }
    };

    StoredCharacter captureCharacter(const MWWorld::Ptr& body);

    /// A small save file: NPC record, character state, then the story if given
    std::vector<std::byte> encodeCharacter(
        const StoredCharacter& character, const std::vector<std::string>& contentFiles, const Story* story);

    /// Throws if this build can't read the data. Fills story if given.
    StoredCharacter decodeCharacter(
        std::span<const std::byte> data, const std::vector<std::string>& contentFiles, Story* story);
}

#endif
