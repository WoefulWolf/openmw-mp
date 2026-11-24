#include "savefile.hpp"

#include <memory>
#include <stdexcept>

#include <components/esm3/formatversion.hpp>
#include <components/misc/strings/algorithm.hpp>

namespace OMWServer
{
    SaveWriter::SaveWriter(const std::vector<std::string>& contentFiles)
    {
        for (const std::string& file : contentFiles)
            mWriter.addMaster(file, 0);
        mWriter.setFormatVersion(ESM::CurrentSaveGameFormatVersion);
        mWriter.setVersion(0);
        mWriter.setType(0);
        mWriter.setAuthor("");
        mWriter.setDescription("");
        mWriter.save(mStream);
    }

    std::vector<std::byte> SaveWriter::finish()
    {
        mWriter.close();
        const std::string bytes = mStream.str();
        const auto* begin = reinterpret_cast<const std::byte*>(bytes.data());
        return std::vector<std::byte>(begin, begin + bytes.size());
    }

    SaveReader::SaveReader(std::span<const std::byte> data, const std::vector<std::string>& contentFiles)
    {
        mReader.open(
            std::make_unique<std::istringstream>(std::string(reinterpret_cast<const char*>(data.data()), data.size())),
            "stored record");
        const ESM::FormatVersion version = mReader.getFormatVersion();
        if (version > ESM::CurrentSaveGameFormatVersion || version < ESM::MinSupportedSaveGameFormatVersion)
            throw std::runtime_error("save game format " + std::to_string(version) + " is not supported");
        const std::vector<ESM::Header::MasterData>& written = mReader.getGameFiles();
        for (int i = 0; i < static_cast<int>(written.size()); ++i)
        {
            for (int j = 0; j < static_cast<int>(contentFiles.size()); ++j)
            {
                if (Misc::StringUtils::ciEqual(written[i].name, contentFiles[j]))
                {
                    mContentFileMap.emplace(i, j);
                    break;
                }
            }
        }
        mReader.setContentFileMapping(&mContentFileMap);
    }
}
