#ifndef OPENMW_SERVER_RESPAWN_H
#define OPENMW_SERVER_RESPAWN_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <components/esm/refid.hpp>
#include <components/esm3/refnum.hpp>

#include "../openmw/mwworld/ptr.hpp"

namespace MWWorld
{
    class CellStore;
}

namespace OMWServer
{
    class LootRules;

    /// Brings back content that changed: killed actors, taken items, opened locks.
    /// 60 minutes; friendly actors and quest enemies 15. What players added stays.
    class Respawns
    {
    public:
        using Clock = std::chrono::system_clock;

        struct Players
        {
            /// Someone is looting the body, or stands where the actor comes back
            std::function<bool(const MWWorld::Ptr& actor)> mInTheWay;
            /// A player is in this cell
            std::function<bool(const ESM::RefId& cell)> mIn;
            /// Empty if not a player's body
            std::function<std::string(const ESM::RefNum& body)> mCharacterOf;
            /// A quest actor came back; it stays dead for its killer. False if they're offline,
            /// they're told on join.
            std::function<bool(const std::string& character, const ESM::RefNum& actor, const ESM::RefId& record)>
                mKillerKeepsDead;
        };

        explicit Respawns(const LootRules& loot)
            : mLoot(loot)
        {
        }

        void setPlayers(Players players) { mPlayers = std::move(players); }

        /// 60 normally, less for tests
        void setMinuteSeconds(double seconds) { mMinuteSeconds = seconds; }

        /// Stamps kills, taken items and opened locks. Call every few seconds per loaded cell.
        void notice(MWWorld::CellStore& cell, Clock::time_point now);

        /// Taking from a body doesn't count; it comes back with its actor
        void noticeTaken(const MWWorld::Ptr& ptr, Clock::time_point now);

        /// Called as a cell loads, before it enters the scene. Returns what came back.
        std::vector<ESM::RefNum> restore(MWWorld::CellStore& cell, Clock::time_point now);

        struct Restored
        {
            std::vector<ESM::RefNum> mObjects;
            std::vector<MWWorld::Ptr> mContainers; // refilled in place
        };

        /// What is due and may come back in view, in loaded cells. Call every few seconds.
        Restored restoreInPlace(Clock::time_point now);

        std::size_t pendingCount() const { return mPending.size(); }

        /// Quest actors this character killed that came back while it was away. Call on join.
        std::vector<std::pair<ESM::RefNum, ESM::RefId>> takeKeptDead(const std::string& character);

        /// When each interior is fully reset. Friendly actors show their timer on their bodies instead.
        std::map<ESM::RefId, Clock::time_point> resetTimes() const;

        /// Friendly actors and containers outside, shown on themselves
        std::map<ESM::RefNum, Clock::time_point> objectTimes() const;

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
            bool mInFront = true; // may come back in view
            ESM::RefId mCell; // where it changed; a body lies where it died
            bool mFriendly = false;
            std::string mKiller; // quest actor stays dead for its killer
        };

        // What a friendly actor carried, not wore. Given back later.
        struct Goods
        {
            Clock::time_point mDue;
            std::vector<std::pair<ESM::RefId, int>> mItems;
        };

        void stamp(const MWWorld::Ptr& ptr, Kind kind, Clock::time_point now);
        int minutes(const MWWorld::Ptr& ptr, Kind kind) const;
        bool mayComeBackInFront(const MWWorld::Ptr& ptr, Kind kind) const;
        bool lockFree(const MWWorld::Ptr& ptr) const;
        void relock(const MWWorld::Ptr& ptr, const ESM::RefNum& refNum) const; // the content's lock and trap
        bool reviveInScene(const MWWorld::Ptr& ptr) const;
        void reviveLoading(const MWWorld::Ptr& ptr) const;
        void restoreContainer(const MWWorld::Ptr& ptr) const;
        void afterRevival(const MWWorld::Ptr& ptr, Clock::time_point now);
        void giveGoodsBack(const MWWorld::Ptr& ptr, Goods& goods) const;
        void cameBack(const MWWorld::Ptr& ptr, const Pending& pending);

        const LootRules& mLoot;
        Players mPlayers;
        double mMinuteSeconds = 60.0;
        std::map<ESM::RefNum, Pending> mPending;
        std::map<ESM::RefNum, Goods> mGoods;
        // Per character: quest actors that came back while they were away
        std::map<std::string, std::vector<std::pair<ESM::RefNum, ESM::RefId>>> mKeptDead;
        bool mChanged = false;
    };
}

#endif
