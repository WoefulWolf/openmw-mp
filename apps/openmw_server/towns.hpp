#ifndef OPENMW_SERVER_TOWNS_H
#define OPENMW_SERVER_TOWNS_H

#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <osg/Vec2f>

namespace MWWorld
{
    class ESMStore;
}

namespace OMWServer
{
    /// Same-named exterior cells where someone trades, casts or offers travel and a few peaceful people live, in
    /// its streets or in interiors named after it ("Seyda Neen, Arrille's Tradehouse"). Ruins, shrines and
    /// wilderness landmarks have names too but no such people.
    struct Town
    {
        std::string mName;
        std::set<std::pair<int, int>> mCells;
        osg::Vec2f mCentre; // of its cells
    };

    class Towns
    {
    public:
        explicit Towns(const MWWorld::ESMStore& store);

        struct Nearest
        {
            const Town* mTown = nullptr;
            osg::Vec2f mPoint; // the town's point nearest the one asked about; that point itself inside it
        };
        /// Among the towns `allowed` takes, if given
        Nearest nearest(const osg::Vec2f& from, const std::function<bool(const Town&)>& allowed = {}) const;

        const std::vector<Town>& all() const { return mTowns; }

    private:
        std::vector<Town> mTowns;
    };
}

#endif
