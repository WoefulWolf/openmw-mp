#include "navmeshmanager.hpp"

#include "debug.hpp"
#include "gettilespositions.hpp"
#include "makenavmesh.hpp"
#include "navmeshcacheitem.hpp"
#include "settings.hpp"
#include "settingsutils.hpp"
#include "waitconditiontype.hpp"

#include <components/debug/debuglog.hpp>
#include <components/esm/util.hpp>

#include <osg/io_utils>

#include <algorithm>

#include <DetourNavMesh.h>

namespace
{
    /// Safely reset shared_ptr with definite underlying object destrutor call.
    /// Assuming there is another thread holding copy of this shared_ptr or weak_ptr to this shared_ptr.
    template <class T>
    bool resetIfUnique(std::shared_ptr<T>& ptr)
    {
        const std::weak_ptr<T> weak(ptr);
        ptr.reset();
        if (auto shared = weak.lock())
        {
            ptr = std::move(shared);
            return false;
        }
        return true;
    }
}

namespace DetourNavigator
{
    namespace
    {
        int getMaxRadius(int maxTiles)
        {
            return static_cast<int>(std::ceil(std::sqrt(static_cast<float>(maxTiles) / osg::PIf) + 1));
        }

        TilesPositionsRange makeRange(const TilePosition& center, int radius)
        {
            return TilesPositionsRange{
                .mBegin = center - TilePosition(radius, radius),
                .mEnd = center + TilePosition(radius + 1, radius + 1),
            };
        }

        osg::Vec2f getMinCellGridPosition(const osg::Vec2i& center, int offset, float cellSize)
        {
            const osg::Vec2i cell = center + osg::Vec2i(offset, offset);
            return osg::Vec2f(static_cast<float>(cell.x()) * cellSize, static_cast<float>(cell.y()) * cellSize);
        }

        TilesPositionsRange makeCellGridRange(
            const RecastSettings& settings, ESM::RefId worldspace, const CellGridBounds& bounds)
        {
            const float floatCellSize = static_cast<float>(ESM::getCellSize(worldspace));
            const osg::Vec2f min = getMinCellGridPosition(bounds.mCenter, -bounds.mHalfSize, floatCellSize);
            const osg::Vec2f max = getMinCellGridPosition(bounds.mCenter, bounds.mHalfSize + 1, floatCellSize);
            return TilesPositionsRange{
                .mBegin = getTilePosition(settings, toNavMeshCoordinates(settings, min)),
                .mEnd = getTilePosition(settings, toNavMeshCoordinates(settings, max)),
            };
        }

        TilesPositionsRange makeRange(const Settings& settings, ESM::RefId worldspace,
            const std::optional<CellGridBounds>& bounds, int radius, const TilePosition& center)
        {
            TilesPositionsRange result = makeRange(center, radius);
            if (bounds.has_value())
                result = getIntersection(result, makeCellGridRange(settings.mRecast, worldspace, *bounds));
            return result;
        }

        TilePosition toNavMeshTilePosition(const RecastSettings& settings, const osg::Vec3f& position)
        {
            return getTilePosition(settings, toNavMeshCoordinates(settings, position));
        }
    }

    NavMeshManager::NavMeshManager(const Settings& settings, std::unique_ptr<NavMeshDb>&& db)
        : mSettings(settings)
        , mRecastMeshManager(settings.mRecast)
        , mOffMeshConnectionsManager(settings.mRecast)
        , mAsyncNavMeshUpdater(settings, mRecastMeshManager, mOffMeshConnectionsManager, std::move(db))
    {
    }

    PlayerTiles NavMeshManager::makePlayerTiles(const std::vector<osg::Vec3f>& playerPositions) const
    {
        PlayerTiles result;
        for (const osg::Vec3f& position : playerPositions)
        {
            const TilePosition tile = toNavMeshTilePosition(mSettings.mRecast, position);
            if (std::find(result.mCentres.begin(), result.mCentres.end(), tile) == result.mCentres.end())
                result.mCentres.push_back(tile);
        }
        // Centres share the tiles, so the total never exceeds what the navmesh holds
        result.mMaxTiles
            = std::max(1, mSettings.mMaxTilesNumber / std::max(1, static_cast<int>(result.mCentres.size())));
        return result;
    }

    TilesPositionsRange NavMeshManager::makeRange(ESM::RefId worldspace,
        const std::optional<CellGridBounds>& cellGridBounds, const PlayerTiles& players) const
    {
        std::optional<TilesPositionsRange> result;
        const int radius = getMaxRadius(players.mMaxTiles);
        for (const TilePosition& centre : players.mCentres)
        {
            const TilesPositionsRange range
                = DetourNavigator::makeRange(mSettings, worldspace, cellGridBounds, radius, centre);
            result = result.has_value() ? getUnion(*result, range) : range;
        }
        return result.value_or(TilesPositionsRange{});
    }

    void NavMeshManager::updateBounds(ESM::RefId worldspace, const std::optional<CellGridBounds>& cellGridBounds,
        const osg::Vec3f& playerPosition, const UpdateGuard* guard)
    {
        updateBounds(worldspace, cellGridBounds, std::vector<osg::Vec3f>{ playerPosition }, guard);
    }

    void NavMeshManager::updateBounds(ESM::RefId worldspace, const std::optional<CellGridBounds>& cellGridBounds,
        const std::vector<osg::Vec3f>& playerPositions, const UpdateGuard* guard)
    {
        if (worldspace != mWorldspace)
        {
            mRecastMeshManager.setWorldspace(worldspace, guard);
            for (auto& [agent, cache] : mCache)
                cache = std::make_shared<GuardedNavMeshCacheItem>(++mGenerationCounter, mSettings);
            mWorldspace = worldspace;
        }

        mRecastMeshManager.setRange(makeRange(worldspace, cellGridBounds, makePlayerTiles(playerPositions)), guard);
        mCellGridBounds = cellGridBounds;
    }

    bool NavMeshManager::addObject(const ObjectId id, const CollisionShape& shape, const btTransform& transform,
        const AreaType areaType, const UpdateGuard* guard)
    {
        return mRecastMeshManager.addObject(id, shape, transform, areaType, guard);
    }

    bool NavMeshManager::updateObject(
        const ObjectId id, const btTransform& transform, const AreaType areaType, const UpdateGuard* guard)
    {
        return mRecastMeshManager.updateObject(id, transform, areaType, guard);
    }

    void NavMeshManager::removeObject(const ObjectId id, const UpdateGuard* guard)
    {
        mRecastMeshManager.removeObject(id, guard);
    }

    void NavMeshManager::addWater(const osg::Vec2i& cellPosition, int cellSize, float level, const UpdateGuard* guard)
    {
        mRecastMeshManager.addWater(cellPosition, cellSize, level, guard);
    }

    void NavMeshManager::removeWater(const osg::Vec2i& cellPosition, const UpdateGuard* guard)
    {
        mRecastMeshManager.removeWater(cellPosition, guard);
    }

    void NavMeshManager::addHeightfield(
        const osg::Vec2i& cellPosition, int cellSize, const HeightfieldShape& shape, const UpdateGuard* guard)
    {
        mRecastMeshManager.addHeightfield(cellPosition, cellSize, shape, guard);
    }

    void NavMeshManager::removeHeightfield(const osg::Vec2i& cellPosition, const UpdateGuard* guard)
    {
        mRecastMeshManager.removeHeightfield(cellPosition, guard);
    }

    void NavMeshManager::addAgent(const AgentBounds& agentBounds)
    {
        auto cached = mCache.find(agentBounds);
        if (cached != mCache.end())
            return;
        mCache.emplace(agentBounds, std::make_shared<GuardedNavMeshCacheItem>(++mGenerationCounter, mSettings));
        mPlayerTiles.reset();
        Log(Debug::Debug) << "cache add for agent=" << agentBounds;
    }

    bool NavMeshManager::reset(const AgentBounds& agentBounds)
    {
        const auto it = mCache.find(agentBounds);
        if (it == mCache.end())
            return true;
        if (!resetIfUnique(it->second))
            return false;
        mCache.erase(agentBounds);
        mPlayerTiles.reset();
        return true;
    }

    void NavMeshManager::addOffMeshConnection(
        const ObjectId id, const osg::Vec3f& start, const osg::Vec3f& end, const AreaType areaType)
    {
        mOffMeshConnectionsManager.add(id, OffMeshConnection{ start, end, areaType });

        const auto startTilePosition = getTilePosition(mSettings.mRecast, start);
        const auto endTilePosition = getTilePosition(mSettings.mRecast, end);

        mRecastMeshManager.addChangedTile(startTilePosition);

        if (startTilePosition != endTilePosition)
            mRecastMeshManager.addChangedTile(endTilePosition);
    }

    void NavMeshManager::removeOffMeshConnections(const ObjectId id)
    {
        const auto changedTiles = mOffMeshConnectionsManager.remove(id);
        for (const auto& tile : changedTiles)
            mRecastMeshManager.addChangedTile(tile);
    }

    void NavMeshManager::update(const osg::Vec3f& playerPosition, const UpdateGuard* guard)
    {
        update(std::vector<osg::Vec3f>{ playerPosition }, guard);
    }

    void NavMeshManager::update(const std::vector<osg::Vec3f>& playerPositions, const UpdateGuard* guard)
    {
        PlayerTiles players = makePlayerTiles(playerPositions);
        if (mLastRecastMeshManagerRevision == mRecastMeshManager.getRevision() && mPlayerTiles.has_value()
            && *mPlayerTiles == players)
            return;
        mLastRecastMeshManagerRevision = mRecastMeshManager.getRevision();
        mRecastMeshManager.setRange(makeRange(mWorldspace, mCellGridBounds, players), guard);
        mPlayerTiles = std::move(players);
        const auto changedTiles = mRecastMeshManager.takeChangedTiles(guard);
        const TilesPositionsRange range = mRecastMeshManager.getLimitedObjectsRange();
        for (const auto& [agentBounds, cached] : mCache)
            update(agentBounds, *mPlayerTiles, range, cached, changedTiles);
    }

    void NavMeshManager::update(const AgentBounds& agentBounds, const PlayerTiles& players,
        const TilesPositionsRange& range, const SharedNavMeshCacheItem& cached,
        const std::map<osg::Vec2i, ChangeType>& changedTiles)
    {
        std::map<osg::Vec2i, ChangeType> tilesToPost;
        for (const auto& [k, v] : changedTiles)
            if (shouldAddTile(k, players))
                tilesToPost.emplace(k, v);
        {
            const auto locked = cached->lockConst();
            const auto& navMesh = locked->getImpl();
            // Multiplayer: only the tiles around each centre, not all of the range between distant ones; a tile
            // outside them still in the navmesh is removed below
            const int radius = getMaxRadius(players.mMaxTiles);
            for (std::size_t i = 0; i < players.mCentres.size(); ++i)
            {
                const TilesPositionsRange around = getIntersection(DetourNavigator::makeRange(players.mCentres[i], radius), range);
                getTilesPositions(around, [&](const TilePosition& tile) {
                    for (std::size_t j = 0; j < i; ++j)
                    {
                        const TilesPositionsRange earlier = DetourNavigator::makeRange(players.mCentres[j], radius);
                        if (tile.x() >= earlier.mBegin.x() && tile.x() < earlier.mEnd.x()
                            && tile.y() >= earlier.mBegin.y() && tile.y() < earlier.mEnd.y())
                            return;
                    }
                    if (changedTiles.find(tile) != changedTiles.end() || locked->isEmptyTile(tile))
                        return;
                    const bool shouldAdd = shouldAddTile(tile, players);
                    const bool presentInNavMesh = navMesh.getTileAt(tile.x(), tile.y(), 0) != nullptr;
                    if (shouldAdd && !presentInNavMesh)
                        tilesToPost.emplace(tile, ChangeType::add);
                    else if (!shouldAdd && presentInNavMesh)
                        tilesToPost.emplace(tile, ChangeType::remove);
                });
            }
            locked->forEachTilePosition([&](const TilePosition& tile) {
                if (!shouldAddTile(tile, players))
                    tilesToPost.emplace(tile, ChangeType::remove);
            });
        }
        mAsyncNavMeshUpdater.post(agentBounds, cached, players, mWorldspace, tilesToPost);
        Log(Debug::Debug) << "Cache update posted for agent=" << agentBounds << " centres=" << players.mCentres.size()
                          << " recastMeshManagerRevision=" << mLastRecastMeshManagerRevision;
    }

    void NavMeshManager::wait(WaitConditionType waitConditionType, Loading::Listener* listener)
    {
        mAsyncNavMeshUpdater.wait(waitConditionType, listener);
    }

    SharedNavMeshCacheItem NavMeshManager::getNavMesh(const AgentBounds& agentBounds) const
    {
        return getCached(agentBounds);
    }

    std::map<AgentBounds, SharedNavMeshCacheItem> NavMeshManager::getNavMeshes() const
    {
        return mCache;
    }

    Stats NavMeshManager::getStats() const
    {
        return Stats{
            .mUpdater = mAsyncNavMeshUpdater.getStats(),
            .mRecast = mRecastMeshManager.getStats(),
        };
    }

    RecastMeshTiles NavMeshManager::getRecastMeshTiles() const
    {
        RecastMeshTiles result;
        getTilesPositions(mRecastMeshManager.getLimitedObjectsRange(), [&](const TilePosition& v) {
            if (auto mesh = mRecastMeshManager.getCachedMesh(mWorldspace, v))
                result.emplace(v, std::move(mesh));
        });
        return result;
    }

    SharedNavMeshCacheItem NavMeshManager::getCached(const AgentBounds& agentBounds) const
    {
        const auto cached = mCache.find(agentBounds);
        if (cached != mCache.end())
            return cached->second;
        return SharedNavMeshCacheItem();
    }
}
