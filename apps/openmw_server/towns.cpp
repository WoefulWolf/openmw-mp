#include "towns.hpp"

#include <algorithm>
#include <limits>
#include <map>

#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/esm3/loadland.hpp>
#include <components/misc/strings/lower.hpp>

#include "../openmw/mwworld/esmstore.hpp"

namespace OMWServer
{
    namespace
    {
        // Trading, spells, enchanting, repair; training alone is found in strongholds too
        constexpr int townServices = ESM::NPC::AllItems | ESM::NPC::Spells | ESM::NPC::MagicItems
            | ESM::NPC::Spellmaking | ESM::NPC::Enchanting | ESM::NPC::Repair;
        constexpr int peacefulFight = 70;
        constexpr int townPeople = 4;
    }

    Towns::Towns(const MWWorld::ESMStore& store)
    {
        std::map<std::string, Town, std::less<>> byName;
        const MWWorld::Store<ESM::Cell>& cells = store.get<ESM::Cell>();
        for (auto it = cells.extBegin(); it != cells.extEnd(); ++it)
        {
            if (it->mName.empty())
                continue;
            Town& town = byName[Misc::StringUtils::lowerCase(it->mName)];
            town.mName = it->mName;
            town.mCells.insert({ it->getGridX(), it->getGridY() });
        }
        // An interior's place is the longest named exterior its name starts with
        const auto placeOf = [&](const ESM::Cell& cell) -> std::string {
            std::string name = Misc::StringUtils::lowerCase(cell.mName);
            while (!name.empty())
            {
                if (byName.contains(name))
                    return name;
                if (cell.isExterior())
                    break;
                const std::size_t comma = name.rfind(", ");
                if (comma == std::string::npos)
                    break;
                name.resize(comma);
            }
            return {};
        };
        std::map<std::string, std::pair<int, int>, std::less<>> people; // peaceful, offering a service
        for (const ESM::NPC& npc : store.get<ESM::NPC>())
        {
            const bool placedDead = npc.mNpdtType == ESM::NPC::NPC_DEFAULT && npc.mNpdt.mHealth == 0;
            if (placedDead || npc.mAiData.mFight >= peacefulFight)
                continue;
            const bool service = (npc.mAiData.mServices & townServices) != 0 || !npc.mTransport.mList.empty();
            for (const ESM::Cell* cell : store.getRefCells(npc.mId))
            {
                const std::string place = placeOf(*cell);
                if (place.empty())
                    continue;
                auto& [peaceful, serving] = people[place];
                ++peaceful;
                if (service)
                    ++serving;
            }
        }
        for (auto& [key, town] : byName)
        {
            const auto found = people.find(key);
            if (found == people.end() || found->second.second < 1 || found->second.first < townPeople)
                continue;
            const float cellSize = static_cast<float>(ESM::Land::REAL_SIZE);
            for (const auto& [x, y] : town.mCells)
                town.mCentre += osg::Vec2f(x + 0.5f, y + 0.5f) * cellSize;
            town.mCentre /= static_cast<float>(town.mCells.size());
            mTowns.push_back(std::move(town));
        }
    }

    Towns::Nearest Towns::nearest(const osg::Vec2f& from, const std::function<bool(const Town&)>& allowed) const
    {
        const float cellSize = static_cast<float>(ESM::Land::REAL_SIZE);
        Nearest best;
        float bestDistance = std::numeric_limits<float>::max();
        for (const Town& town : mTowns)
        {
            if (allowed && !allowed(town))
                continue;
            for (const auto& [x, y] : town.mCells)
            {
                const osg::Vec2f point(std::clamp(from.x(), x * cellSize, (x + 1) * cellSize - 1.f),
                    std::clamp(from.y(), y * cellSize, (y + 1) * cellSize - 1.f));
                const float distance = (point - from).length2();
                if (distance < bestDistance)
                {
                    bestDistance = distance;
                    best = { &town, point };
                }
            }
        }
        return best;
    }
}
