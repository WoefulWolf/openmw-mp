#ifndef OPENMW_MP_INTERPOLATION_H
#define OPENMW_MP_INTERPOLATION_H

#include <cmath>
#include <deque>
#include <optional>

#include <osg/Math>
#include <osg/Vec3f>

namespace OMWMp
{
    /// Snapshot history of one remote entity. It's drawn slightly in the past, so there's
    /// usually a snapshot on both sides of the drawn time.
    class Track
    {
    public:
        struct Sample
        {
            double mTime; // server seconds
            osg::Vec3f mPosition;
            float mYaw;
        };

        /// After a gap (out of view) or a jump no walk makes (a teleport) it starts over, so nothing is drawn
        /// gliding from where it was last seen
        void push(const Sample& sample)
        {
            if (!mSamples.empty())
            {
                const Sample& last = mSamples.back();
                if (sample.mTime <= last.mTime)
                    return; // reordered or duplicate
                const double gap = sample.mTime - last.mTime;
                if (gap > maxGap || (sample.mPosition - last.mPosition).length() > maxSpeed * gap)
                    mSamples.clear();
            }
            mSamples.push_back(sample);
            while (mSamples.size() > maxSamples)
                mSamples.pop_front();
        }

        bool empty() const { return mSamples.empty(); }
        double latestTime() const { return mSamples.back().mTime; }

        /// Extrapolates briefly past the newest sample, holds at the oldest before it
        std::optional<Sample> at(double time) const
        {
            if (mSamples.empty())
                return std::nullopt;
            if (time <= mSamples.front().mTime)
                return mSamples.front();
            for (std::size_t i = 1; i < mSamples.size(); ++i)
            {
                if (time <= mSamples[i].mTime)
                    return blend(mSamples[i - 1], mSamples[i], time);
            }
            if (mSamples.size() < 2)
                return mSamples.back();
            const Sample& last = mSamples.back();
            const double ahead = std::min(time, last.mTime + maxExtrapolation);
            return blend(mSamples[mSamples.size() - 2], last, ahead);
        }

    private:
        static constexpr std::size_t maxSamples = 16;
        static constexpr double maxExtrapolation = 0.25; // seconds
        static constexpr double maxGap = 0.25; // seconds, several snapshots
        static constexpr double maxSpeed = 512.0 * 30; // units per second: 512 in a tick

        static float angleBetween(float from, float to)
        {
            float delta = std::fmod(to - from, 2.f * osg::PIf);
            if (delta > osg::PIf)
                delta -= 2.f * osg::PIf;
            else if (delta < -osg::PIf)
                delta += 2.f * osg::PIf;
            return delta;
        }

        static Sample blend(const Sample& a, const Sample& b, double time)
        {
            const double span = b.mTime - a.mTime;
            const float t = span > 0 ? static_cast<float>((time - a.mTime) / span) : 1.f;
            return Sample{ time, a.mPosition + (b.mPosition - a.mPosition) * t, a.mYaw + angleBetween(a.mYaw, b.mYaw) * t };
        }

        std::deque<Sample> mSamples;
    };
}

#endif
