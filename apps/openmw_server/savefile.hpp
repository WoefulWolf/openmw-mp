#ifndef OPENMW_SERVER_SAVEFILE_H
#define OPENMW_SERVER_SAVEFILE_H

#include <cstddef>
#include <map>
#include <span>
#include <sstream>
#include <string>
#include <vector>

#include <components/esm3/esmreader.hpp>
#include <components/esm3/esmwriter.hpp>

namespace OMWServer
{
    /// A small save file: the vanilla header, then save records
    class SaveWriter
    {
    public:
        explicit SaveWriter(const std::vector<std::string>& contentFiles);

        ESM::ESMWriter& writer() { return mWriter; }

        std::vector<std::byte> finish();

    private:
        std::stringstream mStream;
        ESM::ESMWriter mWriter;
    };

    /// Maps content indices to the current load order by name, as savegames do.
    /// Throws if this build can't read the format.
    class SaveReader
    {
    public:
        SaveReader(std::span<const std::byte> data, const std::vector<std::string>& contentFiles);

        ESM::ESMReader& reader() { return mReader; }

    private:
        std::map<int, int> mContentFileMap;
        ESM::ESMReader mReader;
    };
}

#endif
