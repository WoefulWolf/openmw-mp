#ifndef OPENMW_MWPHYSICS_PHYSICSSPACE_H
#define OPENMW_MWPHYSICS_PHYSICSSPACE_H

#include <memory>

#include <BulletCollision/BroadphaseCollision/btBroadphaseInterface.h>

class btCollisionObject;

namespace ESM
{
    class RefId;
}

namespace MWWorld
{
    class CellStore;
}

namespace MWPhysics
{
    // Multiplayer: interiors share coordinates with each other and the exterior, so a server
    // loading several keeps each worldspace's collision objects in its own space

    /// Every space: objects with no cell, and queries that name none
    constexpr int sAllSpaces = 0;

    /// The exterior, or the interior itself
    int getSpace(const MWWorld::CellStore& cell);
    int getSpace(const ESM::RefId& worldspace);

    int getSpace(const btCollisionObject* object);
    void setSpace(btCollisionObject* object, int space);

    /// Player bodies pass through each other
    bool isPlayerBody(const btCollisionObject* object);
    void setPlayerBody(btCollisionObject* object, bool playerBody);

    /// Limits this thread's queries to one space, and a player body's to non-player objects
    class SpaceScope
    {
    public:
        explicit SpaceScope(int space);
        explicit SpaceScope(const btCollisionObject* object);
        ~SpaceScope();

        SpaceScope(const SpaceScope&) = delete;
        SpaceScope& operator=(const SpaceScope&) = delete;

    private:
        int mPreviousSpace;
        bool mPreviousPlayer;
    };

    /// Skips objects outside the current thread's space; unfiltered with no space set
    std::unique_ptr<btBroadphaseInterface> makeSpaceFilteringBroadphase(std::unique_ptr<btBroadphaseInterface> inner);
}

#endif
