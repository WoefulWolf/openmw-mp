#include "createdrecords.hpp"

#include <cstdio>

#include <components/esm/defs.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/loadalch.hpp>
#include <components/esm3/loadarmo.hpp>
#include <components/esm3/loadbook.hpp>
#include <components/esm3/loadclot.hpp>
#include <components/esm3/loadench.hpp>
#include <components/esm3/loadspel.hpp>
#include <components/esm3/loadweap.hpp>

#include "../openmw/mwbase/environment.hpp"
#include "../openmw/mwbase/world.hpp"
#include "../openmw/mwworld/esmstore.hpp"

#include "savefile.hpp"

namespace OMWServer
{
    namespace
    {
        MWWorld::ESMStore& store()
        {
            return MWBase::Environment::get().getWorld()->getStore();
        }

        const std::vector<std::string>& contentFiles()
        {
            return MWBase::Environment::get().getWorld()->getContentFiles();
        }

        // Takes one id from the counter to read it
        std::uint64_t nextGenerated()
        {
            const ESM::RefId id = store().generateId();
            return id.getIf<ESM::GeneratedRefId>()->getValue();
        }

        template <class T>
        bool write(ESM::ESMWriter& writer, const ESM::RefId& id)
        {
            const T* record = store().get<T>().search(id);
            if (record == nullptr)
                return false;
            writer.startRecord(T::sRecordId);
            record->save(writer);
            writer.endRecord(T::sRecordId);
            return true;
        }

        std::vector<std::byte> pack(const ESM::RefId& id)
        {
            SaveWriter saved(contentFiles());
            ESM::ESMWriter& writer = saved.writer();
            bool written = false;
            switch (store().find(id))
            {
                case ESM::REC_ALCH:
                    written = write<ESM::Potion>(writer, id);
                    break;
                case ESM::REC_ARMO:
                    written = write<ESM::Armor>(writer, id);
                    break;
                case ESM::REC_BOOK:
                    written = write<ESM::Book>(writer, id);
                    break;
                case ESM::REC_CLOT:
                    written = write<ESM::Clothing>(writer, id);
                    break;
                case ESM::REC_ENCH:
                    written = write<ESM::Enchantment>(writer, id);
                    break;
                case ESM::REC_SPEL:
                    written = write<ESM::Spell>(writer, id);
                    break;
                case ESM::REC_WEAP:
                    written = write<ESM::Weapon>(writer, id);
                    break;
                default:
                    break;
            }
            return written ? saved.finish() : std::vector<std::byte>();
        }
    }

    void CreatedRecords::begin()
    {
        mFrom = nextGenerated();
    }

    std::vector<std::pair<std::string, std::vector<std::byte>>> CreatedRecords::takeNew()
    {
        std::vector<std::pair<std::string, std::vector<std::byte>>> made;
        const std::uint64_t to = nextGenerated();
        for (std::uint64_t value = mFrom + 1; value < to; ++value)
        {
            std::vector<std::byte> packed = pack(ESM::RefId::generated(value));
            if (packed.empty())
                continue;
            char key[17];
            std::snprintf(key, sizeof(key), "%016llx", static_cast<unsigned long long>(value));
            made.emplace_back(key, std::move(packed));
        }
        mFrom = to;
        return made;
    }

    std::vector<std::byte> CreatedRecords::counter()
    {
        const std::uint64_t next = nextGenerated();
        SaveWriter saved(contentFiles());
        ESM::ESMWriter& writer = saved.writer();
        writer.startRecord(ESM::REC_DYNA);
        writer.startSubRecord("COUN");
        writer.writeT(next);
        writer.endRecord("COUN");
        writer.endRecord(ESM::REC_DYNA);
        return saved.finish();
    }

    void CreatedRecords::apply(std::span<const std::byte> data)
    {
        SaveReader read(data, contentFiles());
        ESM::ESMReader& reader = read.reader();
        while (reader.hasMoreRecs())
        {
            const ESM::NAME name = reader.getRecName();
            reader.getRecHeader();
            if (name.toInt() == ESM::REC_DYNA)
            {
                // Only forward: ids already handed out stay taken
                reader.getSubNameIs("COUN");
                std::uint64_t next = 0;
                reader.getHT(next);
                raiseCounter(next);
                continue;
            }
            if (!store().readRecord(reader, name.toInt()))
                reader.skipRecord();
        }
    }

    void CreatedRecords::raiseCounter(std::uint64_t next)
    {
        if (nextGenerated() >= next)
            return;
        SaveWriter saved(contentFiles());
        ESM::ESMWriter& writer = saved.writer();
        writer.startRecord(ESM::REC_DYNA);
        writer.startSubRecord("COUN");
        writer.writeT(next);
        writer.endRecord("COUN");
        writer.endRecord(ESM::REC_DYNA);
        const std::vector<std::byte> data = saved.finish();
        SaveReader read(data, contentFiles());
        ESM::ESMReader& reader = read.reader();
        while (reader.hasMoreRecs())
        {
            const ESM::NAME name = reader.getRecName();
            reader.getRecHeader();
            store().readRecord(reader, name.toInt());
        }
    }
}
