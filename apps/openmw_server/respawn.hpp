#ifndef OPENMW_SERVER_RESPAWN_H
#define OPENMW_SERVER_RESPAWN_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <utility>
#include <vector>

#include <components/esm3/refnum.hpp>

namespace MWWorld
{
    class CellStore;
    class Ptr;
}

namespace OMWServer
{
    class LootRules;

    /// Brings back content that changed: killed actors, taken items, opened locks.
    /// It comes back when its cell next loads; what players added stays.
    class Respawns
    {
    public:
        using Clock = std::chrono::system_clock;

        explicit Respawns(const LootRules& loot)
            : mLoot(loot)
        {
        }

        /// 60 normally, less for tests
        void setMinuteSeconds(double seconds) { mMinuteSeconds = seconds; }

        /// Stamps kills, taken items and opened locks. Call every few seconds per loaded cell.
        void notice(MWWorld::CellStore& cell, Clock::time_point now);

        /// Taking from a body doesn't count; it comes back with its actor
        void noticeTaken(const MWWorld::Ptr& ptr, Clock::time_point now);

        /// Called as a cell loads, before it enters the scene. Returns what came back.
        std::vector<ESM::RefNum> restore(MWWorld::CellStore& cell, Clock::time_point now);

        std::size_t pendingCount() const { return mPending.size(); }

        bool takeChanged() { return std::exchange(mChanged, false); }

        std::vector<std::byte> encode() const;
        void decode(std::span<const std::byte> data);

    private:
        enum Kind : std::uint8_t
        {
            Kind_Actor = 1,
            Kind_Item = 2,
            Kind_Container = 4,
            Kind_Lock = 8,
        };

        struct Pending
        {
            Clock::time_point mDue;
            std::uint8_t mKinds = 0;
        };

        void stamp(const MWWorld::Ptr& ptr, Kind kind, Clock::time_point now);
        Clock::duration delay(const MWWorld::Ptr& ptr, Kind kind) const;
        void restoreActor(const MWWorld::Ptr& ptr) const;
        void restoreContainer(const MWWorld::Ptr& ptr) const;

        const LootRules& mLoot;
        double mMinuteSeconds = 60.0;
        std::map<ESM::RefNum, Pending> mPending;
        bool mChanged = false;
    };
}

#endif
