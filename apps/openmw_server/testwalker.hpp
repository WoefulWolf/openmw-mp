#ifndef OPENMW_SERVER_TESTWALKER_H
#define OPENMW_SERVER_TESTWALKER_H

#include <string>
#include <vector>

#include <osg/Vec2f>

namespace OMWServer
{
    /// Walks the player along exterior waypoints with normal movement, for headless load tests
    class TestWalker
    {
    public:
        struct Route
        {
            std::string mName;
            std::string mStartCell;
            std::vector<osg::Vec2f> mWaypoints;
        };

        /// False if the name is unknown
        static bool findRoute(const std::string& name, Route& route);

        explicit TestWalker(Route route);

        /// Call once per tick before mechanics
        void update(float dt);

        void reportStatus() const;

        bool finished() const { return mFinished; }
        const Route& route() const { return mRoute; }
        std::size_t teleports() const { return mTeleports; }

    private:
        Route mRoute;
        std::size_t mNext = 0;
        bool mFinished = false;
        float mProgressTimer = 0;
        osg::Vec2f mProgressMark;
        bool mHasMark = false;
        std::size_t mTeleports = 0;
        int mConsecutiveStuck = 0;
    };
}

#endif
