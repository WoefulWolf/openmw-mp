#ifndef OPENMW_SERVER_DOORTEST_H
#define OPENMW_SERVER_DOORTEST_H

#include <string>

#include "remoteplayers.hpp"

namespace OMWServer
{
    /// A test body enters the nearest load door, must settle on the interior's floor, then exits.
    class DoorTest
    {
    public:
        DoorTest(RemotePlayers& players, const std::string& town);

        /// Once per tick after RemotePlayers::update
        void update(float dt);

        bool finished() const { return mStage == Stage::Passed || mStage == Stage::Failed; }
        bool passed() const { return mStage == Stage::Passed; }

    private:
        enum class Stage
        {
            WaitForBody,
            Enter,
            Settle,
            Exit,
            WaitOutside,
            Passed,
            Failed,
        };

        void fail(const std::string& why);
        bool useNearestLoadDoor();

        RemotePlayers& mPlayers;
        RemotePlayers::Id mBody;
        Stage mStage = Stage::WaitForBody;
        float mTimer = 0;
        float mSettleZ = 0;
        float mArrivalZ = 0;
    };
}

#endif
