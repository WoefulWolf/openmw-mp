#ifndef OPENMW_SERVER_TICKSTATS_H
#define OPENMW_SERVER_TICKSTATS_H

#include <array>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <vector>

namespace OMWServer
{
    enum class TickPhase : std::size_t
    {
        Lua,
        State,
        Scripts,
        Mechanics,
        Physics,
        World,
        SceneGraph,
        Server,
        Count
    };

    std::string_view phaseName(TickPhase phase);

    /// Per-phase tick timing with active cells and actors, a periodic log line and a final summary.
    /// Optionally one CSV row per tick.
    class TickStats
    {
    public:
        using Clock = std::chrono::steady_clock;

        explicit TickStats(double tickRate);

        void openCsv(const std::filesystem::path& path);

        void beginTick();
        void addPhase(TickPhase phase, Clock::duration duration);
        void endTick(std::size_t activeCells, std::size_t activeActors, bool cellsChanged, Clock::duration lateness);

        /// Percentiles since the last report
        void reportWindow();
        void reportSummary() const;

        std::size_t tickCount() const { return mTicks.size(); }

        class ScopedPhase
        {
        public:
            ScopedPhase(TickStats& stats, TickPhase phase)
                : mStats(stats)
                , mPhase(phase)
                , mStart(Clock::now())
            {
            }
            ~ScopedPhase() { mStats.addPhase(mPhase, Clock::now() - mStart); }

        private:
            TickStats& mStats;
            TickPhase mPhase;
            Clock::time_point mStart;
        };

    private:
        struct Tick
        {
            double mTotalMs = 0;
            std::array<double, static_cast<std::size_t>(TickPhase::Count)> mPhaseMs{};
            std::size_t mActiveCells = 0;
            std::size_t mActiveActors = 0;
            bool mCellsChanged = false;
            double mLateMs = 0;
        };

        double mBudgetMs;
        std::vector<Tick> mTicks;
        Tick mCurrent;
        Clock::time_point mTickStart;
        std::size_t mWindowStart = 0;
        std::ofstream mCsv;
    };
}

#endif
