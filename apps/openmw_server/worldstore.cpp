#include "worldstore.hpp"

#include <components/esm/defs.hpp>
#include <components/esm/fourcc.hpp>
#include <components/esm3/cellstate.hpp>

#include "../openmw/mwbase/environment.hpp"
#include "../openmw/mwbase/world.hpp"
#include "../openmw/mwworld/cellstore.hpp"
#include "../openmw/mwworld/globals.hpp"
#include "../openmw/mwworld/player.hpp"
#include "../openmw/mwworld/worldmodel.hpp"

#include "savefile.hpp"

namespace OMWServer
{
    namespace
    {
        constexpr std::uint32_t recordWorld = ESM::fourCC("MPWD");
    }

    std::string cellKey(const MWWorld::CellStore& cell)
    {
        return cell.getCell()->getId().serializeText();
    }

    std::vector<std::byte> encodeCell(MWWorld::CellStore& cell, const std::vector<std::string>& contentFiles,
        const std::function<bool(const MWWorld::LiveCellRefBase&)>& skip)
    {
        // As WorldModel::writeCell, minus the skipped references
        if (cell.getState() != MWWorld::CellStore::State_Loaded)
            cell.load();
        SaveWriter save(contentFiles);
        ESM::ESMWriter& writer = save.writer();
        ESM::CellState cellState;
        cell.saveState(cellState);
        writer.startRecord(ESM::REC_CSTA);
        writer.writeCellId(cellState.mId);
        cellState.save(writer);
        cell.writeFog(writer);
        cell.writeReferences(writer, skip);
        writer.endRecord(ESM::REC_CSTA);
        return save.finish();
    }

    void restoreCell(std::span<const std::byte> data, const std::vector<std::string>& contentFiles)
    {
        SaveReader save(data, contentFiles);
        ESM::ESMReader& reader = save.reader();
        while (reader.hasMoreRecs())
        {
            const ESM::NAME name = reader.getRecName();
            reader.getRecHeader();
            if (!MWBase::Environment::get().getWorldModel()->readRecord(reader, name.toInt()))
                reader.skipRecord();
        }
    }

    std::vector<std::byte> encodeWorld(const std::vector<std::string>& contentFiles)
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        SaveWriter save(contentFiles);
        ESM::ESMWriter& writer = save.writer();
        writer.startRecord(recordWorld);
        writer.writeHNT("HOUR", world.getGlobalFloat(MWWorld::Globals::sGameHour));
        writer.writeHNT("DAYP", world.getGlobalInt(MWWorld::Globals::sDaysPassed));
        writer.writeHNT("DAY_", world.getGlobalInt(MWWorld::Globals::sDay));
        writer.writeHNT("MONT", world.getGlobalInt(MWWorld::Globals::sMonth));
        writer.writeHNT("YEAR", world.getGlobalInt(MWWorld::Globals::sYear));
        // Last crime id and those paid off. Unpaid ones are saved with each character.
        MWWorld::Player& crimes = world.getPlayer();
        writer.writeHNT("CRIM", static_cast<std::int32_t>(crimes.getLastCrimeId()));
        for (const int id : crimes.paidCrimes())
            writer.writeHNT("CRPD", static_cast<std::int32_t>(id));
        writer.endRecord(recordWorld);
        return save.finish();
    }

    void restoreWorld(std::span<const std::byte> data, const std::vector<std::string>& contentFiles)
    {
        SaveReader save(data, contentFiles);
        ESM::ESMReader& reader = save.reader();
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        while (reader.hasMoreRecs())
        {
            const ESM::NAME name = reader.getRecName();
            reader.getRecHeader();
            if (name.toInt() != recordWorld)
            {
                reader.skipRecord();
                continue;
            }
            float hour = 0;
            int daysPassed = 0, day = 0, month = 0, year = 0;
            reader.getHNT(hour, "HOUR");
            reader.getHNT(daysPassed, "DAYP");
            reader.getHNT(day, "DAY_");
            reader.getHNT(month, "MONT");
            reader.getHNT(year, "YEAR");
            std::int32_t lastCrime = 0;
            if (reader.getHNOT("CRIM", lastCrime))
                world.getPlayer().setLastCrimeId(lastCrime);
            while (reader.isNextSub("CRPD"))
            {
                std::int32_t id = 0;
                reader.getHT(id);
                world.getPlayer().paidCrimes().insert(id);
            }
            world.setGlobalInt(MWWorld::Globals::sYear, year);
            world.setGlobalInt(MWWorld::Globals::sMonth, month);
            world.setGlobalInt(MWWorld::Globals::sDay, day);
            world.setGlobalInt(MWWorld::Globals::sDaysPassed, daysPassed);
            world.setGlobalFloat(MWWorld::Globals::sGameHour, hour);
        }
    }
}
