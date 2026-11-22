#include "physicsspace.hpp"

#include <map>
#include <mutex>

#include <BulletCollision/CollisionDispatch/btCollisionObject.h>

#include <components/esm/refid.hpp>

#include "../mwworld/cellstore.hpp"

namespace MWPhysics
{
    namespace
    {
        thread_local int sCurrentSpace = sAllSpaces;

        bool visible(const btBroadphaseProxy* proxy)
        {
            if (sCurrentSpace == sAllSpaces)
                return true;
            const auto* object = static_cast<const btCollisionObject*>(proxy->m_clientObject);
            const int space = object != nullptr ? getSpace(object) : sAllSpaces;
            return space == sAllSpaces || space == sCurrentSpace;
        }

        // Keeps the inner callback's traversal state in step while skipping hidden proxies
        struct FilteringRayCallback final : btBroadphaseRayCallback
        {
            btBroadphaseRayCallback& mInner;

            explicit FilteringRayCallback(btBroadphaseRayCallback& inner)
                : mInner(inner)
            {
                m_rayDirectionInverse = inner.m_rayDirectionInverse;
                m_signs[0] = inner.m_signs[0];
                m_signs[1] = inner.m_signs[1];
                m_signs[2] = inner.m_signs[2];
                m_lambda_max = inner.m_lambda_max;
            }

            bool process(const btBroadphaseProxy* proxy) override
            {
                if (!visible(proxy))
                    return true;
                const bool result = mInner.process(proxy);
                m_lambda_max = mInner.m_lambda_max;
                return result;
            }
        };

        struct FilteringAabbCallback final : btBroadphaseAabbCallback
        {
            btBroadphaseAabbCallback& mInner;

            explicit FilteringAabbCallback(btBroadphaseAabbCallback& inner)
                : mInner(inner)
            {
            }

            bool process(const btBroadphaseProxy* proxy) override { return !visible(proxy) || mInner.process(proxy); }
        };

        class SpaceFilteringBroadphase final : public btBroadphaseInterface
        {
        public:
            explicit SpaceFilteringBroadphase(std::unique_ptr<btBroadphaseInterface> inner)
                : mInner(std::move(inner))
            {
            }

            btBroadphaseProxy* createProxy(const btVector3& aabbMin, const btVector3& aabbMax, int shapeType,
                void* userPtr, int collisionFilterGroup, int collisionFilterMask, btDispatcher* dispatcher) override
            {
                return mInner->createProxy(
                    aabbMin, aabbMax, shapeType, userPtr, collisionFilterGroup, collisionFilterMask, dispatcher);
            }

            void destroyProxy(btBroadphaseProxy* proxy, btDispatcher* dispatcher) override
            {
                mInner->destroyProxy(proxy, dispatcher);
            }

            void setAabb(btBroadphaseProxy* proxy, const btVector3& aabbMin, const btVector3& aabbMax,
                btDispatcher* dispatcher) override
            {
                mInner->setAabb(proxy, aabbMin, aabbMax, dispatcher);
            }

            void getAabb(btBroadphaseProxy* proxy, btVector3& aabbMin, btVector3& aabbMax) const override
            {
                mInner->getAabb(proxy, aabbMin, aabbMax);
            }

            void rayTest(const btVector3& rayFrom, const btVector3& rayTo, btBroadphaseRayCallback& rayCallback,
                const btVector3& aabbMin, const btVector3& aabbMax) override
            {
                if (sCurrentSpace == sAllSpaces)
                    return mInner->rayTest(rayFrom, rayTo, rayCallback, aabbMin, aabbMax);
                FilteringRayCallback filter(rayCallback);
                mInner->rayTest(rayFrom, rayTo, filter, aabbMin, aabbMax);
            }

            void aabbTest(const btVector3& aabbMin, const btVector3& aabbMax, btBroadphaseAabbCallback& callback) override
            {
                if (sCurrentSpace == sAllSpaces)
                    return mInner->aabbTest(aabbMin, aabbMax, callback);
                FilteringAabbCallback filter(callback);
                mInner->aabbTest(aabbMin, aabbMax, filter);
            }

            void calculateOverlappingPairs(btDispatcher* dispatcher) override
            {
                mInner->calculateOverlappingPairs(dispatcher);
            }

            btOverlappingPairCache* getOverlappingPairCache() override { return mInner->getOverlappingPairCache(); }

            const btOverlappingPairCache* getOverlappingPairCache() const override
            {
                return mInner->getOverlappingPairCache();
            }

            void getBroadphaseAabb(btVector3& aabbMin, btVector3& aabbMax) const override
            {
                mInner->getBroadphaseAabb(aabbMin, aabbMax);
            }

            void resetPool(btDispatcher* dispatcher) override { mInner->resetPool(dispatcher); }

            void printStats() override { mInner->printStats(); }

        private:
            std::unique_ptr<btBroadphaseInterface> mInner;
        };

        std::mutex sSpacesMutex;
        std::map<ESM::RefId, int> sSpaces;
    }

    int getSpace(const MWWorld::CellStore& cell)
    {
        return getSpace(cell.getCell()->getWorldSpace());
    }

    int getSpace(const ESM::RefId& worldspace)
    {
        std::lock_guard lock(sSpacesMutex);
        const auto [it, inserted] = sSpaces.emplace(worldspace, static_cast<int>(sSpaces.size()) + 1);
        return it->second;
    }

    int getSpace(const btCollisionObject* object)
    {
        const int space = object->getUserIndex3(); // Bullet initialises it to -1
        return space > 0 ? space : sAllSpaces;
    }

    void setSpace(btCollisionObject* object, int space)
    {
        object->setUserIndex3(space);
    }

    SpaceScope::SpaceScope(int space)
        : mPrevious(sCurrentSpace)
    {
        sCurrentSpace = space;
    }

    SpaceScope::SpaceScope(const btCollisionObject* object)
        : SpaceScope(object != nullptr ? getSpace(object) : sAllSpaces)
    {
    }

    SpaceScope::~SpaceScope()
    {
        sCurrentSpace = mPrevious;
    }

    std::unique_ptr<btBroadphaseInterface> makeSpaceFilteringBroadphase(std::unique_ptr<btBroadphaseInterface> inner)
    {
        return std::make_unique<SpaceFilteringBroadphase>(std::move(inner));
    }
}
