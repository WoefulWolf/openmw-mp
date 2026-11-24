#include "characterstore.hpp"

#include <map>
#include <sstream>
#include <stdexcept>

#include <components/esm/defs.hpp>
#include <components/esm/fourcc.hpp>
#include <components/esm3/esmreader.hpp>
#include <components/esm3/esmwriter.hpp>
#include <components/esm3/formatversion.hpp>
#include <components/misc/strings/algorithm.hpp>

#include "../openmw/mwworld/cellstore.hpp"
#include "../openmw/mwworld/class.hpp"
#include "../openmw/mwworld/livecellref.hpp"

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
        character.mState->mRef.mRefID = character.mRecord.mId;
        character.mState->mPosition = body.getRefData().getPosition();
        if (!body.getCell()->isExterior())
            character.mInterior = body.getCell()->getCell()->getId();
        return character;
    }

    std::vector<std::byte> encodeCharacter(const StoredCharacter& character, const std::vector<std::string>& contentFiles)
    {
        std::stringstream stream;
        ESM::ESMWriter writer;
        for (const std::string& file : contentFiles)
            writer.addMaster(file, 0);
        writer.setFormatVersion(ESM::CurrentSaveGameFormatVersion);
        writer.setVersion(0);
        writer.setType(0);
        writer.setAuthor("");
        writer.setDescription("");
        writer.setRecordCount(2);
        writer.save(stream);

        writer.startRecord(ESM::REC_NPC_);
        character.mRecord.save(writer);
        writer.endRecord(ESM::REC_NPC_);

        writer.startRecord(recordCharacter);
        if (character.mInterior)
            writer.writeHNRefId("CELL", *character.mInterior);
        character.mState->save(writer);
        writer.endRecord(recordCharacter);
        writer.close();

        const std::string bytes = stream.str();
        const auto* begin = reinterpret_cast<const std::byte*>(bytes.data());
        return std::vector<std::byte>(begin, begin + bytes.size());
    }

    StoredCharacter decodeCharacter(std::span<const std::byte> data, const std::vector<std::string>& contentFiles)
    {
        ESM::ESMReader reader;
        reader.open(std::make_unique<std::istringstream>(
                        std::string(reinterpret_cast<const char*>(data.data()), data.size())),
            "character");
        const ESM::FormatVersion version = reader.getFormatVersion();
        if (version > ESM::CurrentSaveGameFormatVersion || version < ESM::MinSupportedSaveGameFormatVersion)
            throw std::runtime_error("save game format " + std::to_string(version) + " is not supported");

        // Map the save's content indices onto the current load order by name
        std::map<int, int> contentFileMap;
        const std::vector<ESM::Header::MasterData>& written = reader.getGameFiles();
        for (int i = 0; i < static_cast<int>(written.size()); ++i)
        {
            for (int j = 0; j < static_cast<int>(contentFiles.size()); ++j)
            {
                if (Misc::StringUtils::ciEqual(written[i].name, contentFiles[j]))
                {
                    contentFileMap.emplace(i, j);
                    break;
                }
            }
        }
        reader.setContentFileMapping(&contentFileMap);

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
            else
                reader.skipRecord();
        }
        if (!haveRecord || !character.mState)
            throw std::runtime_error("the character is incomplete");
        return character;
    }
}
