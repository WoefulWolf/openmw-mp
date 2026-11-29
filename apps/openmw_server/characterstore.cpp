#include "characterstore.hpp"

#include <stdexcept>

#include <components/esm/defs.hpp>
#include <components/esm/fourcc.hpp>
#include <components/esm3/loadspel.hpp>

#include "../openmw/mwworld/cellstore.hpp"
#include "../openmw/mwmechanics/creaturestats.hpp"
#include "../openmw/mwmechanics/spells.hpp"
#include "../openmw/mwworld/class.hpp"
#include "../openmw/mwworld/livecellref.hpp"

#include "savefile.hpp"
#include "story.hpp"

namespace OMWServer
{
    namespace
    {
        // Follows the NPC record: interior, then NPC state as a savegame writes it
        constexpr std::uint32_t recordCharacter = ESM::fourCC("MPCH");
    }

    StoredCharacter captureCharacter(const MWWorld::Ptr& body)
    {
        StoredCharacter character;
        character.mRecord = *body.get<ESM::NPC>()->mBase;
        character.mState = std::make_shared<ESM::NpcState>();
        character.mState->blank();
        body.getClass().writeAdditionalState(body, *character.mState);
        // Every spell it knows: stock leaves out those of the base record, and an autocalculated record (a start
        // class) keeps learned spells in that list, which it builds again without them
        std::vector<ESM::RefId>& spells = character.mState->mCreatureStats.mSpells.mSpells;
        spells.clear();
        for (const ESM::Spell* spell : body.getClass().getCreatureStats(body).getSpells())
            spells.push_back(spell->mId);
        character.mState->mRef.mRefID = character.mRecord.mId;
        character.mState->mPosition = body.getRefData().getPosition();
        if (!body.getCell()->isExterior())
            character.mInterior = body.getCell()->getCell()->getId();
        return character;
    }

    std::vector<std::byte> encodeCharacter(
        const StoredCharacter& character, const std::vector<std::string>& contentFiles, const Story* story)
    {
        SaveWriter save(contentFiles);
        ESM::ESMWriter& writer = save.writer();
        writer.startRecord(ESM::REC_NPC_);
        character.mRecord.save(writer);
        writer.endRecord(ESM::REC_NPC_);

        writer.startRecord(recordCharacter);
        if (character.mInterior)
            writer.writeHNRefId("CELL", *character.mInterior);
        character.mState->save(writer);
        writer.endRecord(recordCharacter);
        if (story)
            story->write(writer);
        return save.finish();
    }

    StoredCharacter decodeCharacter(
        std::span<const std::byte> data, const std::vector<std::string>& contentFiles, Story* story)
    {
        SaveReader save(data, contentFiles);
        ESM::ESMReader& reader = save.reader();
        StoredCharacter character;
        bool haveRecord = false;
        while (reader.hasMoreRecs())
        {
            const ESM::NAME name = reader.getRecName();
            reader.getRecHeader();
            if (name.toInt() == ESM::REC_NPC_)
            {
                bool isDeleted = false;
                character.mRecord.load(reader, isDeleted);
                haveRecord = true;
            }
            else if (name.toInt() == recordCharacter)
            {
                if (reader.isNextSub("CELL"))
                    character.mInterior = reader.getRefId();
                character.mState = std::make_shared<ESM::NpcState>();
                character.mState->blank();
                // As the engine reads a saved reference: id and RefNum, then the state
                character.mState->mRef.loadId(reader, true);
                character.mState->load(reader);
            }
            else if (!story || !story->readRecord(reader, name.toInt()))
                reader.skipRecord();
        }
        if (!haveRecord || !character.mState)
            throw std::runtime_error("the character is incomplete");
        return character;
    }
}
