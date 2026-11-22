#include "doortest.hpp"

#include <cmath>
#include <limits>

#include <components/debug/debuglog.hpp>
#include <components/esm3/loaddoor.hpp>

#include "../openmw/mwbase/environment.hpp"
#include "../openmw/mwbase/luamanager.hpp"
#include "../openmw/mwbase/world.hpp"
#include "../openmw/mwworld/cellstore.hpp"
#include "../openmw/mwworld/class.hpp"
#include "../openmw/mwworld/scene.hpp"

namespace OMWServer
{
    namespace
    {
        constexpr float settleSeconds = 3.f;
        constexpr float timeoutSeconds = 20.f;
    }

    DoorTest::DoorTest(RemotePlayers& players, const std::string& town)
        : mPlayers(players)
        , mBody(players.requestSpawn("Door Tester", town))
    {
    }

    void DoorTest::fail(const std::string& why)
    {
        Log(Debug::Error) << "DOORTEST FAILED: " << why;
        mStage = Stage::Failed;
    }

    bool DoorTest::useNearestLoadDoor()
    {
        const MWWorld::Ptr body = mPlayers.find(mBody);
        const osg::Vec3f position = body.getRefData().getPosition().asVec3();
        MWWorld::Ptr nearest;
        float nearestDistance = std::numeric_limits<float>::max();
        for (MWWorld::CellStore* cell : MWBase::Environment::get().getWorldScene()->getActiveCells())
        {
            if (cell->getCell()->getWorldSpace() != body.getCell()->getCell()->getWorldSpace())
                continue;
            cell->forEachType<ESM::Door>([&](const MWWorld::Ptr& door) {
                if (door.getCellRef().getTeleport())
                {
                    const float distance = (door.getRefData().getPosition().asVec3() - position).length();
                    if (distance < nearestDistance)
                    {
                        nearestDistance = distance;
                        nearest = door;
                    }
                }
                return true;
            });
        }
        if (nearest.isEmpty())
            return false;
        Log(Debug::Info) << "DOORTEST: using " << nearest.getCellRef().getRefId() << " "
                         << static_cast<int>(nearestDistance) << " units away, to "
                         << nearest.getCellRef().getDestCell();
        // As for a client's activation; reach is checked there, not here
        MWBase::Environment::get().getLuaManager()->objectActivated(nearest, body);
        return true;
    }

    void DoorTest::update(float dt)
    {
        if (finished())
            return;
        mTimer += dt;
        const MWWorld::Ptr body = mPlayers.find(mBody);
        MWWorld::Scene& scene = *MWBase::Environment::get().getWorldScene();
        const bool inScene = !body.isEmpty() && scene.isCellActive(*body.getCell());

        switch (mStage)
        {
            case Stage::WaitForBody:
                if (inScene && mTimer > settleSeconds)
                {
                    mTimer = 0;
                    mStage = useNearestLoadDoor() ? Stage::Enter : Stage::Failed;
                    if (mStage == Stage::Failed)
                        fail("no load door near the start");
                }
                break;
            case Stage::Enter:
                if (inScene && !body.getCell()->isExterior())
                {
                    Log(Debug::Info) << "DOORTEST: inside " << body.getCell()->getCell()->getDescription();
                    mArrivalZ = body.getRefData().getPosition().pos[2];
                    mTimer = 0;
                    mStage = Stage::Settle;
                }
                else if (mTimer > timeoutSeconds)
                    fail("the body did not arrive inside");
                break;
            case Stage::Settle:
                if (mTimer > settleSeconds && mSettleZ == 0)
                    mSettleZ = body.getRefData().getPosition().pos[2];
                if (mTimer > settleSeconds * 2)
                {
                    const float z = body.getRefData().getPosition().pos[2];
                    Log(Debug::Info) << "DOORTEST: arrived at z " << mArrivalZ << ", after " << settleSeconds
                                     << " s " << mSettleZ << ", after " << settleSeconds * 2 << " s " << z;
                    if (std::abs(z - mSettleZ) > 8.f || mArrivalZ - z > 256.f)
                    {
                        fail("the body is not standing on the interior's floor");
                        break;
                    }
                    mTimer = 0;
                    if (!useNearestLoadDoor())
                    {
                        fail("no load door inside");
                        break;
                    }
                    mStage = Stage::Exit;
                }
                break;
            case Stage::Exit:
                if (inScene && body.getCell()->isExterior())
                {
                    Log(Debug::Info) << "DOORTEST: back outside in " << body.getCell()->getCell()->getDescription();
                    mTimer = 0;
                    mStage = Stage::WaitOutside;
                }
                else if (mTimer > timeoutSeconds)
                    fail("the body did not come back outside");
                break;
            case Stage::WaitOutside:
                if (mTimer > settleSeconds)
                {
                    Log(Debug::Info) << "DOORTEST PASSED";
                    mStage = Stage::Passed;
                }
                break;
            default:
                break;
        }
    }
}
