#include "tickstats.hpp"

#include <algorithm>
#include <iomanip>
#include <numeric>
#include <sstream>

#include <components/debug/debuglog.hpp>

namespace OMWServer
{
    namespace
    {
        constexpr std::size_t phaseCount = static_cast<std::size_t>(TickPhase::Count);

        double percentile(std::vector<double> values, double fraction)
        {
            if (values.empty())
                return 0;
            const auto index = static_cast<std::size_t>(fraction * static_cast<double>(values.size() - 1) + 0.5);
            std::nth_element(values.begin(), values.begin() + index, values.end());
            return values[index];
        }

        double milliseconds(TickStats::Clock::duration duration)
        {
            return std::chrono::duration<double, std::milli>(duration).count();
        }
    }

    std::string_view phaseName(TickPhase phase)
    {
        switch (phase)
        {
            case TickPhase::Lua:
                return "lua";
            case TickPhase::State:
                return "state";
            case TickPhase::Scripts:
                return "scripts";
            case TickPhase::Mechanics:
                return "mechanics";
            case TickPhase::Physics:
                return "physics";
            case TickPhase::World:
                return "world";
            case TickPhase::SceneGraph:
                return "scenegraph";
            case TickPhase::Server:
                return "server";
            case TickPhase::Count:
                break;
        }
        return "?";
    }

    TickStats::TickStats(double tickRate)
        : mBudgetMs(1000.0 / tickRate)
    {
        mTicks.reserve(1 << 16);
    }

    void TickStats::openCsv(const std::filesystem::path& path)
    {
        mCsv.open(path);
        if (!mCsv)
        {
            Log(Debug::Error) << "Failed to open tick log " << path;
            return;
        }
        mCsv << "tick,total_ms";
        for (std::size_t i = 0; i < phaseCount; ++i)
            mCsv << ',' << phaseName(static_cast<TickPhase>(i)) << "_ms";
        mCsv << ",active_cells,active_actors,cells_changed,late_ms\n";
    }

    void TickStats::beginTick()
    {
        mCurrent = Tick{};
        mTickStart = Clock::now();
    }

    void TickStats::addPhase(TickPhase phase, Clock::duration duration)
    {
        mCurrent.mPhaseMs[static_cast<std::size_t>(phase)] += milliseconds(duration);
    }

    void TickStats::endTick(
        std::size_t activeCells, std::size_t activeActors, bool cellsChanged, Clock::duration lateness)
    {
        mCurrent.mTotalMs = milliseconds(Clock::now() - mTickStart);
        mCurrent.mActiveCells = activeCells;
        mCurrent.mActiveActors = activeActors;
        mCurrent.mCellsChanged = cellsChanged;
        mCurrent.mLateMs = milliseconds(lateness);
        mTicks.push_back(mCurrent);

        if (mCsv)
        {
            mCsv << mTicks.size() - 1 << ',' << mCurrent.mTotalMs;
            for (double phase : mCurrent.mPhaseMs)
                mCsv << ',' << phase;
            mCsv << ',' << activeCells << ',' << activeActors << ',' << (cellsChanged ? 1 : 0) << ','
                 << mCurrent.mLateMs << '\n';
        }
    }

    void TickStats::reportWindow()
    {
        if (mWindowStart >= mTicks.size())
            return;
        std::vector<double> totals;
        std::array<double, phaseCount> phaseSums{};
        for (std::size_t i = mWindowStart; i < mTicks.size(); ++i)
        {
            totals.push_back(mTicks[i].mTotalMs);
            for (std::size_t p = 0; p < phaseCount; ++p)
                phaseSums[p] += mTicks[i].mPhaseMs[p];
        }
        const Tick& last = mTicks.back();
        std::ostringstream line;
        line << std::fixed << std::setprecision(2) << "ticks " << mWindowStart << "-" << mTicks.size() - 1
             << ": p50 " << percentile(totals, 0.5) << " ms, p95 " << percentile(totals, 0.95) << " ms, max "
             << *std::max_element(totals.begin(), totals.end()) << " ms; cells " << last.mActiveCells << ", actors "
             << last.mActiveActors << "; mean";
        for (std::size_t p = 0; p < phaseCount; ++p)
            line << ' ' << phaseName(static_cast<TickPhase>(p)) << ' '
                 << phaseSums[p] / static_cast<double>(totals.size());
        Log(Debug::Info) << line.str();
        mWindowStart = mTicks.size();
    }

    void TickStats::reportSummary() const
    {
        if (mTicks.empty())
            return;
        std::vector<double> all;
        std::vector<double> steady;
        std::vector<double> perCell;
        std::size_t overBudget = 0;
        std::size_t overTwiceBudget = 0;
        for (const Tick& tick : mTicks)
        {
            all.push_back(tick.mTotalMs);
            if (tick.mTotalMs > mBudgetMs)
                ++overBudget;
            if (tick.mTotalMs > 2 * mBudgetMs)
                ++overTwiceBudget;
            if (!tick.mCellsChanged)
            {
                steady.push_back(tick.mTotalMs);
                if (tick.mActiveCells > 0)
                    perCell.push_back(tick.mTotalMs / static_cast<double>(tick.mActiveCells));
            }
        }
        std::ostringstream line;
        line << std::fixed << std::setprecision(3) << "SUMMARY ticks " << all.size() << "; all ticks p50 "
             << percentile(all, 0.5) << " p95 " << percentile(all, 0.95) << " p99 " << percentile(all, 0.99)
             << " max " << *std::max_element(all.begin(), all.end()) << " ms; steady ticks p95 "
             << percentile(steady, 0.95) << " ms; cost per active cell p50 " << percentile(perCell, 0.5)
             << " ms; over budget " << overBudget << ", over 2x budget " << overTwiceBudget;
        Log(Debug::Info) << line.str();
    }
}
