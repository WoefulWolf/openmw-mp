#ifndef OPENMW_SERVER_TESTWALKER_H
#define OPENMW_SERVER_TESTWALKER_H

#include <functional>
#include <string>
#include <vector>

#include <osg/Vec2f>

namespace MWWorld
{
    class Ptr;
}

namespace OMWServer
{
    /// Walks an actor along exterior waypoints with the engine's movement, as input would, for
    /// headless load tests. The actor is kept alive: the tests measure streaming.
    class TestWalker
    {
    public:
        struct Route
        {
            std::string mName;
            std::string mStartCell;
            std::vector<osg::Vec2f> mWaypoints;
            bool mLoop = false;
        };

        using ActorSource = std::function<MWWorld::Ptr()>;

        /// False if the name is unknown
        static bool findRoute(const std::string& name, Route& route);

        /// Square loop starting and ending at start
        static Route makeLoop(std::string name, const osg::Vec2f& start, float side);

        TestWalker(std::string label, Route route, ActorSource actor);

        /// Once per tick before mechanics
        void update(float dt);

        void reportStatus() const;

        bool finished() const { return mFinished; }
        const Route& route() const { return mRoute; }
        std::size_t teleports() const { return mTeleports; }

    private:
        std::string mLabel;
        Route mRoute;
        ActorSource mActor;
        std::size_t mNext = 0;
        std::size_t mLaps = 0;
        bool mFinished = false;
        float mProgressTimer = 0;
        osg::Vec2f mProgressMark;
        bool mHasMark = false;
        std::size_t mTeleports = 0;
        int mConsecutiveStuck = 0;
    };
}

#endif
