#include "netserver.hpp"

#include "containers.hpp"
#include "sharedscripts.hpp"
#include <components/multiplayer/auth/password.hpp>
#include <thread>
#include "worldstore.hpp"
#include "serverconsole.hpp"
#include "savefile.hpp"
#include "headless/nullwindowmanager.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <list>
#include <string_view>

#include <components/debug/debuglog.hpp>
#include <components/loadinglistener/loadinglistener.hpp>
#include <components/esm3/loadacti.hpp>
#include <components/esm3/loadlevlist.hpp>
#include <components/esm3/loadregn.hpp>
#include <components/esm3/loadcrea.hpp>
#include <components/esm3/loadappa.hpp>
#include <components/esm3/loadarmo.hpp>
#include <components/esm3/loadbook.hpp>
#include <components/esm3/loadclot.hpp>
#include <components/esm3/loadcont.hpp>
#include <components/esm3/loaddoor.hpp>
#include <components/esm3/loadingr.hpp>
#include <components/esm3/loadligh.hpp>
#include <components/esm3/loadlock.hpp>
#include <components/esm3/loadmgef.hpp>
#include <components/esm3/loadmisc.hpp>
#include <components/esm3/loadprob.hpp>
#include <components/esm3/loadbody.hpp>
#include <components/esm3/loadbsgn.hpp>
#include <components/esm3/loadclas.hpp>
#include <components/esm3/loadrace.hpp>
#include <components/esm3/loadrepa.hpp>
#include <components/esm3/loadweap.hpp>
#include <components/esm3/loadalch.hpp>
#include <components/esm/util.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/esm3/loadskil.hpp>
#include <components/misc/strings/algorithm.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadgmst.hpp>
#include <components/misc/convert.hpp>
#include <components/misc/rng.hpp>
#include <components/sceneutil/positionattitudetransform.hpp>
#include <components/esm/attr.hpp>
#include <components/misc/constants.hpp>
#include <components/misc/strings/lower.hpp>
#include <components/multiplayer/protocol/codec.hpp>
#include <components/settings/values.hpp>

#include "../openmw/mwbase/environment.hpp"
#include "../openmw/mwbase/dialoguemanager.hpp"
#include "../openmw/mwbase/luamanager.hpp"
#include "../openmw/mwbase/mechanicsmanager.hpp"
#include "../openmw/mwmechanics/drawstate.hpp"
#include "../openmw/mwbase/world.hpp"
#include "../openmw/mwmechanics/creaturestats.hpp"
#include "../openmw/mwmechanics/activespells.hpp"
#include "../openmw/mwmechanics/combat.hpp"
#include "../openmw/mwmechanics/disease.hpp"
#include "../openmw/mwmechanics/alchemy.hpp"
#include "../openmw/mwmechanics/enchanting.hpp"
#include "../openmw/mwmechanics/recharge.hpp"
#include "../openmw/mwmechanics/mechanicsmanagerimp.hpp"
#include "../openmw/mwmechanics/pickpocket.hpp"
#include "../openmw/mwmechanics/repair.hpp"
#include "../openmw/mwmechanics/spellutil.hpp"
#include "../openmw/mwgui/servicehook.hpp"
#include "../openmw/mwgui/tradewindow.hpp"
#include <components/misc/strings/format.hpp>
#include "../openmw/mwmechanics/npcstats.hpp"
#include "../openmw/mwmechanics/magiceffects.hpp"
#include "../openmw/mwworld/inventorystore.hpp"
#include "../openmw/mwmechanics/movement.hpp"
#include "../openmw/mwrender/animation.hpp"
#include "../openmw/mwmechanics/actorutil.hpp"
#include "../openmw/mwlua/luamanagerimp.hpp"
#include "../openmw/mwmechanics/levelledlist.hpp"
#include "../openmw/mwworld/datetimemanager.hpp"
#include "../openmw/mwworld/manualref.hpp"
#include "../openmw/mwmechanics/actors.hpp"
#include "../openmw/mwmechanics/aisequence.hpp"
#include "../openmw/mwmechanics/aipackage.hpp"
#include "../openmw/mwmechanics/aipursue.hpp"
#include "../openmw/mwmechanics/aitravel.hpp"
#include "../openmw/mwmechanics/steering.hpp"
#include "../openmw/mwworld/actionteleport.hpp"
#include "../openmw/mwworld/actiontake.hpp"
#include "../openmw/mwworld/localscripts.hpp"
#include "../openmw/mwscript/interpretercontext.hpp"
#include "../openmw/mwbase/scriptmanager.hpp"
#include "../openmw/mwworld/esmstore.hpp"
#include "../openmw/mwworld/player.hpp"
#include "../openmw/mwworld/worldimp.hpp"
#include "../openmw/mwworld/manualref.hpp"
#include "../openmw/mwworld/cellstore.hpp"
#include "../openmw/mwworld/inventorystore.hpp"
#include "../openmw/mwworld/class.hpp"
#include "../openmw/mwworld/scene.hpp"
#include "../openmw/mwworld/globals.hpp"
#include "../openmw/mwworld/livecellref.hpp"
#include "../openmw/mwworld/worldmodel.hpp"
#include "../openmw/mwphysics/collisiontype.hpp"
#include "../openmw/mwphysics/raycasting.hpp"

#include "remoteplayers.hpp"

#include <components/esm3/esmreader.hpp>

namespace OMWServer
{
    namespace Net = Multiplayer::Net;
    namespace Protocol = Multiplayer::Protocol;

    namespace
    {
        Protocol::Vec3 toWire(const osg::Vec3f& v)
        {
            return { v.x(), v.y(), v.z() };
        }

        osg::Vec3f fromWire(const Protocol::Vec3& v)
        {
            return { v.mX, v.mY, v.mZ };
        }

        // Reports may outpace the body's run speed a bit: animation speed varies over a stride.
        // Unused allowance banks up for inputs that arrive bunched.
        constexpr float reportedSpeedSlack = 1.25f;
        constexpr float reportedSpeedAllowance = 40.f; // units per second
        constexpr float reportedSaving = 0.5f; // seconds
        constexpr float reportedSavingMinimum = 64.f; // units
        // Wall check rays: at the waist and just above the highest step the physics climbs
        constexpr float reportedLowRay = 48.f;
        // Margin over the body's jump height above where it last stood
        constexpr float reportedJumpMargin = 64.f;
        // Ground this close under the feet counts as standing (slopes, steps)
        constexpr float reportedGroundTolerance = 24.f;

        // The body's own cell, the 3x3 grid around it outside, or its interior
        bool inView(const MWWorld::CellStore& cell, const MWWorld::Ptr& body,
            const std::optional<ESM::ExteriorCellLocation>& center)
        {
            if (!body.getCell()->isExterior())
                return &cell == body.getCell();
            const MWWorld::Cell& c = *cell.getCell();
            return center && c.isExterior() && c.getWorldSpace() == center->mWorldspace
                && std::abs(c.getGridX() - center->mX) <= 1 && std::abs(c.getGridY() - center->mY) <= 1;
        }

        Protocol::RefNum toWireRefNum(const ESM::RefNum& refNum)
        {
            return { refNum.mIndex, refNum.mContentFile };
        }

        // Health fraction, 0 to 255
        std::uint8_t healthOf(const MWWorld::Ptr& actor)
        {
            const MWMechanics::DynamicStat<float>& health = actor.getClass().getCreatureStats(actor).getHealth();
            if (health.getModified() <= 0.f)
                return 0;
            const float fraction = std::clamp(health.getCurrent() / health.getModified(), 0.f, 1.f);
            // Alive shows as at least 1, so only the dead read 0.
            return static_cast<std::uint8_t>(std::max(health.getCurrent() > 0.f ? 1.f : 0.f, std::round(fraction * 255.f)));
        }

        std::uint8_t animationFlagsOf(const MWWorld::Ptr& actor)
        {
            using A = Protocol::ActorState;
            const MWMechanics::CreatureStats& stats = actor.getClass().getCreatureStats(actor);
            std::uint8_t flags = 0;
            if (stats.isDead())
                flags |= A::sDead;
            if (stats.getMovementFlag(MWMechanics::CreatureStats::Flag_Run))
                flags |= A::sRun;
            if (stats.getMovementFlag(MWMechanics::CreatureStats::Flag_Sneak))
                flags |= A::sSneak;
            if (stats.getAttackingOrSpell())
                flags |= A::sAttack;
            if (stats.getHitRecovery())
                flags |= A::sHit;
            if (stats.getKnockedDown())
                flags |= A::sKnockdown;
            if (MWBase::Environment::get().getMechanicsManager()->isCastingSpell(actor))
                flags |= A::sCasting;
            return flags;
        }

        // Idle group 2 to 9, 0 for none. Idles have root movement, so clients play the same ones
        std::uint8_t idleOf(const MWWorld::Ptr& actor)
        {
            const MWRender::Animation* animation = MWBase::Environment::get().getWorld()->getAnimation(actor);
            if (animation == nullptr)
                return 0;
            const std::string_view group = animation->getActiveGroup(MWRender::BoneGroup_LowerBody);
            if (group.size() != 5 || !Misc::StringUtils::ciStartsWith(group, "idle") || group[4] < '2' || group[4] > '9')
                return 0;
            return static_cast<std::uint8_t>(group[4] - '0');
        }

        Protocol::ObjectMove objectMoveOf(const MWWorld::Ptr& ptr)
        {
            const ESM::Position& position = ptr.getRefData().getPosition();
            const ESM::RefNum refNum = ptr.getCellRef().getRefNum();
            Protocol::ObjectMove move{ { refNum.mIndex, refNum.mContentFile },
                { position.pos[0], position.pos[1], position.pos[2] },
                { position.rot[0], position.rot[1], position.rot[2] } };
            const osg::Quat attitude = ptr.getRefData().getBaseNode() != nullptr
                ? ptr.getRefData().getBaseNode()->getAttitude()
                : Misc::Convert::makeOsgQuat(position);
            for (int i = 0; i < 4; ++i)
                move.mAttitude[i] = static_cast<float>(attitude[i]);
            return move;
        }

        // Moved or rotated by a script
        bool movedFromContent(const MWWorld::Ptr& ptr)
        {
            if (ptr.getClass().isActor() || ptr.getType() == ESM::Door::sRecordId || ptr.mRef->isDeleted()
                || !ptr.getCellRef().getRefNum().hasContentFile())
                return false;
            const ESM::Position& now = ptr.getRefData().getPosition();
            const ESM::Position& placed = ptr.getCellRef().getPosition();
            for (int i = 0; i < 3; ++i)
                if (std::abs(now.pos[i] - placed.pos[i]) > 0.5f || std::abs(now.rot[i] - placed.rot[i]) > 0.001f)
                    return true;
            // Turned as drawn only (RotateWorld).
            if (ptr.getRefData().getBaseNode() == nullptr)
                return false;
            const osg::Quat drawn = ptr.getRefData().getBaseNode()->getAttitude();
            const osg::Quat stated = Misc::Convert::makeOsgQuat(now);
            return std::abs(drawn.asVec4() * stated.asVec4()) < 0.99999;
        }

        // In snapshots: 10 a second
        constexpr std::uint32_t objectMovesEvery = 3;

        constexpr float presentationRange = 4096.f;

        // Long enough for the death animation to play out
        constexpr auto respawnDelay = std::chrono::seconds(6);
        // Max wait for the cells outside town to load
        constexpr auto respawnOutsideWait = std::chrono::seconds(15);
        // Beyond guards' sight (actor processing range, 7168), with room to walk about
        constexpr float respawnGuardClearance = 8192.f;
        // Added to a hostile's attack reach
        constexpr float respawnHostileMargin = 1024.f;
        // Wanted characters come back at a random one of the first this many good spots
        constexpr std::size_t respawnChoices = 16;

        // Where the nearest door out of an interior leads, as the engine's marker search finds it
        std::optional<osg::Vec3f> exteriorExit(const MWWorld::CellStore& from)
        {
            MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
            std::set<ESM::RefId> checked{ from.getCell()->getId() };
            std::vector<ESM::RefId> current{ from.getCell()->getId() };
            while (!current.empty())
            {
                std::vector<ESM::RefId> next;
                for (const ESM::RefId& id : current)
                {
                    MWWorld::CellStore* cell = worldModel.findCell(id);
                    if (cell == nullptr)
                        continue;
                    for (const MWWorld::LiveCellRef<ESM::Door>& door : cell->getReadOnlyDoors().mList)
                    {
                        if (!door.mRef.getTeleport())
                            continue;
                        if (door.mRef.getDestCell().is<ESM::ESM3ExteriorCellRefId>())
                            return door.mRef.getDoorDest().asVec3();
                        if (checked.insert(door.mRef.getDestCell()).second)
                            next.push_back(door.mRef.getDestCell());
                    }
                }
                current = std::move(next);
            }
            return std::nullopt;
        }
        // Max chase distance outside from where a fight started (a cell; vanilla has none)
        constexpr float chaseLimit = 8192.f;
        // Farther than this from home counts as away, to be put back if its cell unloads
        constexpr float chaseAway = 512.f;
        // Leg length when the way back is beyond the engine's travel limit (7168)
        constexpr float chaseLeg = 6000.f;
        // Good spots count only this much farther than the first one
        constexpr float respawnSpread = 3072.f;

        bool isTakeable(const MWWorld::Ptr& ptr)
        {
            switch (ptr.getType())
            {
                case ESM::Apparatus::sRecordId:
                case ESM::Armor::sRecordId:
                case ESM::Book::sRecordId:
                case ESM::Clothing::sRecordId:
                case ESM::Ingredient::sRecordId:
                case ESM::Lockpick::sRecordId:
                case ESM::Miscellaneous::sRecordId:
                case ESM::Potion::sRecordId:
                case ESM::Probe::sRecordId:
                case ESM::Repair::sRecordId:
                case ESM::Weapon::sRecordId:
                    return true;
                case ESM::Light::sRecordId:
                    return ptr.getClass().isItem(ptr); // carried lights only
                default:
                    return false;
            }
        }

        std::vector<Protocol::InventoryItem> inventoryOf(const MWWorld::Ptr& actor)
        {
            MWWorld::InventoryStore& store = actor.getClass().getInventoryStore(actor);
            std::map<const MWWorld::LiveCellRefBase*, int> slots;
            for (int slot = 0; slot < MWWorld::InventoryStore::Slots; ++slot)
            {
                const MWWorld::ContainerStoreIterator equipped = store.getSlot(slot);
                if (equipped != store.end())
                    slots[equipped->mRef] = slot;
            }
            std::vector<Protocol::InventoryItem> items;
            for (MWWorld::ContainerStoreIterator it = store.begin(); it != store.end(); ++it)
            {
                const MWWorld::Ptr item = *it;
                const auto slot = slots.find(item.mRef);
                items.push_back(Containers::itemOf(item, slot == slots.end() ? -1 : slot->second));
            }
            return items;
        }

        std::vector<Protocol::InventoryItem> equipmentOf(const MWWorld::Ptr& actor)
        {
            std::vector<Protocol::InventoryItem> items;
            MWWorld::InventoryStore& store = actor.getClass().getInventoryStore(actor);
            for (int slot = 0; slot < MWWorld::InventoryStore::Slots; ++slot)
            {
                const MWWorld::ContainerStoreIterator equipped = store.getSlot(slot);
                if (equipped != store.end())
                    items.push_back({ equipped->getCellRef().getRefId().serializeText(), 1, static_cast<std::int8_t>(slot) });
            }
            return items;
        }

        std::uint64_t refKey(const ESM::RefNum& refNum)
        {
            return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(refNum.mContentFile)) << 32) | refNum.mIndex;
        }

        Protocol::CharacterStats characterOf(const MWWorld::Ptr& actor)
        {
            const MWMechanics::NpcStats& stats = actor.getClass().getNpcStats(actor);
            const MWWorld::ESMStore& store = *MWBase::Environment::get().getESMStore();
            Protocol::CharacterStats character;
            character.mLevel = stats.getLevel();
            character.mClass = actor.get<ESM::NPC>()->mBase->mClass.serializeText();
            for (const ESM::Attribute& attribute : store.get<ESM::Attribute>())
                character.mAttributes.push_back({ attribute.mId.serializeText(),
                    stats.getAttribute(attribute.mId).getBase(), stats.getSkillIncreasesForAttribute(attribute.mId),
                    stats.getAttribute(attribute.mId).getDamage() });
            for (const ESM::Skill& skill : store.get<ESM::Skill>())
                character.mSkills.push_back({ skill.mId.serializeText(), stats.getSkill(skill.mId).getBase(), 0,
                    stats.getSkill(skill.mId).getDamage() });
            for (const ESM::Spell* spell : stats.getSpells())
                character.mSpells.push_back(spell->mId.serializeText());
            character.mBounty = stats.getBounty();
            character.mLevelProgress = stats.getLevelProgress();
            return character;
        }

        bool sameCharacter(const Protocol::CharacterStats& a, const Protocol::CharacterStats& b)
        {
            const auto same = [](const std::vector<Protocol::StatValue>& x, const std::vector<Protocol::StatValue>& y) {
                return std::equal(x.begin(), x.end(), y.begin(), y.end(),
                    [](const Protocol::StatValue& l, const Protocol::StatValue& r) {
                        return l.mId == r.mId && l.mBase == r.mBase && l.mIncreases == r.mIncreases
                            && l.mDamage == r.mDamage;
                    });
            };
            return a.mLevel == b.mLevel && a.mClass == b.mClass && same(a.mAttributes, b.mAttributes)
                && same(a.mSkills, b.mSkills) && a.mSpells == b.mSpells && a.mBounty == b.mBounty
                && a.mLevelProgress == b.mLevelProgress;
        }

        bool sameInventory(const std::vector<Protocol::InventoryItem>& a, const std::vector<Protocol::InventoryItem>& b)
        {
            return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                [](const Protocol::InventoryItem& x, const Protocol::InventoryItem& y) {
                    // Enchantment charge in whole points, as shown: it creeps back every frame
                    return x.mRecord == y.mRecord && x.mCount == y.mCount && x.mSlot == y.mSlot
                        && x.mCharge == y.mCharge
                        && static_cast<int>(x.mEnchantCharge) == static_cast<int>(y.mEnchantCharge)
                        && x.mSoul == y.mSoul;
                });
        }

        constexpr float dropReach = 512.f;

        Protocol::ObjectPlaced placedMessage(const MWWorld::Ptr& placed)
        {
            const ESM::RefNum refNum = placed.getCellRef().getRefNum();
            Protocol::ObjectPlaced message;
            message.mRefNum = { refNum.mIndex, refNum.mContentFile };
            message.mRecord = placed.getCellRef().getRefId().serializeText();
            message.mCount = placed.getCellRef().getCount();
            message.mPosition = toWire(placed.getRefData().getPosition().asVec3());
            message.mYaw = placed.getRefData().getPosition().rot[2];
            message.mRotX = placed.getRefData().getPosition().rot[0];
            message.mRotY = placed.getRefData().getPosition().rot[1];
            message.mScale = placed.getCellRef().getScale();
            if (!placed.getCell()->isExterior())
                message.mCell = placed.getCell()->getCell()->getId().serializeText();
            message.mCharge = placed.getCellRef().getCharge();
            message.mEnchantCharge = placed.getCellRef().getEnchantmentCharge();
            if (!placed.getCellRef().getSoul().empty())
                message.mSoul = placed.getCellRef().getSoul().serializeText();
            return message;
        }

        // Slack over the activation distance for client-server latency
        constexpr float activationSlack = 128.f;

        bool isScriptsFile(const std::string& lowerCaseName)
        {
            return lowerCaseName.ends_with(".omwscripts");
        }

        // The towns a character's explored map marks (its global map record's markers); the map image is skipped
        void readMapMarkers(const std::vector<std::byte>& map, std::set<std::pair<int, int>>& into)
        {
            ESM::ESMReader reader;
            reader.open(
                std::make_unique<std::istringstream>(std::string(reinterpret_cast<const char*>(map.data()), map.size())),
                "map");
            while (reader.hasMoreRecs())
            {
                const std::uint32_t type = reader.getRecName().toInt();
                reader.getRecHeader();
                if (type != ESM::REC_GMAP)
                {
                    reader.skipRecord();
                    continue;
                }
                while (reader.hasMoreSubs())
                {
                    if (!reader.isNextSub("MRK_"))
                    {
                        reader.getSubName();
                        reader.skipHSub();
                        continue;
                    }
                    reader.getSubHeader();
                    std::int32_t x = 0;
                    std::int32_t y = 0;
                    reader.getT(x);
                    reader.getT(y);
                    into.insert({ x, y });
                }
            }
        }
    }

    namespace
    {
        // Routes a story's message boxes and choices to this player while alive
        struct NoticeCapture
        {
            NoticeCapture(std::vector<std::string>& sink, NullWindowManager::Choices& choices)
            {
                NullWindowManager::setMessageSink(&sink);
                NullWindowManager::setChoices(&choices);
            }
            ~NoticeCapture()
            {
                NullWindowManager::setMessageSink(nullptr);
                NullWindowManager::setChoices(nullptr);
            }
        };

        // Changes when an entry, stage or heard topic is added
        std::uint64_t journalSummary(const MWDialogue::Journal& journal)
        {
            std::uint64_t summary = journal.getEntries().size();
            for (const auto& [id, quest] : journal.getQuests())
                summary = summary * 1000003 + std::hash<std::string>()(id.serializeText()) + quest.getIndex() * 2
                    + (quest.isFinished() ? 1 : 0);
            for (const auto& [id, topic] : journal.getTopics())
                summary = summary * 1000003 + std::hash<std::string>()(id.serializeText())
                    + static_cast<std::uint64_t>(std::distance(topic.begin(), topic.end()));
            return summary;
        }
    }

    NetServer::NetServer(Settings settings, RemotePlayers& players, Storage& storage, StoryServices stories)
        : mSettings(std::move(settings))
        , mBodies(players)
        , mStorage(storage)
        , mStories(stories)
    {
        Story::setBaseline([this](const ESM::RefNum& refNum) -> std::optional<bool> {
            const auto found = mPhaseBaseline.find(refKey(refNum));
            return found == mPhaseBaseline.end() ? std::nullopt : std::optional<bool>(found->second.second);
        });
        for (std::string& file : mSettings.mContentFiles)
            file = Misc::StringUtils::lowerCase(file);
        // Scripts add no records: a server-only mod's, or a client's own, may differ
        std::erase_if(mSettings.mContentFiles, isScriptsFile);
    }

    NetServer::~NetServer()
    {
        Story::setBaseline({});
        MWMechanics::AiPursue::setArrestHook({});
        MWWorld::World::setJailHook({});
        MWMechanics::Actors::setNoticeGate({});
        MWWorld::CellStore::setRespawnHook({});
        MWWorld::World::setTransformHook({});
        MWWorld::World::setCastHook({});
        MWWorld::World::setAdjustHook({});
        MWMechanics::setToolHooks({}, {});
        MWMechanics::setActorMessageHook({});
        MWMechanics::setFightTermHook({});
        MWMechanics::setCrimeWitnessesHook({});
        MWMechanics::setMarkHooks({}, {});
        MWLua::LuaManager::setPlayerBodies({}, {});
    }

    void NetServer::restoreWorld()
    {
        const std::vector<std::string>& contentFiles = MWBase::Environment::get().getWorld()->getContentFiles();
        // Made spells, enchanted items and potions before anything that holds them; the counter last
        for (auto& [key, data] : mStorage.loadAllNow("record"))
        {
            try
            {
                CreatedRecords::apply(data);
                if (key != "counter")
                    mCreatedRecords.push_back(std::move(data));
            }
            catch (const std::exception& e)
            {
                Log(Debug::Error) << "Storage: cannot read the made record " << key << ": " << e.what();
            }
        }
        MWBase::Environment::get().getWorld()->getStore().rebuildIdsIndex();
        if (!mCreatedRecords.empty())
            Log(Debug::Info) << "Storage: " << mCreatedRecords.size() << " made records restored";
        if (const auto time = mStorage.loadNow("world", "time"))
            OMWServer::restoreWorld(*time, contentFiles);
        if (const auto baseline = mStorage.loadNow("world", "phase baseline"))
        {
            for (std::size_t at = 0; at + 9 <= baseline->size(); at += 9)
            {
                ESM::RefNum refNum;
                std::uint32_t contentFile = 0;
                for (int i = 0; i < 4; ++i)
                {
                    refNum.mIndex |= std::to_integer<std::uint32_t>((*baseline)[at + i]) << (8 * i);
                    contentFile |= std::to_integer<std::uint32_t>((*baseline)[at + 4 + i]) << (8 * i);
                }
                refNum.mContentFile = static_cast<std::int32_t>(contentFile);
                mPhaseBaseline[refKey(refNum)] = { refNum, (*baseline)[at + 8] != std::byte{ 0 } };
            }
        }

        // Read as the engine reads a save's cells; an active cell (the engine player's) is left alone
        const auto start = std::chrono::steady_clock::now();
        std::set<std::string> active;
        for (const MWWorld::CellStore* cell : MWBase::Environment::get().getWorldScene()->getActiveCells())
            active.insert(cellKey(*cell));
        std::size_t restored = 0;
        std::size_t bytes = 0;
        for (const auto& [key, data] : mStorage.loadAllNow("cell"))
        {
            if (active.contains(key))
            {
                Log(Debug::Warning) << "Storage: " << key << " is active at startup; its stored state is not read";
                continue;
            }
            try
            {
                restoreCell(data, contentFiles);
                mSavedCells[key]
                    = std::hash<std::string_view>()(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()));
                ++restored;
                bytes += data.size();
            }
            catch (const std::exception& e)
            {
                Log(Debug::Error) << "Storage: cannot read cell " << key << ": " << e.what();
            }
        }
        Log(Debug::Info) << "Storage: " << restored << " cells restored (" << bytes / 1024 << " KiB) in "
                         << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count()
                         << " ms; game time " << MWBase::Environment::get().getWorld()->getGlobalInt(MWWorld::Globals::sDaysPassed)
                         << " days, hour " << MWBase::Environment::get().getWorld()->getGlobalFloat(MWWorld::Globals::sGameHour);
    }

    bool NetServer::start()
    {
        // Don't hand out refnums that stored characters' items still hold
        try
        {
            if (const auto data = mStorage.loadNow("world", "last generated reference"); data && data->size() == 8)
            {
                ESM::RefNum stored;
                std::uint32_t contentFile = 0;
                for (int i = 0; i < 4; ++i)
                {
                    stored.mIndex |= std::to_integer<std::uint32_t>((*data)[i]) << (8 * i);
                    contentFile |= std::to_integer<std::uint32_t>((*data)[4 + i]) << (8 * i);
                }
                stored.mContentFile = static_cast<std::int32_t>(contentFile);
                MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
                if (stored.mIndex > worldModel.getLastGeneratedRefNum().mIndex)
                    worldModel.setLastGeneratedRefNum(stored);
                Log(Debug::Info) << "Storage: generated reference numbers continue from " << stored.mIndex;
            }
            restoreWorld();
            // Unique and quest items, from the content, before anyone joins
            mLoot.classify(*MWBase::Environment::get().getESMStore());
            mRespawns.setMinuteSeconds(mSettings.mRespawnMinuteSeconds);
            if (const auto respawns = mStorage.loadNow("world", "respawns"))
                mRespawns.decode(*respawns);
            Log(Debug::Info) << "Respawn: " << mRespawns.pendingCount() << " objects wait to come back";
            // What is due comes back as a cell loads, before it enters the scene.
            mRespawns.setPlayers(Respawns::Players{
                .mInTheWay = [this](const MWWorld::Ptr& actor) { return inTheWayOfRespawn(actor); },
                .mIn = [this](const ESM::RefId& cell) { return anyoneIn(cell); },
                .mCharacterOf = [this](const ESM::RefNum& body) { return characterWithBody(body); },
                .mKillerKeepsDead = [this](const std::string& character, const ESM::RefNum& actor,
                                        const ESM::RefId& record) { return keepDeadFor(character, actor, record); },
            });
            MWMechanics::AiPursue::setArrestHook(
                [this](const MWWorld::Ptr& guard, const MWWorld::Ptr& target) { return arrest(guard, target); });
            MWWorld::World::setJailHook([this](const MWWorld::Ptr& body) { sentenceToJail(body); });
            // Skill progression is a player script; run it on each player's body with its packages
            MWLua::LuaManager::setPlayerBodies(
                [this](const MWWorld::Ptr& ptr) {
                    return ptr.getType() == ESM::NPC::sRecordId && mBodies.isBodyRecord(ptr.getCellRef().getRefId());
                },
                { "scripts/omw/skillhandlers.lua", "scripts/omw/playerskillhandlers.lua" });
            // Each character's Mark is its own, kept with its story
            MWMechanics::setMarkHooks(
                [this](const MWWorld::Ptr& actor) {
                    Player* player = playerWithBody(actor);
                    if (player == nullptr || !player->mStory)
                        return;
                    player->mStory->mark()
                        = Story::Mark{ actor.getCell()->getCell()->getId(), actor.getRefData().getPosition() };
                    Log(Debug::Info) << "Magic: " << player->mName << " marks " << actor.getCell()->getCell()->getId();
                },
                [this](const MWWorld::Ptr& actor) -> std::optional<std::pair<ESM::RefId, ESM::Position>> {
                    Player* player = playerWithBody(actor);
                    if (player == nullptr || !player->mStory || !player->mStory->mark())
                        return std::nullopt;
                    Log(Debug::Info) << "Magic: " << player->mName << " recalls to " << player->mStory->mark()->mCell;
                    return std::make_pair(player->mStory->mark()->mCell, player->mStory->mark()->mPosition);
                });
            // A crime's witnesses react with how they stand with the offender: their disposition and Fight change
            // for that character only
            MWMechanics::setCrimeWitnessesHook(
                [this](const MWWorld::Ptr& offender, const std::vector<MWWorld::Ptr>& witnesses, bool begin) {
                    if (!begin)
                    {
                        if (!mCrimeSwaps.empty())
                            mCrimeSwaps.pop_back();
                        return;
                    }
                    Player* player = playerWithBody(offender);
                    mCrimeSwaps.push_back(player != nullptr && player->mStory
                            ? std::make_unique<ActorSwap>(*player->mStory)
                            : nullptr);
                    if (mCrimeSwaps.back())
                        for (const MWWorld::Ptr& witness : witnesses)
                            mCrimeSwaps.back()->use(witness);
                });
            // Whether an actor attacks a player is reckoned by how it stands with that character
            MWMechanics::setFightTermHook(
                [this](const MWWorld::Ptr& actor, const MWWorld::Ptr& target, int& disposition, int& fight) {
                    if (Player* player = playerWithBody(target); player != nullptr && player->mStory)
                        player->mStory->relation(actor, target, disposition, fight);
                });
            // Messages the engine shows the player go to the player whose body they are for
            MWMechanics::setActorMessageHook([this](const MWWorld::Ptr& actor, std::string_view message) {
                Player* player = playerWithBody(actor);
                if (player == nullptr)
                    return false;
                Log(Debug::Info) << "Notice: " << player->mName << " is told \"" << message << "\"";
                player->mNotices.emplace_back(message);
                return true;
            });
            // A body picks or probes what its client aimed at, once, with the story's lock in place
            MWMechanics::setToolHooks(
                [this](const MWWorld::Ptr& actor) -> MWWorld::Ptr {
                    Player* player = playerWithBody(actor);
                    if (player == nullptr)
                        return {};
                    if (!player->mToolTarget)
                    {
                        Log(Debug::Verbose) << "Security: " << player->mName << " swings at nothing";
                        return {};
                    }
                    const ESM::RefNum refNum = *player->mToolTarget;
                    player->mToolTarget.reset();
                    MWWorld::Ptr target = MWBase::Environment::get().getWorldModel()->getPtr(refNum);
                    if (target.isEmpty() || !target.isInCell() || !target.getRefData().isEnabled()
                        || !visibleFor(*player, target)
                        || target.getCell()->getCell()->getWorldSpace() != actor.getCell()->getCell()->getWorldSpace()
                        || (target.getRefData().getPosition().asVec3() - actor.getRefData().getPosition().asVec3()).length()
                            > MWBase::Environment::get().getWorld()->getMaxActivationDistance() + activationSlack)
                        return {};
                    if (player->mStory)
                    {
                        const auto own = player->mStory->locks().find(refNum);
                        if (own != player->mStory->locks().end())
                        {
                            MWWorld::CellRef& ref = target.getCellRef();
                            player->mToolWorldLock = Story::Lock{ ref.getLockLevel(), ref.isLocked() };
                            ref.setLockLevel(own->second.mLevel);
                            ref.setLocked(own->second.mLocked);
                        }
                    }
                    return target;
                },
                [this](const MWWorld::Ptr& actor, const MWWorld::Ptr& target, std::string_view message) {
                    Player* player = playerWithBody(actor);
                    if (player == nullptr)
                        return;
                    MWWorld::CellRef& ref = target.getCellRef();
                    if (player->mToolWorldLock)
                    {
                        // Picked in the story: its lock changes, the world's stays
                        player->mStory->locks()[ref.getRefNum()] = Story::Lock{ ref.getLockLevel(), ref.isLocked() };
                        ref.setLockLevel(player->mToolWorldLock->mLevel);
                        ref.setLocked(player->mToolWorldLock->mLocked);
                        player->mToolWorldLock.reset();
                    }
                    // The tool is gone once its uses are spent
                    MWWorld::InventoryStore& inventory = actor.getClass().getInventoryStore(actor);
                    const MWWorld::ContainerStoreIterator tool = inventory.getSlot(MWWorld::InventoryStore::Slot_CarriedRight);
                    Log(Debug::Info) << "Security: " << player->mName << " uses "
                                     << (tool != inventory.end() ? tool->getCellRef().getRefId().toDebugString()
                                                                 : std::string("its last use"))
                                     << " on " << ref.getRefId() << ": " << message << " (lock " << ref.getLockLevel()
                                     << (ref.isLocked() ? ", locked" : ", open") << ", trap "
                                     << (ref.getTrap().empty() ? std::string("none") : ref.getTrap().toDebugString())
                                     << "); Security "
                                     << actor.getClass().getNpcStats(actor).getSkill(ESM::Skill::Security).getBase()
                                     << ", progress "
                                     << actor.getClass().getNpcStats(actor).getSkill(ESM::Skill::Security).getProgress();
                    if (!message.empty())
                        player->mNotices.emplace_back(message);
                });
            // Actors and doors have their own state in snapshots
            MWWorld::World::setTransformHook([this](const MWWorld::Ptr& ptr) {
                if (ptr.isInCell() && !ptr.getClass().isActor() && ptr.getType() != ESM::Door::sRecordId
                    && ptr.getCellRef().getRefNum().isSet())
                    mMovedObjects.insert(ptr.getCellRef().getRefNum());
            });
            // A body teleported outside waits for the ground around it to load
            MWWorld::World::setAdjustHook([this](const MWWorld::Ptr& ptr) { return mBodies.holdAdjust(ptr); });
            // Clients show no bolt for a failed cast
            MWWorld::World::setCastHook([this](const MWWorld::Ptr& caster, bool succeeded) {
                if (!caster.isInCell() || !caster.getCellRef().getRefNum().isSet())
                    return;
                mCastsEnded.push_back(CastEnded{ caster.getCellRef().getRefNum(),
                    caster.getRefData().getPosition().asVec3(), caster.getCell()->getCell()->getWorldSpace(),
                    succeeded });
                if (const Player* player = playerWithBody(caster))
                    Log(Debug::Info) << "Cast: " << player->mName << "'s cast " << (succeeded ? "works" : "fails");
            });
            MWMechanics::Actors::setNoticeGate([this](const MWWorld::Ptr& actor) {
                if (mReturning.empty() || !actor.getCellRef().getRefNum().isSet())
                    return true;
                const auto returning = mReturning.find(actor.getCellRef().getRefNum());
                return returning == mReturning.end() || !returning->second.mGaveUp;
            });
            MWWorld::CellStore::setRespawnHook([this](MWWorld::CellStore& cell) {
                tellRestored(mRespawns.restore(cell, Respawns::Clock::now()));
            });
        }
        catch (const std::exception& e)
        {
            Log(Debug::Error) << "Storage: " << e.what();
            return false;
        }

        std::string error;
        mEndpoint = Net::Endpoint::listen(mSettings.mPort, error);
        if (!mEndpoint)
        {
            Log(Debug::Error) << "Network: " << error;
            return false;
        }
        Log(Debug::Info) << "Network: listening on port " << mSettings.mPort << ", players join at "
                         << mSettings.mSpawnLocation;
        return true;
    }

    void NetServer::send(Net::ConnectionId connection, const Protocol::ServerMessage& message, Net::Delivery delivery)
    {
        // Held until the end of the tick, after what they report is saved
        if (const auto found = mPlayers.find(connection);
            found != mPlayers.end() && (found->second.mJoined || found->second.mLoading))
            found->second.mThisTick.push_back(Outgoing{ Protocol::encode(message), delivery });
        else
            mEndpoint->send(connection, Protocol::encode(message), delivery);
    }

    void NetServer::flushHeld()
    {
        const std::uint64_t committed = mStorage.committed();
        for (auto it = mClosing.begin(); it != mClosing.end();)
        {
            if (it->mCommit > committed)
            {
                ++it;
                continue;
            }
            const Closing closing = std::move(*it);
            it = mClosing.erase(it);
            mEndpoint->send(closing.mConnection, Protocol::encode(Protocol::ServerMessage(closing.mInfo)),
                Net::Delivery::Reliable);
            mEndpoint->close(closing.mConnection, "account answered");
            disconnect(closing.mConnection, "account answered");
        }
        for (auto& [connection, player] : mPlayers)
        {
            while (!player.mHeld.empty() && player.mHeld.front().mCommit <= committed)
            {
                for (Outgoing& message : player.mHeld.front().mMessages)
                    mEndpoint->send(connection, std::move(message.mData), message.mDelivery);
                player.mHeld.pop_front();
            }
        }
    }

    std::uint64_t NetServer::commitWithWorld(std::vector<Storage::Write> writes)
    {
        const ESM::RefNum last = MWBase::Environment::get().getWorldModel()->getLastGeneratedRefNum();
        std::vector<std::byte> data(8);
        for (int i = 0; i < 4; ++i)
        {
            data[i] = static_cast<std::byte>((last.mIndex >> (8 * i)) & 0xff);
            data[4 + i] = static_cast<std::byte>((static_cast<std::uint32_t>(last.mContentFile) >> (8 * i)) & 0xff);
        }
        writes.push_back(Storage::Write{ "world", "last generated reference", std::move(data) });
        writes.push_back(Storage::Write{ "world", "respawns", mRespawns.encode() });
        std::vector<std::byte> baseline;
        for (const auto& [key, entry] : mPhaseBaseline)
        {
            for (int i = 0; i < 4; ++i)
                baseline.push_back(static_cast<std::byte>((entry.first.mIndex >> (8 * i)) & 0xff));
            for (int i = 0; i < 4; ++i)
                baseline.push_back(
                    static_cast<std::byte>((static_cast<std::uint32_t>(entry.first.mContentFile) >> (8 * i)) & 0xff));
            baseline.push_back(static_cast<std::byte>(entry.second ? 1 : 0));
        }
        writes.push_back(Storage::Write{ "world", "phase baseline", std::move(baseline) });
        writes.push_back(Storage::Write{ "world", "time", encodeWorld(MWBase::Environment::get().getWorld()->getContentFiles()) });
        return mStorage.commit(std::move(writes));
    }

    std::optional<Storage::Write> NetServer::saveCellIfChanged(MWWorld::CellStore& cell)
    {
        // The engine's own player has a cell of its own; skip it
        if (!cell.hasState() || &cell == MWBase::Environment::get().getWorld()->getPlayerPtr().getCell())
            return std::nullopt;
        std::vector<std::byte> data = encodeCell(cell, MWBase::Environment::get().getWorld()->getContentFiles(),
            [this](const MWWorld::LiveCellRefBase& ref) { return mBodies.isBody(ref.mRef.getRefNum()); });
        const std::size_t hash
            = std::hash<std::string_view>()(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()));
        std::string key = cellKey(cell);
        const auto saved = mSavedCells.find(key);
        if (saved != mSavedCells.end() && saved->second == hash)
            return std::nullopt;
        mSavedCells[key] = hash;
        return Storage::Write{ "cell", std::move(key), std::move(data) };
    }

    std::optional<Storage::Write> NetServer::saveIfChanged(Player& player)
    {
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        if (body.isEmpty() || !player.mWelcomed)
            return std::nullopt;
        keepCrimes(player, body);
        std::vector<std::byte> data
            = encodeCharacter(captureCharacter(body), MWBase::Environment::get().getWorld()->getContentFiles(),
                player.mStory.get());
        if (data == player.mSavedCharacter)
            return std::nullopt;
        player.mSavedCharacter = data;
        return Storage::Write{ "character", Misc::StringUtils::lowerCase(player.mName), std::move(data) };
    }

    void NetServer::endTick()
    {
        std::vector<Storage::Write> writes;
        std::set<MWWorld::CellStore*> cells; // to save with this tick's commit
        const auto saveCell = [&](MWWorld::CellStore* cell) {
            if (!cells.insert(cell).second)
                return;
            try
            {
                if (std::optional<Storage::Write> write = saveCellIfChanged(*cell))
                    writes.push_back(std::move(*write));
            }
            catch (const std::exception& e)
            {
                Log(Debug::Error) << "Storage: cannot save " << cellKey(*cell) << ": " << e.what();
            }
        };

        // Released cells keep their state in memory and are saved one per tick
        const MWWorld::Scene::CellStoreCollection& active = MWBase::Environment::get().getWorldScene()->getActiveCells();
        for (MWWorld::CellStore* cell : mActiveCells)
        {
            if (!active.contains(cell))
                mReleasedCells.push_back(cell);
        }
        mActiveCells.clear();
        mActiveCells.insert(active.begin(), active.end());
        if (!mReleasedCells.empty())
        {
            saveCell(mReleasedCells.front());
            mReleasedCells.pop_front();
        }

        // Characters are saved evenly over the round, so no tick saves them all
        const std::size_t ticksPerCheckpoint
            = std::max<std::size_t>(1, static_cast<std::size_t>(mSettings.mCheckpointSeconds * mSettings.mTickRate));
        if (mCheckpointTick == 0)
        {
            mCheckpointNames.clear();
            for (const auto& [connection, player] : mPlayers)
                mCheckpointNames.push_back(Misc::StringUtils::lowerCase(player.mName));
            for (const auto& [key, lingering] : mLingering)
                mCheckpointNames.push_back(key);
            mCheckpointRoundSize = mCheckpointNames.size();
        }
        ++mCheckpointTick;
        const std::size_t dueBy = (mCheckpointRoundSize * mCheckpointTick + ticksPerCheckpoint - 1) / ticksPerCheckpoint;
        bool characterSaved = false;
        while (!mCheckpointNames.empty() && mCheckpointRoundSize - mCheckpointNames.size() < dueBy)
        {
            const std::string name = std::move(mCheckpointNames.front());
            mCheckpointNames.pop_front();
            Player* player = nullptr;
            for (auto& [connection, online] : mPlayers)
            {
                if (Misc::StringUtils::ciEqual(online.mName, name))
                    player = &online;
            }
            if (player == nullptr)
            {
                if (const auto it = mLingering.find(name); it != mLingering.end())
                    player = &it->second.mPlayer;
            }
            if (player == nullptr)
                continue; // gone; saved when it left
            try
            {
                if (std::optional<Storage::Write> write = saveIfChanged(*player))
                {
                    writes.push_back(std::move(*write));
                    characterSaved = true;
                }
            }
            catch (const std::exception& e)
            {
                Log(Debug::Error) << "Storage: cannot save " << player->mName << ": " << e.what();
            }
        }
        if (mCheckpointTick >= ticksPerCheckpoint)
            mCheckpointTick = 0;

        std::vector<Player*> waiting;
        for (auto& [connection, player] : mPlayers)
        {
            if (!player.mSaveBeforeTelling)
                continue;
            try
            {
                if (std::optional<Storage::Write> write = saveIfChanged(player))
                    writes.push_back(std::move(*write));
            }
            catch (const std::exception& e)
            {
                Log(Debug::Error) << "Storage: cannot save " << player.mName << ": " << e.what();
            }
            if (player.mSaveBeforeTelling)
            {
                // Gain and source cell in one transaction, so a crash can't duplicate or lose items
                if (const MWWorld::Ptr body = mBodies.find(player.mBody); !body.isEmpty())
                    player.mTouchedCells.insert(body.getCell());
                for (MWWorld::CellStore* cell : player.mTouchedCells)
                    saveCell(cell);
                player.mTouchedCells.clear();
                waiting.push_back(&player);
            }
            player.mSaveBeforeTelling = false;
        }
        // A share of the active cells per tick (a quarter millisecond each to encode)
        if (mCheckpointCells.empty())
            mCheckpointCells.assign(active.begin(), active.end());
        for (std::size_t share = std::max<std::size_t>(1, (active.size() + ticksPerCheckpoint - 1) / ticksPerCheckpoint);
             share > 0 && !mCheckpointCells.empty(); --share)
        {
            MWWorld::CellStore* cell = mCheckpointCells.front();
            mCheckpointCells.pop_front();
            if (active.contains(cell))
                saveCell(cell);
        }
        // Cell checkpoint saves alone wait up to a second, so the disk syncs about once a second
        for (Storage::Write& write : writes)
            mPendingWrites.push_back(std::move(write));
        ++mTicksSinceCommit;
        std::uint64_t commit = 0;
        if (!mPendingWrites.empty()
            && (!waiting.empty() || characterSaved || mTicksSinceCommit >= static_cast<std::uint32_t>(mSettings.mTickRate)))
        {
            commit = commitWithWorld(std::move(mPendingWrites));
            mPendingWrites.clear();
            mTicksSinceCommit = 0;
        }

        for (auto& [connection, player] : mPlayers)
        {
            if (player.mThisTick.empty())
                continue;
            const bool waits = std::find(waiting.begin(), waiting.end(), &player) != waiting.end();
            player.mHeld.push_back(
                HeldMessages{ std::max(waits ? commit : 0, player.mWaitCommit), std::move(player.mThisTick) });
            player.mWaitCommit = 0;
            player.mThisTick.clear();
        }
        flushHeld();
    }

    void NetServer::saveAll()
    {
        std::vector<Storage::Write> writes = std::move(mPendingWrites);
        mPendingWrites.clear();
        const std::size_t pending = writes.size();
        // Reset escorts as when a character leaves; the bodies are gone after this
        for (auto& [connection, player] : mPlayers)
            releaseEscorts(player);
        for (auto& [key, lingering] : mLingering)
            releaseEscorts(lingering.mPlayer);
        for (auto& [connection, player] : mPlayers)
        {
            if (std::optional<Storage::Write> write = saveIfChanged(player))
                writes.push_back(std::move(*write));
        }
        for (auto& [key, lingering] : mLingering)
        {
            if (std::optional<Storage::Write> write = saveIfChanged(lingering.mPlayer))
                writes.push_back(std::move(*write));
        }
        const std::size_t characters = writes.size() - pending;
        std::set<MWWorld::CellStore*> cells(mReleasedCells.begin(), mReleasedCells.end());
        for (MWWorld::CellStore* cell : MWBase::Environment::get().getWorldScene()->getActiveCells())
            cells.insert(cell);
        mReleasedCells.clear();
        for (MWWorld::CellStore* cell : cells)
        {
            if (std::optional<Storage::Write> write = saveCellIfChanged(*cell))
                writes.push_back(std::move(*write));
        }
        const std::size_t cellCount = writes.size() - characters - pending;
        commitWithWorld(std::move(writes));
        mStorage.flush();
        Log(Debug::Info) << "Storage: saved " << characters << " characters and " << cellCount << " cells at shutdown";
    }

    void NetServer::reportStorage()
    {
        const Storage::Statistics now = mStorage.statistics();
        const std::uint64_t commits = now.mCommits - mReportedStorage.mCommits;
        if (commits > 0)
            Log(Debug::Info) << "storage: " << commits << " transactions, "
                             << (now.mBytes - mReportedStorage.mBytes) / 1024.0 << " KiB, mean "
                             << (now.mTotalMs - mReportedStorage.mTotalMs) / commits << " ms, max so far "
                             << now.mMaxMs << " ms";
        mReportedStorage = now;
    }

    void NetServer::receive()
    {
        if (!mEndpoint)
            return;
        flushHeld();
        mEvents.clear();
        mEndpoint->poll(mEvents);
        for (Net::Event& event : mEvents)
        {
            switch (event.mType)
            {
                case Net::Event::Type::Connected:
                    mPlayers[event.mConnection] = Player{};
                    Log(Debug::Info) << "Network: connection " << event.mConnection << " opened";
                    break;
                case Net::Event::Type::Disconnected:
                    disconnect(event.mConnection, event.mReason);
                    break;
                case Net::Event::Type::Message:
                    handleMessage(event.mConnection, event.mData);
                    break;
            }
        }
        completeLoads();
    }

    void NetServer::handleMessage(Net::ConnectionId connection, const std::vector<std::byte>& data)
    {
        const auto found = mPlayers.find(connection);
        if (found == mPlayers.end())
            return;
        Player& player = found->second;

        Protocol::ClientMessage message;
        try
        {
            message = Protocol::decodeClient(data);
        }
        catch (const Protocol::DecodeError& e)
        {
            reject(connection, std::string("malformed message: ") + e.what());
            return;
        }

        if (const auto* hello = std::get_if<Protocol::Hello>(&message))
        {
            if (player.mJoined || player.mLoading || player.mLogin)
                return;
            handleHello(connection, player, *hello);
        }
        else if (const auto* activate = std::get_if<Protocol::Activate>(&message))
        {
            if (player.mWelcomed)
                handleActivate(player, *activate);
        }
        else if (const auto* use = std::get_if<Protocol::UseItem>(&message))
        {
            if (player.mWelcomed)
                handleUse(connection, player, *use);
        }
        else if (const auto* unequip = std::get_if<Protocol::Unequip>(&message))
        {
            if (player.mWelcomed)
                handleUnequip(player, *unequip);
        }
        else if (const auto* move = std::get_if<Protocol::ContainerMove>(&message))
        {
            if (player.mWelcomed)
                handleContainerMove(connection, player, *move);
        }
        else if (const auto* close = std::get_if<Protocol::ContainerClose>(&message))
        {
            const ESM::RefNum closed{ close->mContainer.mIndex, close->mContainer.mContentFile };
            if (player.mPickpocket && player.mPickpocket->mVictim == closed)
                closePickpocket(player);
            else
                player.mOpenContainer.reset();
        }
        else if (const auto* tool = std::get_if<Protocol::UseTool>(&message))
        {
            // Checked in the tool hook when the swing lands: in reach, seen, tool in hand
            player.mToolTarget = ESM::RefNum{ tool->mTarget.mIndex, tool->mTarget.mContentFile };
        }
        else if (const auto* rest = std::get_if<Protocol::Rest>(&message))
            handleRest(connection, player, *rest);
        else if (const auto* trade = std::get_if<Protocol::Trade>(&message))
            handleTrade(connection, player, *trade);
        else if (const auto* use = std::get_if<Protocol::ServiceUse>(&message))
            handleServiceUse(connection, player, *use);
        else if (const auto* choice = std::get_if<Protocol::ChargenChoice>(&message))
        {
            if (player.mWelcomed)
                handleChargenChoice(connection, player, *choice);
        }
        else if (const auto* levelUp = std::get_if<Protocol::LevelUp>(&message))
            handleLevelUp(player, *levelUp);
        else if (const auto* piece = std::get_if<Protocol::MapPiece>(&message))
        {
            if (player.mWelcomed)
                handleMapPiece(player, *piece);
        }
        else if (const auto* answer = std::get_if<Protocol::ChoiceAnswer>(&message))
        {
            // Read by the script's next GetButtonPressed
            if (answer->mButton >= 0 && static_cast<std::size_t>(answer->mButton) < player.mChoices.mButtons)
            {
                player.mChoices.mPressed = answer->mButton;
                Log(Debug::Info) << "Network: " << player.mName << " chooses button " << answer->mButton;
            }
        }
        else if (const auto* line = std::get_if<Protocol::TestConsole>(&message))
        {
            const MWWorld::Ptr body = mBodies.find(player.mBody);
            if (!mSettings.mTestConsole || !player.mWelcomed || !player.mStory || body.isEmpty())
            {
                Log(Debug::Warning) << "Network: " << player.mName << " sent a console line; the server allows none";
                if (player.mWelcomed)
                    player.mNotices.push_back("The server runs no console lines (start it with --test-console).");
            }
            else
            {
                NoticeCapture notices(player.mNotices, player.mChoices);
                StoryScope scope(mStories.mEnvironment, *player.mStory, body);
                player.mQuietSkills = true; // setting a skill isn't a skill rising
                // ";;" separates statements, run as one step like a dialogue result
                ConversationStep before = beforeStep(player, MWWorld::Ptr(), body);
                bool ran = true;
                std::string_view rest = line->mLine;
                while (!rest.empty())
                {
                    const std::size_t split = rest.find(";;");
                    ran = runConsoleLine(mStories.mExtensions, std::string(rest.substr(0, split))) && ran;
                    rest = split == std::string_view::npos ? std::string_view() : rest.substr(split + 2);
                }
                afterStep(player, body, before);
                Log(Debug::Info) << "Console: " << player.mName << " runs \"" << line->mLine << "\""
                                 << (ran ? "" : " (failed)");
                player.mNotices.push_back("Server " + std::string(ran ? "ran: " : "could not run: ") + line->mLine);
            }
        }
        else if (const auto* talk = std::get_if<Protocol::Talk>(&message))
        {
            if (player.mWelcomed)
                handleTalk(connection, player, *talk);
        }
        else if (const auto* action = std::get_if<Protocol::DialogueAction>(&message))
        {
            if (player.mWelcomed)
                handleDialogue(connection, player, *action);
        }
        else if (const auto* select = std::get_if<Protocol::SelectMagic>(&message))
        {
            if (player.mWelcomed)
                handleSelectMagic(player, *select);
        }
        else if (const auto* drop = std::get_if<Protocol::Drop>(&message))
        {
            if (player.mWelcomed)
                handleDrop(connection, player, *drop);
        }
        else if (const auto* input = std::get_if<Protocol::Input>(&message))
        {
            // Unreliable and unordered: only a newer input replaces the current one
            if (player.mWelcomed && input->mSequence > player.mInput.mSequence)
            {
                player.mInput = *input;
            }
        }
    }

    void NetServer::handleHello(Net::ConnectionId connection, Player& player, const Protocol::Hello& hello)
    {
        if (hello.mVersion != Protocol::protocolVersion)
        {
            reject(connection,
                "protocol version " + std::to_string(hello.mVersion) + ", server needs "
                    + std::to_string(Protocol::protocolVersion));
            return;
        }
        std::vector<std::string> content;
        for (const std::string& file : hello.mContentFiles)
            if (!isScriptsFile(Misc::StringUtils::lowerCase(file)))
                content.push_back(Misc::StringUtils::lowerCase(file));
        if (content != mSettings.mContentFiles)
        {
            std::string expected;
            for (const std::string& file : mSettings.mContentFiles)
                expected += (expected.empty() ? "" : ", ") + file;
            reject(connection, "content files differ; the server runs " + expected);
            return;
        }
        if (!isValidName(hello.mAccount))
        {
            reject(connection, "an account name is 1 to 24 letters, digits, spaces, apostrophes, hyphens or underscores");
            return;
        }
        if (hello.mPassword.empty())
        {
            reject(connection, "a password is needed");
            return;
        }
        if (!hello.mName.empty() && !isValidName(hello.mName))
        {
            reject(connection, "a character name is 1 to 24 letters, digits, spaces, apostrophes, hyphens or underscores");
            return;
        }
        const std::string accountKey = Misc::StringUtils::lowerCase(hello.mAccount);
        const std::string key = Misc::StringUtils::lowerCase(hello.mName);
        for (const auto& [otherConnection, other] : mPlayers)
        {
            if (otherConnection == connection || !(other.mJoined || other.mLoading || other.mLogin))
                continue;
            if (!key.empty() && Misc::StringUtils::lowerCase(other.mName) == key)
            {
                reject(connection, "a player named " + hello.mName + " is already playing");
                return;
            }
            if (other.mAccountKey == accountKey)
            {
                reject(connection, "account " + hello.mAccount + " is already playing");
                return;
            }
        }

        // Read on the storage thread
        Login login;
        login.mAccountName = hello.mAccount;
        login.mPassword = hello.mPassword;
        login.mDelete = hello.mDeleteCharacter;
        login.mWantsOwner = !key.empty();
        player.mLogin = std::move(login);
        player.mAccountKey = accountKey;
        player.mName = hello.mName;
        mStorage.requestLoad(connection, "account", accountKey);
        if (!key.empty())
            mStorage.requestLoad(connection, "owner", key);
    }

    void NetServer::completeLoads()
    {
        std::vector<Storage::Loaded> loaded;
        mStorage.takeLoaded(loaded);
        for (Storage::Loaded& answer : loaded)
        {
            const auto found = mPlayers.find(static_cast<Net::ConnectionId>(answer.mTicket));
            if (found == mPlayers.end())
                continue; // gone meanwhile
            Player& player = found->second;
            if (answer.mKind == "map")
            {
                if (!player.mMapLoading || Misc::StringUtils::lowerCase(player.mName) != answer.mKey)
                    continue;
                player.mMapLoading = false;
                if (answer.mFailed)
                    Log(Debug::Warning) << "Storage: cannot read " << player.mName << "'s map";
                else
                {
                    if (answer.mData)
                        noteMapMarkers(player, *answer.mData);
                    player.mStoredMap = std::move(answer.mData);
                }
                continue;
            }
            if (answer.mKind == "character")
            {
                if (!player.mLoading || Misc::StringUtils::lowerCase(player.mName) != answer.mKey)
                    continue;
                player.mLoading = false;
                if (answer.mFailed)
                {
                    reject(found->first, "the server could not read your character");
                    continue;
                }
                std::optional<StoredCharacter> stored;
                auto story = std::make_shared<Story>(mStories.mExtensions, mStories.mTranslations);
                if (answer.mData)
                {
                    try
                    {
                        stored = decodeCharacter(
                            *answer.mData, MWBase::Environment::get().getWorld()->getContentFiles(), story.get());
                    }
                    catch (const std::exception& e)
                    {
                        Log(Debug::Error) << "Storage: cannot read " << player.mName << "'s character: " << e.what();
                        reject(found->first, "the server could not read your character");
                        continue;
                    }
                    player.mSavedCharacter = std::move(*answer.mData);
                }
                // Left in character creation: it starts over on the boat, as nothing half done is resumed
                if (stored && story->wasRead() && story->inChargen())
                {
                    Log(Debug::Info) << "Chargen: " << player.mName << " left before finishing; starts over";
                    stored.reset();
                    story = std::make_shared<Story>(mStories.mExtensions, mStories.mTranslations);
                }
                // New, or stored before stories existed: the story starts now
                if (!story->wasRead())
                    story->begin(!stored && mSettings.mCharacterCreation);
                admit(found->first, player, std::move(stored), std::move(story));
                continue;
            }
            if (player.mRename && !player.mLogin && (answer.mKind == "account" || answer.mKind == "owner"))
            {
                Rename& rename = *player.mRename;
                if (answer.mKind == "account" && answer.mKey == player.mAccountKey)
                {
                    rename.mAccountLoaded = true;
                    if (answer.mData && !answer.mFailed)
                    {
                        try
                        {
                            rename.mAccount = decodeAccount(*answer.mData);
                        }
                        catch (const std::exception& e)
                        {
                            Log(Debug::Error) << "Storage: cannot read account " << player.mAccountKey << ": "
                                              << e.what();
                        }
                    }
                }
                else if (answer.mKind == "owner" && answer.mKey == Misc::StringUtils::lowerCase(rename.mName))
                {
                    rename.mOwnerLoaded = true;
                    rename.mOwned = answer.mFailed || answer.mData.has_value();
                }
                if (rename.mAccountLoaded && rename.mOwnerLoaded)
                    finishRename(found->first, player);
                continue;
            }
            if (!player.mLogin)
                continue;
            Login& login = *player.mLogin;
            if (answer.mFailed)
            {
                reject(found->first, "the server could not read your account");
                continue;
            }
            if (answer.mKind == "account" && answer.mKey == player.mAccountKey)
            {
                login.mAccountLoaded = true;
                if (answer.mData)
                {
                    try
                    {
                        login.mAccount = decodeAccount(*answer.mData);
                    }
                    catch (const std::exception& e)
                    {
                        Log(Debug::Error) << "Storage: cannot read account " << player.mAccountKey << ": " << e.what();
                        reject(found->first, "the server could not read your account");
                        continue;
                    }
                }
            }
            else if (answer.mKind == "owner")
            {
                login.mOwnerLoaded = true;
                if (answer.mData)
                    login.mOwner = toText(*answer.mData);
            }
        }

        // Records loaded: check or hash the password on its own thread
        std::vector<Net::ConnectionId> ready;
        for (auto& [connection, player] : mPlayers)
        {
            if (!player.mLogin)
                continue;
            Login& login = *player.mLogin;
            if (!login.mAccountLoaded || (login.mWantsOwner && !login.mOwnerLoaded))
                continue;
            if (!login.mCheck)
            {
                auto check = std::make_shared<PasswordCheck>();
                std::optional<std::string> hash;
                if (login.mAccount)
                    hash = login.mAccount->mPasswordHash;
                std::thread([check, password = login.mPassword, hash] {
                    try
                    {
                        if (hash)
                            check->mOk = Multiplayer::Auth::verifyPassword(password, *hash);
                        else
                        {
                            check->mNewHash = Multiplayer::Auth::hashPassword(password);
                            check->mOk = true;
                        }
                    }
                    catch (const std::exception&)
                    {
                        check->mOk = false;
                    }
                    check->mDone.store(true, std::memory_order_release);
                }).detach();
                login.mCheck = std::move(check);
                continue;
            }
            if (login.mCheck->mDone.load(std::memory_order_acquire))
                ready.push_back(connection);
        }
        for (const Net::ConnectionId connection : ready)
        {
            if (const auto found = mPlayers.find(connection); found != mPlayers.end() && found->second.mLogin)
                finishLogin(connection, found->second);
        }
    }

    void NetServer::requestRename(Net::ConnectionId connection, Player& player, const std::string& name)
    {
        // The account's records move to the new name once the storage says nobody else has it
        if (name == player.mName || player.mRename || player.mLogin)
            return;
        const std::string key = Misc::StringUtils::lowerCase(name);
        if (!isValidName(name))
        {
            refuseRename(connection, player, name, "a name is 1 to 24 letters, digits, spaces, apostrophes, hyphens "
                                                   "or underscores");
            return;
        }
        if (key != Misc::StringUtils::lowerCase(player.mName))
        {
            for (const auto& [otherConnection, other] : mPlayers)
            {
                if (otherConnection != connection && Misc::StringUtils::lowerCase(other.mName) == key)
                {
                    refuseRename(connection, player, name, "someone of that name is playing");
                    return;
                }
            }
            if (mLingering.contains(key))
            {
                refuseRename(connection, player, name, "someone of that name is playing");
                return;
            }
        }
        player.mRename = Rename{ name };
        mStorage.requestLoad(connection, "account", player.mAccountKey);
        mStorage.requestLoad(connection, "owner", key);
    }

    void NetServer::finishRename(Net::ConnectionId connection, Player& player)
    {
        const Rename rename = std::move(*player.mRename);
        player.mRename.reset();
        const std::string oldKey = Misc::StringUtils::lowerCase(player.mName);
        const std::string newKey = Misc::StringUtils::lowerCase(rename.mName);
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        if (body.isEmpty())
            return;
        if (!rename.mAccount)
        {
            refuseRename(connection, player, rename.mName, "the server could not read your account");
            return;
        }
        if (newKey != oldKey && rename.mOwned)
        {
            refuseRename(connection, player, rename.mName, "a character has that name");
            return;
        }
        for (const auto& [otherConnection, other] : mPlayers)
        {
            if (otherConnection != connection && Misc::StringUtils::lowerCase(other.mName) == newKey)
            {
                refuseRename(connection, player, rename.mName, "someone of that name is playing");
                return;
            }
        }
        Account account = *rename.mAccount;
        const auto owned = std::find_if(account.mCharacters.begin(), account.mCharacters.end(),
            [&](const std::string& name) { return Misc::StringUtils::lowerCase(name) == oldKey; });
        if (owned != account.mCharacters.end())
            *owned = rename.mName;
        else
            account.mCharacters.push_back(rename.mName);
        Log(Debug::Info) << "Chargen: " << player.mName << " is now " << rename.mName;
        player.mName = rename.mName;
        MWWorld::ESMStore& store = MWBase::Environment::get().getWorld()->getStore();
        ESM::NPC record = *body.get<ESM::NPC>()->mBase;
        record.mName = rename.mName;
        store.overrideRecord(record);

        std::vector<Storage::Write> writes;
        writes.push_back(Storage::Write{ "account", player.mAccountKey, encodeAccount(account) });
        if (newKey != oldKey)
        {
            writes.push_back(Storage::Write{ "owner", newKey, toBytes(player.mAccountKey) });
            writes.push_back(Storage::Write{ "owner", oldKey, std::nullopt });
            writes.push_back(Storage::Write{ "character", oldKey, std::nullopt });
            writes.push_back(Storage::Write{ "map", oldKey, std::nullopt });
        }
        player.mSavedCharacter.clear();
        if (std::optional<Storage::Write> saved = saveIfChanged(player))
            writes.push_back(std::move(*saved));
        mStorage.commit(std::move(writes));

        const Protocol::PlayerAppearance looks = appearanceOf(player, body);
        for (const auto& [otherConnection, other] : mPlayers)
            if (other.mWelcomed)
                send(otherConnection, looks, Net::Delivery::Reliable);
    }

    void NetServer::refuseRename(
        Net::ConnectionId connection, Player& player, const std::string& name, const std::string& reason)
    {
        Log(Debug::Info) << "Chargen: " << player.mName << " cannot be named " << name << ": " << reason;
        send(connection, Protocol::Notice{ "You stay " + player.mName + ": " + reason + "." }, Net::Delivery::Reliable);
        // Its client named it already
        send(connection, appearanceOf(player, mBodies.find(player.mBody)), Net::Delivery::Reliable);
    }

    void NetServer::finishLogin(Net::ConnectionId connection, Player& player)
    {
        const Login login = std::move(*player.mLogin);
        player.mLogin.reset();
        if (!login.mCheck->mOk)
        {
            Log(Debug::Warning) << "Network: wrong password for account " << login.mAccountName << " (connection "
                                << connection << ")";
            reject(connection, "wrong password for account " + login.mAccountName);
            return;
        }
        const bool registered = !login.mAccount;
        Account account = registered ? Account{ login.mAccountName, login.mCheck->mNewHash, {} } : *login.mAccount;
        std::vector<Storage::Write> writes;
        const auto writeAccount = [&] {
            writes.push_back(Storage::Write{ "account", player.mAccountKey, encodeAccount(account) });
        };
        if (registered)
            writeAccount();
        const auto commitLogin = [&]() -> std::uint64_t {
            if (writes.empty())
                return 0;
            if (registered)
                Log(Debug::Info) << "Network: account " << account.mName << " registered";
            return mStorage.commit(std::move(writes));
        };
        const std::string key = Misc::StringUtils::lowerCase(player.mName);
        const auto owned = std::find_if(account.mCharacters.begin(), account.mCharacters.end(),
            [&](const std::string& name) { return Misc::StringUtils::lowerCase(name) == key; });

        Protocol::AccountInfo info;
        if (key.empty() || !login.mDelete.empty())
        {
            // Not joining: list characters or delete one, then close
            if (!login.mDelete.empty())
            {
                if (key.empty() || !Misc::StringUtils::ciEqual(login.mDelete, player.mName))
                {
                    reject(connection, "to delete a character, give its name and type it again");
                    return;
                }
                if (owned == account.mCharacters.end())
                {
                    reject(connection, "account " + account.mName + " has no character named " + player.mName);
                    return;
                }
                if (mLingering.contains(key))
                {
                    reject(connection, player.mName + " is still in the world; try again in a few seconds");
                    return;
                }
                info.mNotice = *owned + " is deleted";
                account.mCharacters.erase(owned);
                writeAccount();
                writes.push_back(Storage::Write{ "character", key, std::nullopt });
                writes.push_back(Storage::Write{ "map", key, std::nullopt });
                writes.push_back(Storage::Write{ "owner", key, std::nullopt });
                Log(Debug::Info) << "Network: account " << account.mName << " deleted " << player.mName;
            }
            else if (registered)
                info.mNotice = "account " + account.mName + " registered";
            info.mCharacters = account.mCharacters;
            const std::uint64_t commit = commitLogin();
            player.mName.clear();
            mClosing.push_back(Closing{ connection, commit, std::move(info) });
            return;
        }

        // This account's character, a new one, or an unowned one from before accounts to claim
        if (login.mOwner && *login.mOwner != player.mAccountKey)
        {
            reject(connection, "the name " + player.mName + " belongs to another account");
            return;
        }
        if (owned == account.mCharacters.end())
        {
            if (account.mCharacters.size() >= maxCharacters)
            {
                reject(connection,
                    "account " + account.mName + " already has " + std::to_string(maxCharacters) + " characters");
                return;
            }
            account.mCharacters.push_back(player.mName);
            writeAccount();
            writes.push_back(Storage::Write{ "owner", key, toBytes(player.mAccountKey) });
            info.mNotice = player.mName + " is a character of " + account.mName;
        }
        else
            player.mName = *owned; // as first typed
        info.mCharacters = account.mCharacters;
        const std::uint64_t commit = commitLogin();
        Log(Debug::Info) << "Network: account " << account.mName << " logs in as " << player.mName << " (connection "
                         << connection << ")";

        // Back before the body left: take it over.
        if (const auto lingering = mLingering.find(key); lingering != mLingering.end())
        {
            const std::string accountKey = player.mAccountKey;
            player = lingering->second.mPlayer;
            mLingering.erase(lingering);
            // This connection knows nothing yet.
            player.mAccountKey = accountKey;
            player.mInput = Protocol::Input();
            player.mJumpsDone = 0;
            player.mAttacksDone = 0;
            player.mWelcomed = false;
            player.mInventorySent = false;
            player.mSentInventory.clear();
            player.mSentCharacter.reset();
            player.mSentActiveSpells.reset();
            player.mSentEquipment.reset();
            player.mSentJournal.reset();
            player.mSentPhase.reset();
            player.mRecordsSent = false;
            player.mLoops.clear();
            player.mKnownCells.clear();
            player.mKnownSpawns.clear();
            player.mSentLocks.clear();
            player.mOpenContainer.reset();
            player.mBarterWith.reset();
            player.mServiceWith.reset();
            player.mToolTarget.reset();
            player.mRestBed.reset();
            player.mPickpocket.reset();
            player.mSentWeather.clear();
            player.mClockSentAt = {};
            player.mThisTick.clear();
            player.mHeld.clear();
            player.mReturning = true;
            player.mIncomingMap.clear();
            player.mWaitCommit = commit;
            requestMap(connection, player);
            send(connection, info, Net::Delivery::Reliable);
            Log(Debug::Info) << "Network: " << player.mName << " is back in time to take over the body (connection "
                             << connection << ")";
            return;
        }

        // Read on the storage thread
        player.mLoading = true;
        player.mWaitCommit = commit;
        send(connection, info, Net::Delivery::Reliable);
        mStorage.requestLoad(connection, "character", key);
        requestMap(connection, player);
    }

    void NetServer::requestMap(Net::ConnectionId connection, Player& player)
    {
        player.mMapLoading = true;
        player.mStoredMap.reset();
        player.mStoredMapSent = 0;
        mStorage.requestLoad(connection, "map", Misc::StringUtils::lowerCase(player.mName));
    }

    bool NetServer::sendMap(Net::ConnectionId connection, Player& player)
    {
        if (!player.mStoredMap)
            return true;
        const std::vector<std::byte>& map = *player.mStoredMap;
        if (map.size() > Protocol::maxMapBytes)
            Log(Debug::Warning) << "Network: " << player.mName << "'s map is too large to send";
        else if (player.mStoredMapSent < map.size())
        {
            // A piece a tick, as the link drains, so other messages pass between
            if (mEndpoint->unacknowledged(connection) >= Protocol::mapBacklog)
                return false;
            const std::size_t offset = player.mStoredMapSent;
            const std::size_t end = std::min(map.size(), offset + Protocol::maxMapPiece);
            send(connection,
                Protocol::MapPiece{ static_cast<std::uint32_t>(map.size()), static_cast<std::uint32_t>(offset),
                    std::vector<std::byte>(map.begin() + offset, map.begin() + end) },
                Net::Delivery::Reliable);
            player.mStoredMapSent = end;
            if (end < map.size())
                return false;
        }
        player.mStoredMap.reset();
        player.mStoredMapSent = 0;
        return true;
    }

    void NetServer::noteMapMarkers(Player& player, const std::vector<std::byte>& map)
    {
        if (map.empty())
            return;
        const std::size_t before = player.mFound.size();
        try
        {
            readMapMarkers(map, player.mFound);
        }
        catch (const std::exception& e)
        {
            Log(Debug::Warning) << "Network: cannot read the places " << player.mName << "'s map marks: " << e.what();
            return;
        }
        if (player.mFound.size() != before)
            Log(Debug::Info) << "Network: " << player.mName << "'s map marks " << player.mFound.size() << " places";
    }

    void NetServer::handleMapPiece(Player& player, const Protocol::MapPiece& piece)
    {
        if (piece.mOffset == 0)
            player.mIncomingMap.clear();
        if (piece.mOffset != player.mIncomingMap.size())
            return; // a piece of a map whose start we missed
        player.mIncomingMap.insert(player.mIncomingMap.end(), piece.mData.begin(), piece.mData.end());
        if (player.mIncomingMap.size() < piece.mTotal)
            return;
        Log(Debug::Info) << "Network: " << player.mName << "'s map is saved (" << player.mIncomingMap.size() / 1024
                         << " KiB)";
        noteMapMarkers(player, player.mIncomingMap);
        mStorage.commit(
            { Storage::Write{ "map", Misc::StringUtils::lowerCase(player.mName), std::move(player.mIncomingMap) } });
        player.mIncomingMap.clear();
    }

    void NetServer::admit(Net::ConnectionId connection, Player& player, std::optional<StoredCharacter> stored,
        std::shared_ptr<Story> story)
    {
        player.mStory = std::move(story);
        try
        {
            if (stored)
            {
                // Returning: where and as it left
                player.mBody
                    = mBodies.requestReturn(player.mName, stored->mRecord, stored->position(), stored->mInterior);
                player.mRestoreState = stored->mState;
                player.mReturning = true;
                Log(Debug::Info) << "Network: " << player.mName << " has a stored character";
            }
            else
            {
                const std::string& location = mSettings.mSpawnTowns.empty()
                    ? mSettings.mSpawnLocation
                    : mSettings.mSpawnTowns[mNewCharacters++ % mSettings.mSpawnTowns.size()];
                player.mBody = mBodies.requestSpawn(player.mName, location);
            }
        }
        catch (const std::exception& e)
        {
            Log(Debug::Error) << "Network: could not place " << player.mName << ": " << e.what();
            reject(connection, "the server could not place your character");
            return;
        }
        player.mId = mNextPlayerId++;
        player.mJoined = true;
        Log(Debug::Info) << "Network: " << player.mName << " accepted as player " << player.mId << " (connection "
                         << connection << "), placing the body";
    }

    void NetServer::welcomeArrivals()
    {
        for (auto& [connection, player] : mPlayers)
        {
            if (!player.mJoined || player.mWelcomed || player.mMapLoading || !mBodies.isPlaced(player.mBody))
                continue;
            const MWWorld::Ptr body = mBodies.find(player.mBody);
            if (body.isEmpty())
                continue;
            // The made records, then its explored map, so the client has them as the game starts
            if (!player.mRecordsSent)
            {
                sendRecords(connection);
                // The sky the client starts under
                send(connection, worldClock(), Net::Delivery::Reliable);
                player.mSentWeather = mWeather;
                player.mClockSentAt = std::chrono::steady_clock::now();
                player.mRecordsSent = true;
            }
            if (!sendMap(connection, player))
                continue;
            if (player.mRestoreState)
            {
                // Restore the savegame state
                body.getClass().readAdditionalState(body, *player.mRestoreState);
                player.mRestoreState.reset();
                // Older saves carry an NPC's magicka
                body.getClass().getCreatureStats(body).recalculateMagicka();
                MWWorld::InventoryStore& inventory = body.getClass().getInventoryStore(body);
                for (int slot = 0; slot < MWWorld::InventoryStore::Slots; ++slot)
                {
                    // Re-equip so the animation shows what it wears
                    if (inventory.getSlot(slot) != inventory.end())
                    {
                        inventory.equip(slot, inventory.getSlot(slot));
                        break;
                    }
                }
                Log(Debug::Info) << "Network: " << player.mName << "'s character is restored";
            }
            const osg::Vec3f position = body.getRefData().getPosition().asVec3();
            const float yaw = body.getRefData().getPosition().rot[2];
            Protocol::Welcome welcome{ player.mId, mSettings.mTickRate, toWire(position), yaw };
            if (!body.getCell()->isExterior())
                welcome.mCell = body.getCell()->getCell()->getId().serializeText();
            send(connection, welcome, Net::Delivery::Reliable);
            player.mWelcomed = true;
            restoreCrimes(player, body);
            MWWorld::ContainerStore& store = body.getClass().getContainerStore(body);
            for (const std::string& item : mSettings.mStartItems)
            {
                if (player.mReturning)
                    break;
                // RECORD, RECORD:COUNT, either with %PERCENT of its condition and enchantment charge
                std::string record = item;
                int count = 1;
                std::optional<int> percent;
                if (const std::size_t sign = record.rfind('%'); sign != std::string::npos && sign + 1 < record.size()
                    && record.find_first_not_of("0123456789", sign + 1) == std::string::npos)
                {
                    percent = std::atoi(record.c_str() + sign + 1);
                    record.resize(sign);
                }
                if (const std::size_t colon = record.rfind(':'); colon != std::string::npos
                    && colon + 1 < record.size()
                    && record.find_first_not_of("0123456789", colon + 1) == std::string::npos)
                {
                    count = std::max(1, std::atoi(record.c_str() + colon + 1));
                    record.resize(colon);
                }
                const ESM::RefId id = ESM::RefId::stringRefId(record);
                if (MWBase::Environment::get().getESMStore()->find(id) == 0)
                    Log(Debug::Warning) << "Network: no item " << record << " to start with";
                else
                {
                    const MWWorld::Ptr added = *store.add(id, count, false);
                    if (percent)
                    {
                        if (added.getClass().hasItemHealth(added))
                            added.getCellRef().setCharge(added.getClass().getItemMaxHealth(added) * *percent / 100);
                        if (const ESM::Enchantment* enchantment
                            = MWBase::Environment::get().getESMStore()->get<ESM::Enchantment>().search(
                                added.getClass().getEnchantment(added)))
                            added.getCellRef().setEnchantmentCharge(
                                MWMechanics::getEnchantmentCharge(*enchantment) * *percent / 100.f);
                    }
                    Log(Debug::Info) << "Network: " << player.mName << " starts with " << id
                                     << (count > 1 ? " x" + std::to_string(count) : std::string());
                }
            }

            // Introduce the newcomer and the players already here to each other.
            for (const auto& [otherConnection, other] : mPlayers)
            {
                if (!other.mWelcomed || otherConnection == connection)
                    continue;
                const Protocol::PlayerAppearance looks = appearanceOf(player, body);
                send(otherConnection,
                    Protocol::PlayerJoined{ player.mId, player.mName, toWire(position), yaw, looks.mRace, looks.mHead,
                        looks.mHair, looks.mFemale },
                    Net::Delivery::Reliable);
                if (other.mSentEquipment)
                    send(connection, Protocol::PlayerEquipment{ other.mId, *other.mSentEquipment },
                        Net::Delivery::Reliable);
                const MWWorld::Ptr otherBody = mBodies.find(other.mBody);
                if (!otherBody.isEmpty())
                {
                    const Protocol::PlayerAppearance looks = appearanceOf(other, otherBody);
                    send(connection,
                        Protocol::PlayerJoined{ other.mId, other.mName,
                            toWire(otherBody.getRefData().getPosition().asVec3()),
                            otherBody.getRefData().getPosition().rot[2], looks.mRace, looks.mHead, looks.mHair,
                            looks.mFemale },
                        Net::Delivery::Reliable);
                }
            }
            // Its own looks and birthsign; in character creation, the menus and controls its scripts allow so far
            send(connection, appearanceOf(player, body), Net::Delivery::Reliable);
            if (player.mStory && player.mStory->inChargen())
            {
                player.mChoices.mAllowedWindows = MWGui::GW_None;
                send(connection, controlState(player), Net::Delivery::Reliable);
                Log(Debug::Info) << "Chargen: " << player.mName << " starts character creation";
            }
            Log(Debug::Info) << "Network: " << player.mName << " joined as player " << player.mId;
            // Quest actors it killed that came back while it was away stay dead for it.
            for (const auto& [actor, record] : mRespawns.takeKeptDead(player.mName))
                keepDead(player, actor, record);
            // Reset times for tooltips
            if (!mSentResetTimes.empty() || !mSentObjectTimes.empty())
                send(connection, resetTimes(), Net::Delivery::Reliable);
            if (player.mStory)
            {
                for (const auto& [name, line] : mSettings.mStoryTest)
                {
                    if (!player.mReturning && !player.mStoryTested && Misc::StringUtils::ciEqual(name, player.mName))
                    {
                        NoticeCapture notices(player.mNotices, player.mChoices);
                        StoryScope scope(mStories.mEnvironment, *player.mStory, body);
                        const bool ran = runConsoleLine(mStories.mExtensions, line);
                        Log(Debug::Info) << "Story: " << player.mName << " runs \"" << line << "\""
                                         << (ran ? "" : " (failed)");
                    }
                }
                player.mStoryTested = true;
                logStory(player);
            }
        }
    }

    void NetServer::handleActivate(Player& player, const Protocol::Activate& activate)
    {
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        const MWWorld::Ptr target = MWBase::Environment::get().getWorldModel()->getPtr(
            ESM::RefNum{ activate.mTarget.mIndex, activate.mTarget.mContentFile });
        if (body.isEmpty() || target.isEmpty() || !target.isInCell() || !target.getRefData().isEnabled()
            || !visibleFor(player, target))
            return;

        // Same worldspace and in reach
        if (target.getCell()->getCell()->getWorldSpace() != body.getCell()->getCell()->getWorldSpace())
            return;
        const float reach = MWBase::Environment::get().getWorld()->getMaxActivationDistance() + activationSlack;
        const float distance
            = (target.getRefData().getPosition().asVec3() - body.getRefData().getPosition().asVec3()).length();
        if (distance > reach)
        {
            Log(Debug::Verbose) << "Network: " << player.mName << " out of reach of " << target.getCellRef().getRefId();
            return;
        }

        // Doors, activators, items, containers and bodies; NPCs talk through their own message
        const bool door = target.getType() == ESM::Door::sRecordId;
        const bool activator = target.getType() == ESM::Activator::sRecordId;
        const bool container = Containers::isContainer(target);
        if (!door && !activator && !container && !isTakeable(target))
            return;
        // The story's lock, applied now and while the engine runs the activation next tick
        std::optional<Story::Lock> ownLock;
        if (player.mStory)
        {
            const ESM::RefNum refNum = target.getCellRef().getRefNum();
            const auto own = player.mStory->locks().find(refNum);
            if (own != player.mStory->locks().end())
                ownLock = own->second;
            if (std::none_of(mNextActivationLocks.begin(), mNextActivationLocks.end(),
                    [&](const ActivationLock& queued) { return queued.mObject == refNum; }))
                mNextActivationLocks.push_back(ActivationLock{ refNum, player.mStory, {}, false });
        }
        if (container)
        {
            Log(Debug::Info) << "Network: " << player.mName << " opens " << target.getCellRef().getRefId();
            mActivations[refKey(target.getCellRef().getRefNum())] = { player.mId, 60 };
            // The engine runs scripts and traps; we open the container window
            MWBase::Environment::get().getLuaManager()->objectActivated(target, body);
            const auto found = std::find_if(mPlayers.begin(), mPlayers.end(),
                [&](const auto& entry) { return &entry.second == &player; });
            if (found != mPlayers.end())
            {
                MWWorld::CellRef& ref = target.getCellRef();
                const Story::Lock world{ ref.getLockLevel(), ref.isLocked() };
                if (ownLock)
                {
                    ref.setLockLevel(ownLock->mLevel);
                    ref.setLocked(ownLock->mLocked);
                }
                openContainer(found->first, player, target);
                if (ownLock)
                {
                    ref.setLockLevel(world.mLevel);
                    ref.setLocked(world.mLocked);
                }
            }
            return;
        }
        const bool book = target.getType() == ESM::Book::sRecordId;
        Log(Debug::Info) << "Network: " << player.mName << (book ? (activate.mTake ? " takes " : " reads ") : " activates ")
                         << target.getCellRef().getRefId();
        player.mTouchedCells.insert(target.getCell());
        if (door && target.getCellRef().getTeleport())
            player.mDoorTeleport = Player::DoorTeleport{ target.getCellRef().getDestCell(),
                target.getCellRef().getDoorDest().asVec3(), 30 };
        mActivations[refKey(target.getCellRef().getRefNum())] = { player.mId, 60 };
        if (book && activate.mTake)
        {
            // The Take button in the book or scroll window
            MWWorld::ActionTake(target).execute(body);
        }
        else // read: skill books raise skills, the book's script runs
            MWBase::Environment::get().getLuaManager()->objectActivated(target, body);
        if (!door && !activator)
            mPendingRemovals.push_back(PendingRemoval{ target.getCellRef().getRefNum(), 30, target.getCell(), player.mId });
    }

    void NetServer::beginActivationLocks()
    {
        // Activations received last tick run now, in the engine's queued actions.
        mActivationLocks = std::move(mNextActivationLocks);
        mNextActivationLocks.clear();
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        for (ActivationLock& swap : mActivationLocks)
        {
            const MWWorld::Ptr object = worldModel.getPtr(swap.mObject);
            if (object.isEmpty())
                continue;
            const auto own = swap.mStory->locks().find(swap.mObject);
            if (own == swap.mStory->locks().end())
                continue;
            MWWorld::CellRef& ref = object.getCellRef();
            swap.mWorld = Story::Lock{ ref.getLockLevel(), ref.isLocked() };
            ref.setLockLevel(own->second.mLevel);
            ref.setLocked(own->second.mLocked);
            swap.mApplied = true;
        }
    }

    void NetServer::beginActivationStates()
    {
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        for (ActivationLock& swap : mNextActivationLocks)
        {
            const MWWorld::Ptr object = worldModel.getPtr(swap.mObject);
            if (object.isEmpty())
                continue;
            // Hold-back as this player's run of the script decided
            MWWorld::RefData& data = object.getRefData();
            swap.mWorldActivation = data.getActivationState();
            const auto own = swap.mStory->activationStates().find(swap.mObject);
            data.setActivationState(own != swap.mStory->activationStates().end()
                    ? own->second
                    : MWWorld::RefData::withoutPendingActivation(swap.mWorldActivation));
            swap.mActivationApplied = true;
        }
    }

    void NetServer::endActivationStates()
    {
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        for (ActivationLock& swap : mNextActivationLocks)
        {
            if (!swap.mActivationApplied)
                continue;
            swap.mActivationApplied = false;
            const MWWorld::Ptr object = worldModel.getPtr(swap.mObject);
            if (object.isEmpty())
                continue;
            // A held-back activation waits in the player's state for its own script run
            MWWorld::RefData& data = object.getRefData();
            swap.mStory->activationStates()[swap.mObject] = data.getActivationState();
            data.setActivationState(swap.mWorldActivation);
        }
    }

    void NetServer::endActivationLocks()
    {
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        for (const ActivationLock& swap : mActivationLocks)
        {
            const MWWorld::Ptr object = swap.mApplied ? worldModel.getPtr(swap.mObject) : MWWorld::Ptr();
            if (object.isEmpty())
                continue;
            // Unlocked by key for this character only; the world keeps its lock
            MWWorld::CellRef& ref = object.getCellRef();
            swap.mStory->locks()[swap.mObject] = Story::Lock{ ref.getLockLevel(), ref.isLocked() };
            ref.setLockLevel(swap.mWorld.mLevel);
            ref.setLocked(swap.mWorld.mLocked);
        }
        mActivationLocks.clear();
    }

    void NetServer::openContainer(Net::ConnectionId connection, Player& player, const MWWorld::Ptr& container)
    {
        Protocol::ContainerContents contents;
        contents.mContainer = toWireRefNum(container.getCellRef().getRefNum());

        // The queued activation used a key or set off the trap
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        switch (Containers::access(container, body))
        {
            case Containers::Access::Locked:
                contents.mLocked = 1;
                send(connection, contents, Net::Delivery::Reliable);
                return;
            case Containers::Access::Trapped:
                contents.mLocked = 2;
                send(connection, contents, Net::Delivery::Reliable);
                return;
            case Containers::Access::Open:
                break;
        }
        // As vanilla's ActionOpen: looting a diseased body may pass its disease on
        if (!body.isEmpty())
            MWMechanics::diseaseContact(body, container);
        contents.mItems = contentsFor(player, container);
        if (contents.mItems.size() > Protocol::maxInventoryItems)
            contents.mItems.resize(Protocol::maxInventoryItems);
        player.mOpenContainer = container.getCellRef().getRefNum();
        send(connection, contents, Net::Delivery::Reliable);
    }

    void NetServer::sendContainerToViewers(const MWWorld::Ptr& container)
    {
        Protocol::ContainerContents contents;
        contents.mContainer = toWireRefNum(container.getCellRef().getRefNum());
        for (const auto& [connection, player] : mPlayers)
        {
            if (player.mOpenContainer != container.getCellRef().getRefNum())
                continue;
            contents.mItems = contentsFor(player, container);
            if (contents.mItems.size() > Protocol::maxInventoryItems)
                contents.mItems.resize(Protocol::maxInventoryItems);
            send(connection, contents, Net::Delivery::Reliable);
        }
    }

    void NetServer::handleContainerMove(
        Net::ConnectionId connection, Player& player, const Protocol::ContainerMove& move)
    {
        const ESM::RefNum refNum{ move.mContainer.mIndex, move.mContainer.mContentFile };
        if (player.mPickpocket && player.mPickpocket->mVictim == refNum)
        {
            pickpocketTake(connection, player, move);
            return;
        }
        if (player.mOpenContainer != refNum)
            return; // only the container the player opened
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        const MWWorld::Ptr container = MWBase::Environment::get().getWorldModel()->getPtr(refNum);
        if (body.isEmpty() || container.isEmpty() || !container.isInCell() || !visibleFor(player, container)
            || container.getCell()->getCell()->getWorldSpace() != body.getCell()->getCell()->getWorldSpace())
            return;
        const float reach = MWBase::Environment::get().getWorld()->getMaxActivationDistance() + activationSlack;
        if ((container.getRefData().getPosition().asVec3() - body.getRefData().getPosition().asVec3()).length() > reach)
            return;

        const ESM::RefId record = ESM::RefId::deserializeText(move.mRecord);
        MWWorld::ContainerStore& containerStore = container.getClass().getContainerStore(container);
        const int hadThere = containerStore.count(record);
        MWWorld::ContainerStore& bodyStore = body.getClass().getContainerStore(body);
        int moved = 0;
        const LootRules::Source* source = mLoot.uniqueSource(record);
        if (move.mTake && player.mStory && source != nullptr && source->mObject == refNum)
        {
            if (mLoot.isQuestItem(record))
            {
                // Its own quest copy first (the content's count), then any added since
                int& copies = player.mStory->questCopies()[{ refNum, record }];
                int wanted = std::min(move.mCount, containerStore.count(record) - copies);
                const int own = std::max(0, std::min(wanted, source->mCount - copies));
                if (own > 0)
                {
                    bodyStore.add(record, own, false);
                    copies += own;
                    moved += own;
                    wanted -= own;
                }
                if (wanted > 0)
                    moved += Containers::moveItems(containerStore, bodyStore, record, wanted, false);
                player.mStory->lootedUniques().insert(record);
            }
            else if (!player.mStory->lootedUniques().contains(record))
            {
                moved = Containers::moveItems(containerStore, bodyStore, record, move.mCount, false);
                if (moved > 0)
                    player.mStory->lootedUniques().insert(record);
            }
        }
        else if (!move.mTake && player.mStory && source != nullptr && source->mObject == refNum
            && mLoot.isQuestItem(record))
        {
            // Returning its copy undoes it so it can be taken again; only the excess is added for everyone
            int& copies = player.mStory->questCopies()[{ refNum, record }];
            const int undone = std::min({ move.mCount, copies, bodyStore.count(record) });
            if (undone > 0)
            {
                bodyStore.remove(record, undone);
                copies -= undone;
                moved += undone;
            }
            if (move.mCount > undone)
                moved += Containers::moveItems(bodyStore, containerStore, record, move.mCount - undone, true);
        }
        else
            moved = move.mTake ? Containers::moveItems(containerStore, bodyStore, record, move.mCount, false)
                               : Containers::moveItems(bodyStore, containerStore, record, move.mCount, true);
        player.mTouchedCells.insert(container.getCell());
        if (containerStore.count(record) < hadThere) // the world's, not a character's own copy
            mRespawns.noticeTaken(container, Respawns::Clock::now());
        // Taking what isn't yours is theft, as the container window reports it
        if (move.mTake && moved > 0)
        {
            for (const MWWorld::Ptr& item : bodyStore)
            {
                if (item.getCellRef().getRefId() != record)
                    continue;
                MWBase::Environment::get().getMechanicsManager()->itemTaken(body, item, container, moved);
                break;
            }
        }
        Log(Debug::Info) << "Network: " << player.mName << (move.mTake ? " takes " : " puts ") << moved << " "
                         << record << (move.mTake ? " from " : " into ") << container.getCellRef().getRefId();
        // The inventory sync covers the player's side
        sendContainerToViewers(container);
    }

    namespace
    {
        // One conversation step's text, as the dialogue window would show it
        struct DialogueCollector final : public MWBase::DialogueManager::ResponseCallback
        {
            std::vector<Protocol::DialogueReply::Response> mResponses;

            void addResponse(std::string_view title, std::string_view text) override
            {
                if (mResponses.size() < Protocol::maxDialogueResponses)
                    mResponses.push_back({ std::string(title.substr(0, Protocol::maxTopicLength)),
                        std::string(text.substr(0, Protocol::maxDialogueText)) });
            }
        };

        // For the character whose story is in scope
        Protocol::DialogueReply dialogueReply(const ESM::RefNum& speaker, std::uint8_t status, DialogueCollector& said)
        {
            MWBase::DialogueManager& dialogue = *MWBase::Environment::get().getDialogueManager();
            Protocol::DialogueReply reply;
            reply.mActor = { speaker.mIndex, speaker.mContentFile };
            reply.mStatus = status;
            reply.mResponses = std::move(said.mResponses);
            if (status == Protocol::DialogueReply::sStarted || status == Protocol::DialogueReply::sContinued
                || status == Protocol::DialogueReply::sForced)
            {
                for (const std::string& topic : dialogue.getAvailableTopics())
                {
                    if (reply.mTopics.size() >= Protocol::maxDialogueTopics)
                        break;
                    reply.mTopics.push_back({ topic.substr(0, Protocol::maxTopicLength),
                        static_cast<std::uint8_t>(dialogue.getTopicFlag(ESM::RefId::stringRefId(topic))) });
                }
                for (const auto& [text, id] : dialogue.getChoices())
                {
                    if (reply.mChoices.size() >= Protocol::maxDialogueChoices)
                        break;
                    reply.mChoices.emplace_back(text.substr(0, Protocol::maxDialogueText), id);
                }
                reply.mGoodbye = dialogue.isGoodbye() ? 1 : 0;
            }
            // The story's own, swapped in
            if (const MWWorld::Ptr actor = MWBase::Environment::get().getWorldModel()->getPtr(speaker);
                !actor.isEmpty() && actor.getClass().isActor())
            {
                reply.mGold = actor.getClass().getCreatureStats(actor).getGoldPool();
                if (actor.getClass().isNpc())
                {
                    const MWMechanics::NpcStats& stats = actor.getClass().getNpcStats(actor);
                    reply.mDisposition = stats.getBaseDisposition();
                    reply.mCrimeDisposition = stats.getCrimeDispositionModifier();
                }
            }
            return reply;
        }
    }

    Protocol::WorldClock NetServer::worldClock() const
    {
        MWWorld::DateTimeManager& time = *MWBase::Environment::get().getWorld()->getTimeManager();
        const ESM::EpochTimeStamp date = time.getEpochTimeStamp();
        Protocol::WorldClock clock;
        clock.mYear = date.mYear;
        clock.mMonth = date.mMonth;
        clock.mDay = date.mDay;
        clock.mDaysPassed = time.getTimeStamp().getDay();
        clock.mHour = std::clamp(date.mGameHour, 0.f, 23.999f);
        clock.mTimeScale = time.getGameTimeScale();
        for (const auto& [region, weather] : mWeather)
            clock.mWeather.push_back({ region, weather });
        return clock;
    }

    void NetServer::syncClock()
    {
        // Each region's weather, as the world's weather manager has it (it rolls a new one every few game hours)
        const auto now = std::chrono::steady_clock::now();
        if (mWeather.empty() || now - mWeatherCheckedAt >= std::chrono::seconds(1))
        {
            mWeatherCheckedAt = now;
            MWBase::World& world = *MWBase::Environment::get().getWorld();
            std::vector<std::pair<std::string, std::string>> weather;
            for (const ESM::Region& region : world.getStore().get<ESM::Region>())
            {
                const ESM::RefId current = world.getRegionWeather(region.mId);
                if (!current.empty() && weather.size() < Protocol::maxRegions)
                    weather.emplace_back(region.mId.serializeText(), current.serializeText());
            }
            mWeather = std::move(weather);
        }
        std::optional<Protocol::WorldClock> clock;
        for (auto& [connection, player] : mPlayers)
        {
            if (!player.mWelcomed || (player.mSentWeather == mWeather && now - player.mClockSentAt < std::chrono::seconds(5)))
                continue;
            if (!clock)
                clock = worldClock();
            send(connection, *clock, Net::Delivery::Reliable);
            player.mSentWeather = mWeather;
            player.mClockSentAt = now;
        }
    }

    void NetServer::sendRecords(Net::ConnectionId connection)
    {
        // Always sent, even empty: the client starts its own generated ids clear of the server's
        Protocol::Records message;
        std::size_t bytes = 0;
        for (const std::vector<std::byte>& record : mCreatedRecords)
        {
            if (message.mRecords.size() >= Protocol::maxRecordsPerMessage || bytes + record.size() > 256 * 1024)
            {
                send(connection, message, Net::Delivery::Reliable);
                message.mRecords.clear();
                bytes = 0;
            }
            message.mRecords.push_back(record);
            bytes += record.size();
        }
        send(connection, message, Net::Delivery::Reliable);
    }

    void NetServer::publishCreated(CreatedRecords& made)
    {
        std::vector<std::pair<std::string, std::vector<std::byte>>> records = made.takeNew();
        if (records.empty())
            return;
        std::vector<Storage::Write> writes;
        Protocol::Records message;
        for (auto& [key, data] : records)
        {
            if (data.size() > Protocol::maxPackedRecord)
            {
                Log(Debug::Error) << "Storage: the made record " << key << " is too large (" << data.size() << ")";
                continue;
            }
            writes.push_back(Storage::Write{ "record", key, data });
            message.mRecords.push_back(data);
            mCreatedRecords.push_back(std::move(data));
        }
        writes.push_back(Storage::Write{ "record", "counter", CreatedRecords::counter() });
        mStorage.commit(std::move(writes));
        Log(Debug::Info) << "Storage: " << message.mRecords.size() << " records made";
        for (auto& [connection, player] : mPlayers)
            if (player.mRecordsSent)
                send(connection, message, Net::Delivery::Reliable);
    }

    void NetServer::restockGold(const MWWorld::Ptr& merchant)
    {
        // As the vanilla dialogue window: a merchant's gold comes back after fBarterGoldResetDelay hours
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        MWMechanics::CreatureStats& stats = merchant.getClass().getCreatureStats(merchant);
        const float delay = world.getStore().get<ESM::GameSetting>().find("fBarterGoldResetDelay")->mValue.getFloat();
        if (world.getTimeStamp() >= stats.getLastRestockTime() + delay)
        {
            stats.setGoldPool(merchant.getClass().getBaseGold(merchant));
            stats.setLastRestockTime(world.getTimeStamp());
        }
    }

    namespace
    {
        // What a merchant sells, as the barter window lists it: the merchant first, then the containers it owns
        std::vector<MWWorld::Ptr> merchantSources(const MWWorld::Ptr& merchant)
        {
            std::vector<MWWorld::Ptr> sources{ merchant };
            MWBase::Environment::get().getWorld()->getContainersOwnedBy(merchant, sources);
            return sources;
        }

        bool sellable(const MWWorld::Ptr& merchant, const MWWorld::Ptr& item, int services, bool merchants)
        {
            if (item.getCellRef().getRefId() == MWWorld::ContainerStore::sGoldId
                || !item.getClass().showsInInventory(item) || !item.getClass().canSell(item, services))
                return false;
            // The merchant keeps what it wears
            if (merchants && item.getContainerStore() != nullptr && merchant.getClass().hasInventoryStore(merchant)
                && item.getContainerStore() == &merchant.getClass().getContainerStore(merchant)
                && merchant.getClass().getInventoryStore(merchant).isEquipped(item))
                return false;
            return true;
        }

        // The stack as the client saw it
        bool sameItem(const MWWorld::Ptr& item, const Protocol::InventoryItem& wanted)
        {
            const MWWorld::CellRef& ref = item.getCellRef();
            if (!Misc::StringUtils::ciEqual(ref.getRefId().serializeText(), wanted.mRecord)
                || ref.getCount() < wanted.mCount)
                return false;
            const std::int32_t charge = item.getClass().hasItemHealth(item) ? ref.getCharge() : -1;
            const std::string soul = ref.getSoul().empty() ? std::string() : ref.getSoul().serializeText();
            // The client's enchantment charge is the last whole point it was sent
            return charge == wanted.mCharge && std::abs(ref.getEnchantmentCharge() - wanted.mEnchantCharge) < 1.f
                && soul == wanted.mSoul;
        }

        // The window's price for a trade, positive when the merchant pays (TradeWindow::updateOffer)
        int merchantOffer(const MWWorld::Ptr& merchant, const std::vector<std::pair<MWWorld::Ptr, int>>& bought,
            const std::vector<std::pair<MWWorld::Ptr, int>>& sold)
        {
            MWBase::MechanicsManager& mechanics = *MWBase::Environment::get().getMechanicsManager();
            int offer = 0;
            for (const auto& [item, count] : bought)
            {
                const int basePrice = MWGui::getEffectiveValue(item, count);
                const int cap = static_cast<int>(std::max(1.f, 0.75f * basePrice));
                offer -= std::max(cap, mechanics.getBarterOffer(merchant, basePrice, true));
            }
            for (const auto& [item, count] : sold)
            {
                const int basePrice = MWGui::getEffectiveValue(item, count);
                const int cap = static_cast<int>(std::max(1.f, 0.75f * basePrice));
                const int selling = mechanics.getBarterOffer(merchant, basePrice, false);
                offer += merchant.getClass().isNpc() ? std::min(cap, selling) : selling;
            }
            return offer;
        }
    }

    void NetServer::openService(Net::ConnectionId connection, Player& player, const MWWorld::Ptr& speaker,
        MWBase::DialogueManager::ServiceType service, MWBase::DialogueManager::ResponseCallback& said)
    {
        MWBase::DialogueManager& dialogue = *MWBase::Environment::get().getDialogueManager();
        using Dialogue = MWBase::DialogueManager;
        const int services = speaker.getClass().getServices(speaker);
        bool given = false;
        switch (service)
        {
            case Dialogue::Barter:
                given = (services & ESM::NPC::AllItems) != 0;
                break;
            case Dialogue::Spells:
                given = (services & ESM::NPC::Spells) != 0;
                break;
            case Dialogue::Training:
                given = (services & ESM::NPC::Training) != 0;
                break;
            case Dialogue::Repair:
                given = (services & ESM::NPC::Repair) != 0;
                break;
            case Dialogue::Travel:
                given = !destinationsOf(speaker).empty();
                break;
            case Dialogue::Spellmaking:
                given = (services & ESM::NPC::Spellmaking) != 0;
                break;
            case Dialogue::Enchanting:
                given = (services & ESM::NPC::Enchanting) != 0;
                break;
            default:
                return;
        }
        if (!given)
            return;
        // The speaker's own refusal ("I don't deal with your kind"), as stock checks it
        if (dialogue.checkServiceRefused(&said, service))
        {
            Log(Debug::Info) << "Network: " << speaker.getCellRef().getRefId() << " refuses " << player.mName
                             << " service " << service;
            return;
        }
        Protocol::ServiceOpen open;
        open.mActor = toWireRefNum(speaker.getCellRef().getRefNum());
        open.mService = static_cast<std::uint8_t>(service);
        open.mGold = speaker.getClass().getCreatureStats(speaker).getGoldPool();
        player.mServiceWith = speaker.getCellRef().getRefNum();
        if (service != Dialogue::Barter)
        {
            Log(Debug::Info) << "Network: " << player.mName << " opens service " << service << " with "
                             << speaker.getCellRef().getRefId();
            send(connection, open, Net::Delivery::Reliable);
            return;
        }
        for (const MWWorld::Ptr& source : merchantSources(speaker))
        {
            MWWorld::ContainerStore& store = source.getClass().getContainerStore(source);
            store.resolve();
            for (const MWWorld::Ptr& item : store)
            {
                if (!sellable(speaker, item, services, true) || open.mGoods.size() >= Protocol::maxInventoryItems)
                    continue;
                Protocol::InventoryItem good = Containers::itemOf(item);
                open.mGoods.push_back(std::move(good));
            }
        }
        open.mGold = speaker.getClass().getCreatureStats(speaker).getGoldPool();
        player.mBarterWith = speaker.getCellRef().getRefNum();
        Log(Debug::Info) << "Network: " << player.mName << " barters with " << speaker.getCellRef().getRefId() << " ("
                         << open.mGoods.size() << " goods, " << open.mGold << " gold)";
        send(connection, open, Net::Delivery::Reliable);
    }

    std::vector<std::pair<std::string, ESM::Position>> NetServer::destinationsOf(const MWWorld::Ptr& actor)
    {
        // As the travel window lists them, by the cell name it shows
        std::vector<ESM::Transport::Dest> transport;
        if (actor.getClass().isNpc())
            transport = actor.get<ESM::NPC>()->mBase->getTransport();
        else if (actor.getType() == ESM::Creature::sRecordId)
            transport = actor.get<ESM::Creature>()->mBase->getTransport();
        std::vector<std::pair<std::string, ESM::Position>> destinations;
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        for (const ESM::Transport::Dest& dest : transport)
        {
            std::string name = dest.mCellName;
            if (name.empty())
                name = std::string(MWBase::Environment::get().getWorld()->getCellName(&worldModel.getExterior(
                    ESM::positionToExteriorCellLocation(dest.mPos.pos[0], dest.mPos.pos[1]))));
            else if (worldModel.findCell(name, false) == nullptr)
                continue;
            destinations.emplace_back(std::move(name), dest.mPos);
        }
        return destinations;
    }

    namespace
    {
        // The effects a character may put in a spell or an enchantment: those of the spells it knows
        // (EffectEditorBase::startEditing), with the editor's bounds
        bool effectsAllowed(const MWWorld::Ptr& body, const ESM::EffectList& effects, int requiredFlag, bool constant)
        {
            if (effects.mList.empty() || effects.mList.size() > 8)
                return false;
            const MWWorld::ESMStore& store = *MWBase::Environment::get().getESMStore();
            std::set<ESM::RefId> known;
            for (const ESM::Spell* spell : body.getClass().getCreatureStats(body).getSpells())
                if (spell->mData.mType == ESM::Spell::ST_Spell)
                    for (const ESM::IndexedENAMstruct& effect : spell->mEffects.mList)
                        known.insert(effect.mData.mEffectID);
            for (const ESM::IndexedENAMstruct& indexed : effects.mList)
            {
                const ESM::ENAMstruct& effect = indexed.mData;
                const ESM::MagicEffect* magic = store.get<ESM::MagicEffect>().search(effect.mEffectID);
                if (magic == nullptr || (magic->mData.mFlags & requiredFlag) == 0 || !known.contains(effect.mEffectID))
                    return false;
                // A spell's ranges are the effect's; an enchantment's are as the window leaves them: constant ones
                // on oneself, others where switching cast styles put them
                const int rangeFlags[] = { ESM::MagicEffect::CastSelf, ESM::MagicEffect::CastTouch,
                    ESM::MagicEffect::CastTarget };
                if (effect.mRange < 0 || effect.mRange > 2 || (constant && effect.mRange != ESM::RT_Self)
                    || (requiredFlag == ESM::MagicEffect::AllowSpellmaking
                        && (magic->mData.mFlags & rangeFlags[effect.mRange]) == 0))
                    return false;
                if (effect.mMagnMin < 0 || effect.mMagnMax > 100 || effect.mMagnMin > effect.mMagnMax
                    || effect.mArea < 0 || effect.mArea > 50 || effect.mDuration < 0
                    || (!constant && effect.mDuration > 1440))
                    return false;
            }
            return true;
        }

        ESM::EffectList effectListOf(const std::vector<Protocol::MagicEffect>& wire)
        {
            std::vector<ESM::ENAMstruct> effects;
            for (const Protocol::MagicEffect& each : wire)
            {
                ESM::ENAMstruct effect;
                effect.mEffectID = ESM::RefId::deserializeText(each.mEffect);
                effect.mSkill = each.mSkill.empty() ? ESM::RefId() : ESM::RefId::deserializeText(each.mSkill);
                effect.mAttribute
                    = each.mAttribute.empty() ? ESM::RefId() : ESM::RefId::deserializeText(each.mAttribute);
                effect.mRange = each.mRange;
                effect.mArea = each.mArea;
                effect.mDuration = each.mDuration;
                effect.mMagnMin = each.mMagnitudeMin;
                effect.mMagnMax = each.mMagnitudeMax;
                effects.push_back(effect);
            }
            ESM::EffectList list;
            list.populate(effects);
            return list;
        }
    }

    void NetServer::handleServiceUse(Net::ConnectionId connection, Player& player, const Protocol::ServiceUse& use)
    {
        using Dialogue = MWBase::DialogueManager;
        const ESM::RefNum refNum{ use.mActor.mIndex, use.mActor.mContentFile };
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        if (!player.mStory || body.isEmpty() || body.getClass().getCreatureStats(body).isDead())
            return;
        // Brewing, repairing, recharging and enchanting with a soul gem of one's own need nobody
        if (!refNum.isSet()
            && (use.mService == MWGui::sAlchemy || use.mService == MWGui::sSelfRepair
                || use.mService == MWGui::sRecharge || use.mService == Dialogue::Enchanting))
        {
            craftAlone(connection, player, body, use);
            return;
        }
        if (player.mServiceWith != refNum || player.mTalkingTo != refNum)
            return;
        const MWWorld::Ptr actor = speakerFor(player, refNum, 2.f);
        if (actor.isEmpty())
            return;
        NoticeCapture notices(player.mNotices, player.mChoices);
        StoryScope scope(mStories.mEnvironment, *player.mStory, body);
        scope.useLocals(actor);
        scope.useActor(actor);
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        MWBase::MechanicsManager& mechanics = *MWBase::Environment::get().getMechanicsManager();
        const MWWorld::Store<ESM::GameSetting>& gmst = world.getStore().get<ESM::GameSetting>();
        MWWorld::ContainerStore& bodyStore = body.getClass().getContainerStore(body);
        MWMechanics::CreatureStats& actorStats = actor.getClass().getCreatureStats(actor);
        const int services = actor.getClass().getServices(actor);
        const int gold = bodyStore.count(MWWorld::ContainerStore::sGoldId);
        Protocol::ServiceDone done;
        done.mActor = use.mActor;
        done.mService = use.mService;
        done.mId = use.mId;
        // Paid as the windows do: the player's gold goes to the actor's gold for this character
        const auto pay = [&](int price) {
            bodyStore.remove(MWWorld::ContainerStore::sGoldId, price);
            actorStats.setGoldPool(actorStats.getGoldPool() + price);
        };
        const auto finish = [&](bool ok, std::string_view what) {
            done.mDone = ok ? 1 : 0;
            Log(Debug::Info) << "Network: " << player.mName << (ok ? " gets " : " is refused ") << what << " from "
                             << actor.getCellRef().getRefId();
            send(connection, done, Net::Delivery::Reliable);
        };

        switch (use.mService)
        {
            case Dialogue::Training:
            {
                // TrainingWindow: the trainer's three best skills, for the player's base skill times iTrainingMod
                const ESM::Skill* skill = world.getStore().get<ESM::Skill>().search(ESM::RefId::deserializeText(use.mId));
                if ((services & ESM::NPC::Training) == 0 || skill == nullptr || !actor.getClass().isNpc())
                    return;
                const MWMechanics::NpcStats& trainer = actor.getClass().getNpcStats(actor);
                std::vector<std::pair<float, ESM::RefId>> best;
                for (const ESM::Skill& each : world.getStore().get<ESM::Skill>())
                    best.emplace_back(trainer.getSkill(each.mId).getModified(), each.mId);
                std::stable_sort(best.begin(), best.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
                best.resize(std::min<std::size_t>(best.size(), 3));
                if (std::none_of(best.begin(), best.end(), [&](const auto& each) { return each.second == skill->mId; }))
                    return;
                MWMechanics::NpcStats& stats = body.getClass().getNpcStats(body);
                const float base = stats.getSkill(skill->mId).getBase();
                int price = std::max(1, static_cast<int>(base * gmst.find("iTrainingMod")->mValue.getInteger()));
                price = mechanics.getBarterOffer(actor, price, true);
                if (price > gold)
                    return finish(false, "training (not enough gold)");
                const float trainerSkill = ::Settings::game().mTrainersTrainingSkillsBasedOnBaseSkill
                    ? trainer.getSkill(skill->mId).getBase()
                    : trainer.getSkill(skill->mId).getModified();
                if (trainerSkill <= base)
                {
                    player.mNotices.push_back("#{sServiceTrainingWords}");
                    return finish(false, "training (knows no more)");
                }
                if (base >= stats.getAttribute(skill->mData.mAttribute).getModified())
                {
                    player.mNotices.push_back("#{sNotifyMessage17}");
                    return finish(false, "training (above its attribute)");
                }
                MWBase::Environment::get().getLuaManager()->skillLevelUp(body, skill->mId, "trainer");
                pay(price);
                return finish(true, "training in " + skill->mId.toDebugString() + " for " + std::to_string(price));
            }
            case Dialogue::Spells:
            {
                // SpellBuyingWindow: a spell it knows and the player doesn't
                const ESM::Spell* spell = world.getStore().get<ESM::Spell>().search(ESM::RefId::deserializeText(use.mId));
                MWMechanics::Spells& spells = body.getClass().getCreatureStats(body).getSpells();
                if ((services & ESM::NPC::Spells) == 0 || spell == nullptr || spell->mData.mType != ESM::Spell::ST_Spell
                    || !actorStats.getSpells().hasSpell(spell) || spells.hasSpell(spell))
                    return;
                int price = std::max(1,
                    static_cast<int>(MWMechanics::calcSpellCost(*spell) * gmst.find("fSpellValueMult")->mValue.getFloat()));
                price = mechanics.getBarterOffer(actor, price, true);
                if (price > gold)
                    return finish(false, "a spell (not enough gold)");
                spells.add(spell);
                pay(price);
                return finish(true, "the spell " + spell->mId.toDebugString() + " for " + std::to_string(price));
            }
            case Dialogue::Repair:
            {
                // MerchantRepair: a worn weapon or armour it carries
                if ((services & ESM::NPC::Repair) == 0)
                    return;
                MWWorld::Ptr item;
                for (const MWWorld::Ptr& each : bodyStore)
                    if ((each.getType() == ESM::Weapon::sRecordId || each.getType() == ESM::Armor::sRecordId)
                        && each.getClass().hasItemHealth(each) && sameItem(each, use.mItem))
                    {
                        item = each;
                        break;
                    }
                if (item.isEmpty())
                    return;
                const int maxDurability = item.getClass().getItemMaxHealth(item);
                const int durability = item.getClass().getItemHealth(item);
                if (maxDurability <= durability || maxDurability == 0)
                    return;
                const float p = static_cast<float>(std::max(1, item.getClass().getValue(item)));
                const float r = static_cast<float>(std::max(1, static_cast<int>(maxDurability / p)));
                int x = static_cast<int>((maxDurability - durability) / r);
                x = std::max(1, static_cast<int>(gmst.find("fRepairMult")->mValue.getFloat() * x));
                const int price = mechanics.getBarterOffer(actor, x, true);
                if (price > gold)
                    return finish(false, "a repair (not enough gold)");
                item.getCellRef().setCharge(maxDurability);
                bodyStore.restack(item);
                pay(price);
                return finish(true, "a repair for " + std::to_string(price));
            }
            case Dialogue::Spellmaking:
            {
                // SpellCreationDialog: the spell's cost and its price, from the effects the character knows
                if ((services & ESM::NPC::Spellmaking) == 0 || use.mName.empty())
                    return;
                ESM::Spell spell;
                spell.mName = use.mName;
                spell.mEffects = effectListOf(use.mEffects);
                if (!effectsAllowed(body, spell.mEffects, ESM::MagicEffect::AllowSpellmaking, false))
                    return finish(false, "a spell made (effects it doesn't know)");
                float y = 0;
                for (const ESM::IndexedENAMstruct& effect : spell.mEffects.mList)
                {
                    y += std::max(1.f,
                        MWMechanics::calcEffectCost(effect.mData, nullptr, MWMechanics::EffectCostMethod::PlayerSpell));
                    if (effect.mData.mRange == ESM::RT_Target)
                        y *= 1.5;
                }
                spell.mData.mCost = static_cast<int>(y);
                spell.mData.mType = ESM::Spell::ST_Spell;
                spell.mData.mFlags = 0;
                if (spell.mData.mCost <= 0)
                    return;
                int price = std::max(1, static_cast<int>(y * gmst.find("fSpellMakingValueMult")->mValue.getFloat()));
                price = mechanics.getBarterOffer(actor, price, true);
                if (price > gold)
                {
                    player.mNotices.push_back("#{sNotifyMessage18}");
                    return finish(false, "a spell made (not enough gold)");
                }
                CreatedRecords made;
                made.begin();
                const ESM::Spell* record = world.getStore().insert(spell);
                body.getClass().getCreatureStats(body).getSpells().add(record->mId);
                publishCreated(made);
                pay(price);
                done.mId = record->mId.serializeText();
                return finish(true, "the spell \"" + spell.mName + "\" made for " + std::to_string(price));
            }
            case Dialogue::Enchanting:
            {
                if ((services & ESM::NPC::Enchanting) == 0)
                    return;
                return enchant(connection, player, body, actor, use);
            }
            case Dialogue::Travel:
            {
                // TravelWindow: the price by distance (a guild guide's fixed), times those who come along
                const std::vector<std::pair<std::string, ESM::Position>> destinations = destinationsOf(actor);
                const auto dest = std::find_if(destinations.begin(), destinations.end(),
                    [&](const auto& each) { return Misc::StringUtils::ciEqual(each.first, use.mId); });
                if (dest == destinations.end())
                    return;
                const ESM::Position& pos = dest->second;
                const bool interior = !use.mId.empty()
                    && MWBase::Environment::get().getWorldModel()->findCell(dest->first, false) != nullptr
                    && !MWBase::Environment::get().getWorldModel()->findCell(dest->first, false)->isExterior();
                const ESM::Position from = body.getRefData().getPosition();
                int price = 0;
                if (!actor.getCell()->isExterior())
                    price = gmst.find("fMagesGuildTravel")->mValue.getInteger();
                else
                {
                    const double d = std::sqrt(std::pow(pos.pos[0] - from.pos[0], 2) + std::pow(pos.pos[1] - from.pos[1], 2)
                        + std::pow(pos.pos[2] - from.pos[2], 2));
                    const float fTravelMult = gmst.find("fTravelMult")->mValue.getFloat();
                    price = static_cast<int>(fTravelMult != 0 ? d / fTravelMult : d);
                }
                std::set<MWWorld::Ptr> followers;
                MWWorld::ActionTeleport::getFollowers(body, followers, !interior);
                price *= 1 + static_cast<int>(followers.size());
                price = mechanics.getBarterOffer(actor, std::max(1, price), true);
                if (price > gold)
                    return finish(false, "travel (not enough gold)");
                pay(price);
                // The journey's hours heal as a sleep would; world time is shared and doesn't move
                if (actor.getCell()->isExterior())
                {
                    const float d = (osg::Vec2f(pos.pos[0], pos.pos[1]) - osg::Vec2f(from.pos[0], from.pos[1])).length();
                    const int hours = static_cast<int>(d / gmst.find("fTravelTimeMult")->mValue.getFloat());
                    for (int hour = 0; hour < hours; ++hour)
                        mechanics.restoreDynamicStats(body, 1, true);
                }
                const ESM::ExteriorCellLocation posCell = ESM::positionToExteriorCellLocation(pos.pos[0], pos.pos[1]);
                const ESM::RefId cellId = ESM::Cell::generateIdForCell(!interior, dest->first, posCell.mX, posCell.mY);
                finish(true, "travel to " + dest->first + " for " + std::to_string(price));
                MWWorld::ActionTeleport(cellId, pos, true).execute(body);
                return;
            }
            default:
                return;
        }
    }

    void NetServer::craftAlone(
        Net::ConnectionId connection, Player& player, const MWWorld::Ptr& body, const Protocol::ServiceUse& use)
    {
        NoticeCapture notices(player.mNotices, player.mChoices);
        StoryScope scope(mStories.mEnvironment, *player.mStory, body);
        if (use.mService == MWBase::DialogueManager::Enchanting)
        {
            enchant(connection, player, body, body, use);
            return;
        }
        if (use.mService == MWGui::sSelfRepair || use.mService == MWGui::sRecharge)
        {
            repairAlone(connection, player, body, use);
            return;
        }
        // AlchemyWindow::createPotions: the ingredients picked, the character's own apparatus
        MWWorld::ContainerStore& store = body.getClass().getContainerStore(body);
        MWMechanics::Alchemy alchemy;
        alchemy.setAlchemist(body);
        for (const Protocol::InventoryItem& wanted : use.mIngredients)
            for (const MWWorld::Ptr& item : store)
                if (item.getType() == ESM::Ingredient::sRecordId
                    && Misc::StringUtils::ciEqual(item.getCellRef().getRefId().serializeText(), wanted.mRecord))
                {
                    alchemy.addIngredient(item);
                    break;
                }
        alchemy.setPotionName(use.mName);
        int count = std::min(use.mCount, alchemy.countPotionsToBrew());
        CreatedRecords made;
        made.begin();
        const MWMechanics::Alchemy::Result result = alchemy.create(use.mName, count);
        publishCreated(made);
        Protocol::ServiceDone done;
        done.mService = static_cast<std::uint8_t>(use.mService);
        done.mDone = static_cast<std::uint8_t>(result);
        done.mId = std::to_string(count);
        Log(Debug::Info) << "Network: " << player.mName << " brews " << count << " \"" << use.mName << "\" ("
                         << static_cast<int>(result) << ")";
        send(connection, done, Net::Delivery::Reliable);
    }

    void NetServer::repairAlone(
        Net::ConnectionId connection, Player& player, const MWWorld::Ptr& body, const Protocol::ServiceUse& use)
    {
        // Repair::onRepairItem and Recharge::onItemClicked, with stock's Repair and rechargeItem doing the work
        const bool repairing = use.mService == MWGui::sSelfRepair;
        MWWorld::ContainerStore& store = body.getClass().getContainerStore(body);
        MWWorld::Ptr tool;
        MWWorld::Ptr item;
        for (const MWWorld::Ptr& each : store)
        {
            if (tool.isEmpty() && sameItem(each, use.mGem))
                tool = each;
            else if (item.isEmpty() && sameItem(each, use.mItem))
                item = each;
        }
        Protocol::ServiceDone done;
        done.mService = use.mService;
        bool usable = !tool.isEmpty() && !item.isEmpty();
        float before = 0.f;
        if (usable && repairing)
        {
            usable = tool.getType() == ESM::Repair::sRecordId && tool.getClass().getItemHealth(tool) > 0
                && (item.getType() == ESM::Weapon::sRecordId || item.getType() == ESM::Armor::sRecordId)
                && item.getClass().hasItemHealth(item)
                && item.getClass().getItemHealth(item) < item.getClass().getItemMaxHealth(item);
            before = usable ? static_cast<float>(item.getClass().getItemHealth(item)) : 0.f;
        }
        else if (usable)
        {
            const ESM::Enchantment* enchantment = MWBase::Environment::get().getESMStore()->get<ESM::Enchantment>().search(
                item.getClass().getEnchantment(item));
            const ESM::RefId& soul = tool.getCellRef().getSoul();
            usable = tool.getType() == ESM::Miscellaneous::sRecordId && !soul.empty()
                && MWBase::Environment::get().getESMStore()->get<ESM::Creature>().search(soul) != nullptr
                && enchantment != nullptr && item.getCellRef().getEnchantmentCharge() != -1
                && item.getCellRef().getEnchantmentCharge() < MWMechanics::getEnchantmentCharge(*enchantment);
            before = item.getCellRef().getEnchantmentCharge();
        }
        if (!usable)
        {
            send(connection, done, Net::Delivery::Reliable);
            return;
        }
        const std::string what = item.getCellRef().getRefId().toDebugString();
        float after = before;
        {
            const MWMechanics::RemotePlayerScope character(body);
            if (repairing)
            {
                MWMechanics::Repair repair;
                repair.setTool(tool);
                repair.repair(item);
                after = static_cast<float>(item.getCellRef().getCharge());
            }
            else
            {
                MWMechanics::rechargeItem(item, tool);
                after = item.getCellRef().getEnchantmentCharge();
            }
        }
        done.mDone = after > before ? 1 : 2;
        Log(Debug::Info) << "Network: " << player.mName << (repairing ? " repairs " : " recharges ") << what << ": "
                         << before << " to " << after;
        send(connection, done, Net::Delivery::Reliable);
    }

    void NetServer::enchant(Net::ConnectionId connection, Player& player, const MWWorld::Ptr& body,
        const MWWorld::Ptr& enchanter, const Protocol::ServiceUse& use)
    {
        // EnchantingDialog::onBuyButtonClicked, with stock's Enchanting doing the work
        const bool self = enchanter == body;
        MWWorld::ContainerStore& store = body.getClass().getContainerStore(body);
        MWWorld::Ptr item;
        MWWorld::Ptr gem;
        for (const MWWorld::Ptr& each : store)
        {
            if (item.isEmpty() && sameItem(each, use.mItem) && each.getClass().getEnchantment(each).empty())
                item = each;
            else if (gem.isEmpty() && each.getClass().isSoulGem(each) && sameItem(each, use.mGem))
                gem = each;
        }
        Protocol::ServiceDone done;
        done.mActor = self ? Protocol::RefNum{} : toWireRefNum(enchanter.getCellRef().getRefNum());
        done.mService = static_cast<std::uint8_t>(MWBase::DialogueManager::Enchanting);
        const auto finish = [&](std::uint8_t outcome, std::string_view what) {
            done.mDone = outcome;
            Log(Debug::Info) << "Network: " << player.mName << " enchants: " << what;
            send(connection, done, Net::Delivery::Reliable);
        };
        if (item.isEmpty() || gem.isEmpty() || gem.getCellRef().getSoul().empty() || use.mName.empty())
            return finish(0, "nothing to enchant");
        MWMechanics::Enchanting enchanting;
        enchanting.setSelfEnchanting(self);
        enchanting.setEnchanter(enchanter);
        enchanting.setOldItem(item);
        enchanting.setSoulGem(gem);
        for (int i = 0; i < 4 && enchanting.getCastStyle() != use.mCastStyle; ++i)
            enchanting.nextCastStyle();
        const ESM::EffectList effects = effectListOf(use.mEffects);
        std::string asked;
        for (const ESM::IndexedENAMstruct& effect : effects.mList)
            asked += " " + effect.mData.mEffectID.toDebugString() + " range " + std::to_string(effect.mData.mRange)
                + " magnitude " + std::to_string(effect.mData.mMagnMin) + "-" + std::to_string(effect.mData.mMagnMax)
                + " area " + std::to_string(effect.mData.mArea) + " duration "
                + std::to_string(effect.mData.mDuration) + ";";
        if (enchanting.getCastStyle() != use.mCastStyle)
        {
            return finish(0,
                "cast style " + std::to_string(use.mCastStyle) + " can't be put on "
                    + item.getCellRef().getRefId().toDebugString());
        }
        if (!effectsAllowed(body, effects, ESM::MagicEffect::AllowEnchanting,
                use.mCastStyle == ESM::Enchantment::ConstantEffect))
        {
            return finish(0, "effects it doesn't know or can't put there:" + asked);
        }
        enchanting.setNewItemName(use.mName);
        enchanting.setEffect(effects);
        if (static_cast<int>(enchanting.getEnchantPoints(false)) > enchanting.getMaxEnchantValue())
        {
            player.mNotices.push_back("#{sNotifyMessage29}");
            return finish(0, "too much for the item");
        }
        if (!self)
        {
            if (enchanting.getEnchantPrice() > store.count(MWWorld::ContainerStore::sGoldId))
            {
                player.mNotices.push_back("#{sNotifyMessage18}");
                return finish(0, "not enough gold");
            }
            // Stolen from the enchanter: taken back, as stock
            MWBase::MechanicsManager& mechanics = *MWBase::Environment::get().getMechanicsManager();
            for (const MWWorld::Ptr& each : { item, gem })
                if (mechanics.isItemStolenFrom(each.getCellRef().getRefId(), enchanter))
                {
                    player.mNotices.push_back(Misc::StringUtils::format(
                        MWBase::Environment::get().getESMStore()->get<ESM::GameSetting>().find("sNotifyMessage49")
                            ->mValue.getString(),
                        each.getClass().getName(each)));
                    mechanics.confiscateStolenItemToOwner(body, each, enchanter, 1);
                    return finish(3, "stolen goods taken back");
                }
        }
        CreatedRecords made;
        made.begin();
        const bool created = enchanting.create();
        publishCreated(made);
        finish(created ? 1 : 2, created ? "\"" + use.mName + "\" made" : "the enchantment failed");
    }

    void NetServer::handleTrade(Net::ConnectionId connection, Player& player, const Protocol::Trade& trade)
    {
        const ESM::RefNum refNum{ trade.mMerchant.mIndex, trade.mMerchant.mContentFile };
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        if (!player.mStory || body.isEmpty() || player.mBarterWith != refNum || player.mTalkingTo != refNum)
            return;
        const MWWorld::Ptr merchant = speakerFor(player, refNum, 2.f);
        if (merchant.isEmpty())
            return;
        NoticeCapture notices(player.mNotices, player.mChoices);
        StoryScope scope(mStories.mEnvironment, *player.mStory, body);
        scope.useLocals(merchant);
        scope.useActor(merchant);
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        MWBase::MechanicsManager& mechanics = *MWBase::Environment::get().getMechanicsManager();
        const MWWorld::Store<ESM::GameSetting>& gmst = world.getStore().get<ESM::GameSetting>();
        MWMechanics::CreatureStats& merchantStats = merchant.getClass().getCreatureStats(merchant);
        MWWorld::ContainerStore& bodyStore = body.getClass().getContainerStore(body);
        const int services = merchant.getClass().getServices(merchant);
        Protocol::TradeResult result;
        result.mMerchant = trade.mMerchant;
        const auto answer = [&](std::uint8_t accepted) {
            result.mAccepted = accepted;
            result.mGold = merchantStats.getGoldPool();
            send(connection, result, Net::Delivery::Reliable);
        };

        // The stacks the client means, each used once
        std::vector<std::pair<MWWorld::Ptr, int>> bought;
        std::vector<std::pair<MWWorld::Ptr, int>> sold;
        const auto taken = [](const std::vector<std::pair<MWWorld::Ptr, int>>& lines, const MWWorld::Ptr& item) {
            return std::any_of(lines.begin(), lines.end(), [&](const auto& line) { return line.first == item; });
        };
        const std::vector<MWWorld::Ptr> sources = merchantSources(merchant);
        for (const Protocol::InventoryItem& wanted : trade.mBought)
        {
            MWWorld::Ptr found;
            for (const MWWorld::Ptr& source : sources)
            {
                for (const MWWorld::Ptr& item : source.getClass().getContainerStore(source))
                    if (sellable(merchant, item, services, true) && sameItem(item, wanted) && !taken(bought, item))
                    {
                        found = item;
                        break;
                    }
                if (!found.isEmpty())
                    break;
            }
            if (found.isEmpty())
            {
                player.mNotices.push_back("#{sBarterDialog11}");
                answer(2);
                return;
            }
            bought.emplace_back(found, wanted.mCount);
        }
        for (const Protocol::InventoryItem& wanted : trade.mSold)
        {
            MWWorld::Ptr found;
            for (const MWWorld::Ptr& item : bodyStore)
                if (sellable(merchant, item, services, false) && sameItem(item, wanted) && !taken(sold, item))
                {
                    found = item;
                    break;
                }
            if (found.isEmpty())
            {
                player.mNotices.push_back("#{sBarterDialog11}");
                answer(2);
                return;
            }
            sold.emplace_back(found, wanted.mCount);
        }
        if (bought.empty() && sold.empty())
            return;

        const int offer = merchantOffer(merchant, bought, sold);
        const int balance = trade.mBalance;
        const int gold = bodyStore.count(MWWorld::ContainerStore::sGoldId);
        if (balance < 0 && gold < -balance)
        {
            player.mNotices.push_back("#{sBarterDialog1}");
            answer(2);
            return;
        }
        if (balance > 0 && merchantStats.getGoldPool() < balance)
        {
            player.mNotices.push_back("#{sBarterDialog2}");
            answer(2);
            return;
        }
        // Selling back what was stolen from it: confiscated, as stock
        for (const auto& [item, count] : sold)
        {
            if (!mechanics.isItemStolenFrom(item.getCellRef().getRefId(), merchant))
                continue;
            player.mNotices.push_back(Misc::StringUtils::format(
                gmst.find("sNotifyMessage49")->mValue.getString(), item.getClass().getName(item)));
            mechanics.confiscateStolenItemToOwner(body, item, merchant, count);
            Log(Debug::Info) << "Network: " << merchant.getCellRef().getRefId() << " takes back what " << player.mName
                             << " stole from it";
            answer(3);
            return;
        }

        const bool accepted = MWGui::haggle(body, merchant, balance, offer);
        if (merchant.getClass().isNpc())
            MWBase::Environment::get().getDialogueManager()->applyBarterDispositionChange(
                gmst.find(accepted ? "iBarterSuccessDisposition" : "iBarterFailDisposition")->mValue.getInteger());
        Log(Debug::Info) << "Network: " << player.mName << " offers " << balance << " to "
                         << merchant.getCellRef().getRefId() << " for " << bought.size() << " bought, " << sold.size()
                         << " sold (its price " << offer << "): " << (accepted ? "accepted" : "refused");
        if (!accepted)
        {
            answer(0);
            return;
        }

        // Bought from the merchant or its containers, sold to the merchant
        MWWorld::ContainerStore& merchantStore = merchant.getClass().getContainerStore(merchant);
        std::vector<MWWorld::Ptr> containers;
        for (const auto& [item, count] : bought)
        {
            MWWorld::ContainerStore* from = item.getContainerStore();
            bodyStore.add(item, count, false);
            if (from != nullptr)
            {
                if (from != &merchantStore && !from->getPtr().isEmpty()
                    && std::find(containers.begin(), containers.end(), from->getPtr()) == containers.end())
                    containers.push_back(from->getPtr());
                from->remove(item, count);
            }
        }
        for (const auto& [item, count] : sold)
        {
            merchantStore.add(item, count, false);
            bodyStore.remove(item, count);
        }
        if (balance > 0)
            bodyStore.add(MWWorld::ContainerStore::sGoldId, balance);
        else if (balance < 0)
            bodyStore.remove(MWWorld::ContainerStore::sGoldId, -balance);
        merchantStats.setGoldPool(merchantStats.getGoldPool() - balance);
        player.mTouchedCells.insert(merchant.getCell());
        for (const MWWorld::Ptr& container : containers)
        {
            player.mTouchedCells.insert(container.getCell());
            sendContainerToViewers(container);
        }
        answer(1);
    }

    MWWorld::Ptr NetServer::speakerFor(const Player& player, const ESM::RefNum& refNum, float reachFactor)
    {
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        const MWWorld::Ptr speaker = MWBase::Environment::get().getWorldModel()->getPtr(refNum);
        if (body.isEmpty() || speaker.isEmpty() || !speaker.isInCell() || !speaker.getRefData().isEnabled()
            || !visibleFor(player, speaker)
            || !speaker.getClass().isActor() || mBodies.isBody(refNum)
            || speaker.getClass().getCreatureStats(speaker).isDead()
            || body.getClass().getCreatureStats(body).isDead()
            || speaker.getCell()->getCell()->getWorldSpace() != body.getCell()->getCell()->getWorldSpace())
            return {};
        const float reach
            = (MWBase::Environment::get().getWorld()->getMaxActivationDistance() + activationSlack) * reachFactor;
        if ((speaker.getRefData().getPosition().asVec3() - body.getRefData().getPosition().asVec3()).length() > reach)
            return {};
        return speaker;
    }

    void NetServer::handleTalk(Net::ConnectionId connection, Player& player, const Protocol::Talk& talk)
    {
        const ESM::RefNum refNum{ talk.mActor.mIndex, talk.mActor.mContentFile };
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        const MWWorld::Ptr speaker = speakerFor(player, refNum, 1.f);
        if (speaker.isEmpty() || !player.mStory)
        {
            const MWWorld::Ptr wanted = MWBase::Environment::get().getWorldModel()->getPtr(refNum);
            if (!wanted.isEmpty() && !body.isEmpty() && wanted.isInCell())
                Log(Debug::Info) << "Network: " << player.mName << " cannot talk to " << wanted.getCellRef().getRefId()
                                 << " ("
                                 << static_cast<int>((wanted.getRefData().getPosition().asVec3()
                                                         - body.getRefData().getPosition().asVec3())
                                                         .length())
                                 << " units away"
                                 << (wanted.getClass().isActor() && wanted.getClass().getCreatureStats(wanted).isDead()
                                            ? ", dead"
                                            : "")
                                 << (visibleFor(player, wanted) ? "" : ", not in this character's world") << ")";
            send(connection, Protocol::DialogueReply{ talk.mActor, Protocol::DialogueReply::sRefused }, Net::Delivery::Reliable);
            return;
        }
        NoticeCapture notices(player.mNotices, player.mChoices);
        // As Npc::activate: a sneaking character, or anyone with an NPC that's down, steals instead, unless they fight
        const MWMechanics::CreatureStats& speakerStats = speaker.getClass().getCreatureStats(speaker);
        if (!body.isEmpty() && speaker.getClass().isNpc() && !speakerStats.getAiSequence().isInCombat(body)
            && (speakerStats.getKnockedDown()
                || MWBase::Environment::get().getMechanicsManager()->isSneaking(body)))
        {
            openPickpocket(connection, player, body, speaker);
            return;
        }
        // As vanilla: nobody talks while fighting
        if (speaker.getClass().getCreatureStats(speaker).getAiSequence().isInCombat())
        {
            Log(Debug::Info) << "Network: " << player.mName << " cannot talk to " << speaker.getCellRef().getRefId()
                             << " (fighting)";
            Protocol::DialogueReply refused{ talk.mActor, Protocol::DialogueReply::sRefused };
            refused.mResponses.push_back({ "", "#{sActorInCombat}" });
            send(connection, refused, Net::Delivery::Reliable);
            return;
        }
        StoryScope scope(mStories.mEnvironment, *player.mStory, body);
        scope.useLocals(speaker);
        scope.useActor(speaker);
        restockGold(speaker);
        ConversationStep before = beforeStep(player, speaker, body);
        MWBase::DialogueManager& dialogue = *MWBase::Environment::get().getDialogueManager();
        if (player.mTalkingTo)
            dialogue.goodbyeSelected(); // a new conversation ends the one before
        player.mTalkingTo.reset();
        player.mConversationStory = before.mStory;
        player.mConversationSpeakerLocals = before.mSpeakerLocals;
        DialogueCollector said;
        const bool started = dialogue.startDialogue(speaker, &said);
        afterStep(player, body, before);
        player.mTalkingTo = started ? std::optional(refNum) : std::nullopt;
        player.mTalkSince = ++mConversations;
        Log(Debug::Info) << "Network: " << player.mName << " talks to " << speaker.getCellRef().getRefId()
                         << (started ? "" : " (no answer)");
        send(connection,
            dialogueReply(refNum, started ? Protocol::DialogueReply::sStarted : Protocol::DialogueReply::sRefused, said),
            Net::Delivery::Reliable);
    }

    void NetServer::openPickpocket(
        Net::ConnectionId connection, Player& player, const MWWorld::Ptr& body, const MWWorld::Ptr& victim)
    {
        // PickpocketItemModel: each stack is noticed if a roll is within Sneak; all of them if the NPC is down
        Player::Pickpocket pickpocket;
        pickpocket.mVictim = victim.getCellRef().getRefNum();
        pickpocket.mFree = victim.getClass().getCreatureStats(victim).getKnockedDown();
        const float sneak = static_cast<float>(body.getClass().getSkill(body, ESM::Skill::Sneak));
        auto& prng = MWBase::Environment::get().getWorld()->getPrng();
        MWWorld::ContainerStore& store = victim.getClass().getContainerStore(victim);
        store.resolve();
        for (const MWWorld::Ptr& item : store)
            if (pickpocket.mFree || Misc::Rng::roll0to99(prng) <= sneak)
                pickpocket.mSeen.insert(item.getCellRef().getRefId());
        player.mPickpocket = std::move(pickpocket);
        if (player.mTalkingTo)
            MWBase::Environment::get().getDialogueManager()->goodbyeSelected();
        player.mTalkingTo.reset();
        Log(Debug::Info) << "Network: " << player.mName << " pickpockets " << victim.getCellRef().getRefId()
                         << (player.mPickpocket->mFree ? " (down)" : "") << "; notices "
                         << player.mPickpocket->mSeen.size() << " kinds of item";
        sendPickpocket(connection, player, victim);
    }

    void NetServer::sendPickpocket(Net::ConnectionId connection, const Player& player, const MWWorld::Ptr& victim)
    {
        // What it noticed, unequipped and not bound
        Protocol::PickpocketState state;
        state.mActor = toWireRefNum(victim.getCellRef().getRefNum());
        MWWorld::InventoryStore& inventory = victim.getClass().getInventoryStore(victim);
        MWBase::MechanicsManager& mechanics = *MWBase::Environment::get().getMechanicsManager();
        for (const MWWorld::Ptr& item : inventory)
        {
            if (inventory.isEquipped(item) || mechanics.isBoundItem(item)
                || !player.mPickpocket->mSeen.contains(item.getCellRef().getRefId())
                || state.mItems.size() >= Protocol::maxInventoryItems)
                continue;
            state.mItems.push_back(Containers::itemOf(item));
        }
        send(connection, state, Net::Delivery::Reliable);
    }

    void NetServer::pickpocketTake(Net::ConnectionId connection, Player& player, const Protocol::ContainerMove& move)
    {
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        const MWWorld::Ptr victim = MWBase::Environment::get().getWorldModel()->getPtr(player.mPickpocket->mVictim);
        const float reach = MWBase::Environment::get().getWorld()->getMaxActivationDistance() + activationSlack;
        if (!move.mTake || move.mCount <= 0 || body.isEmpty() || victim.isEmpty() || !victim.isInCell()
            || victim.getClass().getCreatureStats(victim).isDead()
            || (victim.getRefData().getPosition().asVec3() - body.getRefData().getPosition().asVec3()).length() > reach)
            return;
        const ESM::RefId record = ESM::RefId::deserializeText(move.mRecord);
        MWWorld::InventoryStore& inventory = victim.getClass().getInventoryStore(victim);
        MWWorld::Ptr item;
        for (const MWWorld::Ptr& each : inventory)
            if (each.getCellRef().getRefId() == record && !inventory.isEquipped(each))
            {
                item = each;
                break;
            }
        if (item.isEmpty() || !player.mPickpocket->mSeen.contains(record))
            return;
        const int count = std::min(move.mCount, item.getCellRef().getCount());
        MWBase::MechanicsManager& mechanics = *MWBase::Environment::get().getMechanicsManager();
        NoticeCapture notices(player.mNotices, player.mChoices);
        // PickpocketItemModel::stealItem: a roll for each take; caught, the window closes and it's a crime
        if (!player.mPickpocket->mFree && MWMechanics::Pickpocket(body, victim).pick(item, count))
        {
            Log(Debug::Info) << "Network: " << player.mName << " is caught pickpocketing "
                             << victim.getCellRef().getRefId() << " (" << record << ")";
            player.mPickpocket.reset();
            send(connection, Protocol::PickpocketState{ toWireRefNum(victim.getCellRef().getRefNum()), 0, {} },
                Net::Delivery::Reliable);
            mechanics.commitCrime(body, victim, MWBase::MechanicsManager::OT_Pickpocket, ESM::RefId(), 0, true);
            return;
        }
        if (!player.mPickpocket->mFree)
            body.getClass().skillUsageSucceeded(body, ESM::Skill::Sneak, ESM::Skill::Sneak_PickPocket);
        MWWorld::ContainerStore& bodyStore = body.getClass().getContainerStore(body);
        const MWWorld::Ptr taken = *bodyStore.add(item, count, false);
        inventory.remove(item, count);
        if (!player.mPickpocket->mFree)
            mechanics.itemTaken(body, taken, victim, count, false); // stolen, unseen
        Log(Debug::Info) << "Network: " << player.mName << " pickpockets " << count << " " << record << " from "
                         << victim.getCellRef().getRefId();
        sendPickpocket(connection, player, victim);
    }

    void NetServer::closePickpocket(Player& player)
    {
        // PickpocketItemModel::onClose: a last roll as it walks away
        const Player::Pickpocket pickpocket = *player.mPickpocket;
        player.mPickpocket.reset();
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        const MWWorld::Ptr victim = MWBase::Environment::get().getWorldModel()->getPtr(pickpocket.mVictim);
        if (pickpocket.mFree || body.isEmpty() || victim.isEmpty() || !victim.isInCell()
            || victim.getClass().getCreatureStats(victim).isDead())
            return;
        NoticeCapture notices(player.mNotices, player.mChoices);
        const bool caught = MWMechanics::Pickpocket(body, victim).finish();
        Log(Debug::Info) << "Network: " << player.mName << " stops pickpocketing " << victim.getCellRef().getRefId()
                         << (caught ? ", caught" : "");
        if (caught)
            MWBase::Environment::get().getMechanicsManager()->commitCrime(
                body, victim, MWBase::MechanicsManager::OT_Pickpocket, ESM::RefId(), 0, true);
    }

    void NetServer::updateSneaking(float dt)
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        MWBase::MechanicsManager& mechanics = *MWBase::Environment::get().getMechanicsManager();
        const MWWorld::Store<ESM::GameSetting>& gmst = world.getStore().get<ESM::GameSetting>();
        static const float useDistance = gmst.find("fSneakUseDist")->mValue.getFloat();
        static const float useDelay = gmst.find("fSneakUseDelay")->mValue.getFloat();
        for (auto& [connection, player] : mPlayers)
        {
            if (!player.mWelcomed)
                continue;
            const MWWorld::Ptr body = mBodies.find(player.mBody);
            if (body.isEmpty() || body.getClass().getCreatureStats(body).isDead() || !mechanics.isSneaking(body))
            {
                player.mSneakSkillTimer = 0.f;
                continue;
            }
            // Someone in sight who didn't notice it, and nobody who did
            std::vector<MWWorld::Ptr> observers;
            mechanics.getActorsInRange(body.getRefData().getPosition().asVec3(),
                std::min(useDistance, static_cast<float>(::Settings::game().mActorsProcessingRange)), observers,
                MWMechanics::getWorldspace(body));
            std::set<MWWorld::Ptr> siding;
            mechanics.getActorsSidingWith(body, siding);
            bool avoidedNotice = false;
            bool detected = false;
            for (const MWWorld::Ptr& observer : observers)
            {
                if (observer == body || world.isRemotePlayer(observer)
                    || observer.getClass().getCreatureStats(observer).isDead() || siding.contains(observer)
                    || !world.getLOS(body, observer))
                    continue;
                if (mechanics.awarenessCheck(body, observer))
                {
                    detected = true;
                    avoidedNotice = false;
                    break;
                }
                avoidedNotice = true;
            }
            player.mSneakSkillTimer = detected ? 0.f : player.mSneakSkillTimer + dt;
            if (avoidedNotice && player.mSneakSkillTimer > useDelay)
            {
                player.mSneakSkillTimer -= useDelay;
                body.getClass().skillUsageSucceeded(body, ESM::Skill::Sneak, ESM::Skill::Sneak_AvoidNotice);
                Log(Debug::Verbose) << "Sneak: " << player.mName << " goes unnoticed; progress "
                                    << body.getClass().getNpcStats(body).getSkill(ESM::Skill::Sneak).getProgress();
            }
        }
    }

    Protocol::ControlState NetServer::controlState(const Player& player) const
    {
        Protocol::ControlState state;
        state.mChargen = player.mStory && player.mStory->inChargen() ? 1 : 0;
        state.mAllowedWindows = player.mChoices.mAllowedWindows;
        for (const auto& [name, enabled] : player.mChoices.mSwitches)
            state.mSwitches.emplace_back(name, enabled ? 1 : 0);
        return state;
    }

    Protocol::PlayerAppearance NetServer::appearanceOf(const Player& player, const MWWorld::Ptr& body) const
    {
        Protocol::PlayerAppearance looks;
        looks.mPlayerId = player.mId;
        if (body.isEmpty())
            return looks;
        const ESM::NPC* record = body.get<ESM::NPC>()->mBase;
        looks.mRace = record->mRace.serializeText();
        looks.mHead = record->mHead.serializeText();
        looks.mHair = record->mHair.serializeText();
        looks.mFemale = record->isMale() ? 0 : 1;
        looks.mName = player.mName;
        if (player.mStory)
            looks.mBirthsign = player.mStory->birthsign().serializeText();
        return looks;
    }

    void NetServer::handleChargenChoice(
        Net::ConnectionId connection, Player& player, const Protocol::ChargenChoice& choice)
    {
        // CharacterCreation's choices, made on the client, applied to the body with stock's build
        using Choice = Protocol::ChargenChoice;
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        if (body.isEmpty() || !player.mStory || !player.mStory->inChargen())
            return;
        if (choice.mKind == Choice::sDone)
        {
            player.mChoices.mMenuOpen = false;
            Log(Debug::Info) << "Chargen: " << player.mName << " closes the menus";
            return;
        }
        if (choice.mKind == Choice::sName)
        {
            requestRename(connection, player, choice.mName);
            return;
        }
        MWWorld::ESMStore& store = MWBase::Environment::get().getWorld()->getStore();
        Story::Chargen& chosen = player.mStory->chargen();
        ESM::NPC record = *body.get<ESM::NPC>()->mBase;
        const auto bodyPart = [&](const std::string& id) {
            const ESM::RefId part = ESM::RefId::deserializeText(id);
            return store.get<ESM::BodyPart>().search(part) != nullptr ? part : ESM::RefId();
        };
        std::string what;
        if (choice.mKind == Choice::sRace)
        {
            const ESM::Race* race = store.get<ESM::Race>().search(ESM::RefId::deserializeText(choice.mRace));
            if (race == nullptr || !(race->mData.mFlags & ESM::Race::Playable))
                return;
            record.mRace = race->mId;
            record.mHead = bodyPart(choice.mHead);
            record.mHair = bodyPart(choice.mHair);
            record.setIsMale(choice.mFemale == 0);
            chosen.mRaceChosen = true;
            what = "race " + race->mId.toDebugString();
        }
        else if (choice.mKind == Choice::sClass)
        {
            const ESM::Class* chosenClass = store.get<ESM::Class>().search(ESM::RefId::deserializeText(choice.mId));
            if (chosenClass == nullptr || !chosenClass->mData.mIsPlayable)
                return;
            record.mClass = chosenClass->mId;
            chosen.mClassChosen = true;
            what = "class " + chosenClass->mId.toDebugString();
        }
        else if (choice.mKind == Choice::sMadeClass)
        {
            // CreateClassDialog's: two different attributes, five major and five minor skills, all different
            ESM::Class made;
            made.blank();
            made.mName = choice.mName;
            made.mDescription = choice.mDescription;
            made.mData.mIsPlayable = true;
            made.mData.mSpecialization = std::clamp(choice.mSpecialization, 0, 2);
            std::set<ESM::RefId> used;
            if (choice.mAttributes.size() != 2 || choice.mMajorSkills.size() != 5 || choice.mMinorSkills.size() != 5
                || choice.mName.empty())
                return;
            for (std::size_t i = 0; i < 2; ++i)
            {
                const ESM::RefId attribute = ESM::RefId::deserializeText(choice.mAttributes[i]);
                if (store.get<ESM::Attribute>().search(attribute) == nullptr || !used.insert(attribute).second)
                    return;
                made.mData.mAttribute[i] = attribute;
            }
            for (std::size_t i = 0; i < 5; ++i)
            {
                const ESM::RefId major = ESM::RefId::deserializeText(choice.mMajorSkills[i]);
                const ESM::RefId minor = ESM::RefId::deserializeText(choice.mMinorSkills[i]);
                if (store.get<ESM::Skill>().search(major) == nullptr || store.get<ESM::Skill>().search(minor) == nullptr
                    || !used.insert(major).second || !used.insert(minor).second)
                    return;
                made.mData.mMajorSkills[i] = major;
                made.mData.mMinorSkills[i] = minor;
            }
            CreatedRecords recordsMade;
            recordsMade.begin();
            const ESM::Class* inserted = store.insert(made);
            publishCreated(recordsMade);
            record.mClass = inserted->mId;
            chosen.mClassChosen = true;
            what = "a class made, " + choice.mName;
        }
        else if (choice.mKind == Choice::sBirthsign)
        {
            const ESM::BirthSign* sign = store.get<ESM::BirthSign>().search(ESM::RefId::deserializeText(choice.mId));
            if (sign == nullptr)
                return;
            player.mStory->birthsign() = sign->mId;
            what = "birthsign " + sign->mId.toDebugString();
        }
        else
            return;
        store.overrideRecord(record); // the body's own record, in place
        static_cast<MWMechanics::MechanicsManager&>(*MWBase::Environment::get().getMechanicsManager())
            .buildCharacter(body, player.mStory->birthsign(), chosen.mRaceChosen, chosen.mClassChosen);
        Log(Debug::Info) << "Chargen: " << player.mName << " chooses " << what;
        // Everyone sees its new looks
        const Protocol::PlayerAppearance looks = appearanceOf(player, body);
        for (const auto& [otherConnection, other] : mPlayers)
            if (other.mWelcomed)
                send(otherConnection, looks, Net::Delivery::Reliable);
    }

    void NetServer::handleDialogue(Net::ConnectionId connection, Player& player, const Protocol::DialogueAction& action)
    {
        if (!player.mTalkingTo || !player.mStory)
            return;
        const ESM::RefNum refNum = *player.mTalkingTo;
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        // More reach than to start: the speaker may step about
        const MWWorld::Ptr speaker = speakerFor(player, refNum, 2.f);
        NoticeCapture notices(player.mNotices, player.mChoices);
        StoryScope scope(mStories.mEnvironment, *player.mStory, body);
        if (!speaker.isEmpty())
        {
            scope.useLocals(speaker);
            scope.useActor(speaker);
        }
        MWBase::DialogueManager& dialogue = *MWBase::Environment::get().getDialogueManager();
        DialogueCollector said;
        if (speaker.isEmpty() || action.mKind == Protocol::DialogueAction::sGoodbye)
        {
            dialogue.goodbyeSelected();
            player.mTalkingTo.reset();
            send(connection, dialogueReply(refNum, Protocol::DialogueReply::sEnded, said), Net::Delivery::Reliable);
            if (player.mArrestedBy == refNum || player.mJailDays > 0)
                endArrest(connection, player);
            return;
        }
        ConversationStep before = beforeStep(player, speaker, body);
        if (action.mKind == Protocol::DialogueAction::sService)
        {
            if (dialogue.isInChoice() || dialogue.isGoodbye())
                return;
            openService(connection, player, speaker,
                static_cast<MWBase::DialogueManager::ServiceType>(action.mChoice), said);
        }
        else if (action.mKind == Protocol::DialogueAction::sPersuade)
        {
            if (dialogue.isInChoice() || dialogue.isGoodbye() || !speaker.getClass().isNpc() || action.mChoice < 0
                || action.mChoice > MWBase::MechanicsManager::PT_Bribe1000)
                return;
            // A bribe the window wouldn't offer: not enough gold
            static constexpr int bribes[] = { 0, 0, 0, 10, 100, 1000 };
            if (body.getClass().getContainerStore(body).count(MWWorld::ContainerStore::sGoldId) < bribes[action.mChoice])
                return;
            dialogue.persuade(action.mChoice, &said);
            const MWMechanics::NpcStats& stats = speaker.getClass().getNpcStats(speaker);
            Log(Debug::Info) << "Network: " << player.mName << " persuades " << speaker.getCellRef().getRefId() << " ("
                             << action.mChoice << "); its disposition "
                             << MWBase::Environment::get().getMechanicsManager()->getDerivedDisposition(speaker)
                             << ", Fight " << stats.getAiSetting(MWMechanics::AiSetting::Fight).getBase();
        }
        else if (action.mKind == Protocol::DialogueAction::sTopic)
        {
            // Only topics available here; the window asks by the listed name
            const std::list<std::string> topics = dialogue.getAvailableTopics();
            const auto topic = std::find_if(topics.begin(), topics.end(),
                [&](const std::string& name) { return Misc::StringUtils::ciEqual(name, action.mTopic); });
            if (topic == topics.end() || dialogue.isInChoice() || dialogue.isGoodbye())
                return;
            Log(Debug::Info) << "Network: " << player.mName << " asks " << speaker.getCellRef().getRefId() << " about "
                             << *topic;
            dialogue.keywordSelected(*topic, &said);
        }
        else
        {
            const auto& choices = dialogue.getChoices();
            if (std::none_of(choices.begin(), choices.end(), [&](const auto& choice) { return choice.second == action.mChoice; }))
                return;
            Log(Debug::Info) << "Network: " << player.mName << " answers " << speaker.getCellRef().getRefId() << " ("
                             << action.mChoice << ")";
            dialogue.questionAnswered(action.mChoice, &said);
        }
        afterStep(player, body, before);
        send(connection, dialogueReply(refNum, Protocol::DialogueReply::sContinued, said), Net::Delivery::Reliable);
    }

    namespace
    {
        // Follow and escort packages targeting the body
        std::size_t followingCount(const MWWorld::Ptr& actor, const MWWorld::Ptr& body)
        {
            if (actor.isEmpty() || body.isEmpty() || !actor.getClass().isActor())
                return 0;
            std::size_t count = 0;
            for (const auto& package : actor.getClass().getCreatureStats(actor).getAiSequence())
            {
                const MWMechanics::AiPackageTypeId type = package->getTypeId();
                if ((type == MWMechanics::AiPackageTypeId::Follow || type == MWMechanics::AiPackageTypeId::Escort)
                    && package->targetIs(body))
                    ++count;
            }
            return count;
        }

        // Puts back the actor's AI packages from the content
        void restoreContentAi(const MWWorld::Ptr& actor)
        {
            MWMechanics::AiSequence& ai = actor.getClass().getCreatureStats(actor).getAiSequence();
            ai.clear();
            if (actor.getType() == ESM::NPC::sRecordId)
                ai.fill(actor.get<ESM::NPC>()->mBase->mAiPackage);
            else if (actor.getType() == ESM::Creature::sRecordId)
                ai.fill(actor.get<ESM::Creature>()->mBase->mAiPackage);
        }
    }

    NetServer::ConversationStep NetServer::beforeStep(
        const Player& player, const MWWorld::Ptr& speaker, const MWWorld::Ptr& body) const
    {
        ConversationStep step;
        step.mStory = player.mStory->snapshot();
        if (!speaker.isEmpty())
        {
            step.mSpeaker = speaker.getCellRef().getRefNum();
            if (!speaker.getClass().getScript(speaker).empty())
                step.mSpeakerLocals = speaker.getRefData().getLocals(); // the character's copy, in place
        }
        const auto note = [&](const MWWorld::Ptr& actor) {
            if (actor.mRef->isDeleted() || actor.getClass().getCreatureStats(actor).isDead())
                return true;
            step.mActors[actor.getCellRef().getRefNum()] = ConversationStep::Actor{ followingCount(actor, body),
                actor.getCell()->getCell()->getId(), actor.getRefData().getPosition() };
            return true;
        };
        for (MWWorld::CellStore* cell : MWBase::Environment::get().getWorldScene()->getActiveCells())
        {
            cell->forEachType<ESM::NPC>(note);
            cell->forEachType<ESM::Creature>(note);
        }
        return step;
    }

    void NetServer::afterStep(const Player& player, const MWWorld::Ptr& body, ConversationStep& before)
    {
        std::vector<MWWorld::Ptr> started;
        const auto check = [&](const MWWorld::Ptr& actor) {
            const auto was = before.mActors.find(actor.getCellRef().getRefNum());
            if (was != before.mActors.end() && followingCount(actor, body) > was->second.mFollowing)
                started.push_back(actor);
            return true;
        };
        for (MWWorld::CellStore* cell : MWBase::Environment::get().getWorldScene()->getActiveCells())
        {
            cell->forEachType<ESM::NPC>(check);
            cell->forEachType<ESM::Creature>(check);
        }
        if (started.empty())
            return;
        // In a conversation, undo the escort offer too, as if the character never asked
        const bool inConversation = player.mConversationStory && (player.mTalkingTo || before.mSpeaker.isSet());
        const Story::Undo undo
            = player.mStory->changesSince(inConversation ? *player.mConversationStory : before.mStory);
        for (const MWWorld::Ptr& actor : started)
        {
            const ESM::RefNum follower = actor.getCellRef().getRefNum();
            if (std::any_of(mEscorts.begin(), mEscorts.end(), [&](const Escort& escort) {
                    return escort.mFollower == follower && escort.mCharacter == player.mName && !escort.mReturning;
                }))
                continue; // the escort under way goes on
            const ConversationStep::Actor& was = before.mActors.at(follower);
            Escort escort;
            escort.mCharacter = player.mName;
            escort.mBody = body.getCellRef().getRefNum();
            escort.mFollower = follower;
            escort.mHomeCell = was.mCell;
            escort.mHome = was.mPosition;
            escort.mUndo = undo;
            if (follower == before.mSpeaker)
                escort.mFollowerLocals
                    = inConversation ? player.mConversationSpeakerLocals : before.mSpeakerLocals;
            else if (const auto copy = player.mStory->objectLocals().find(follower);
                     copy != player.mStory->objectLocals().end())
                escort.mFollowerLocals = copy->second.mLocals;
            Log(Debug::Info) << "Story: " << actor.getCellRef().getRefId() << " follows " << player.mName << " ("
                             << undo.mQuests.size() << " quests, " << undo.mGlobals.size()
                             << " globals changed by " << (inConversation ? "that conversation)" : "that step)");
            mEscorts.push_back(std::move(escort));
        }
    }

    void NetServer::releaseEscorts(Player& player)
    {
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        for (auto it = mEscorts.begin(); it != mEscorts.end();)
        {
            if (it->mCharacter != player.mName || it->mReturning)
            {
                ++it;
                continue;
            }
            const MWWorld::Ptr follower = worldModel.getPtr(it->mFollower);
            const MWWorld::Ptr body = worldModel.getPtr(it->mBody);
            if (follower.isEmpty() || followingCount(follower, body) == 0)
            {
                it = mEscorts.erase(it); // arrived or released: nothing to reset
                continue;
            }
            // Undo the starting step's journal, globals and follower locals; it has to ask again
            if (player.mStory)
            {
                player.mStory->undo(it->mUndo);
                if (it->mFollowerLocals)
                {
                    const auto copy = player.mStory->objectLocals().find(it->mFollower);
                    if (copy != player.mStory->objectLocals().end())
                        copy->second.mLocals = *it->mFollowerLocals;
                }
            }
            restoreContentAi(follower);
            // Walk home if another player sees it, else teleport
            bool watched = false;
            for (const auto& [connection, other] : mPlayers)
            {
                const MWWorld::Ptr otherBody = mBodies.find(other.mBody);
                if (other.mName != player.mName && other.mWelcomed && !otherBody.isEmpty()
                    && inView(*follower.getCell(), otherBody, mBodies.gridCenter(other.mBody)))
                    watched = true;
            }
            Log(Debug::Info) << "Story: " << follower.getCellRef().getRefId() << " no longer follows " << player.mName
                             << "; the escort is undone for them, and it goes home "
                             << (watched ? "on foot" : "at once");
            it->mCharacter.clear();
            sendHome(*it, follower, !watched);
            if (it->mReturning)
                ++it;
            else
                it = mEscorts.erase(it);
        }
    }

    void NetServer::sendHome(Escort& escort, const MWWorld::Ptr& follower, bool instantly)
    {
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        MWWorld::CellStore& home = worldModel.getCell(escort.mHomeCell);
        const bool sameSpace = follower.getCell()->getCell()->getWorldSpace() == home.getCell()->getWorldSpace();
        if (!instantly && sameSpace)
        {
            follower.getClass().getCreatureStats(follower).getAiSequence().stack(
                MWMechanics::AiTravel(escort.mHome.pos[0], escort.mHome.pos[1], escort.mHome.pos[2], false), follower);
            escort.mReturning = true;
            escort.mLastPosition = follower.getRefData().getPosition().asVec3();
            escort.mStillSeconds = 0;
            return;
        }
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        const MWWorld::Ptr moved = world.moveObject(follower, &home, escort.mHome.asVec3());
        world.rotateObject(moved, escort.mHome.asRotationVec3(), MWBase::RotationFlag_none);
        restoreContentAi(moved);
        escort.mReturning = false;
    }

    void NetServer::updateReturns()
    {
        // Twice a second. Stuck, unloaded or unseen: home at once
        if (++mTicksSinceReturns < 15)
            return;
        mTicksSinceReturns = 0;
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        MWWorld::Scene& scene = *MWBase::Environment::get().getWorldScene();
        for (auto it = mEscorts.begin(); it != mEscorts.end();)
        {
            if (!it->mReturning)
            {
                // Logged when it changes; followers help their character as in vanilla
                const MWWorld::Ptr follower = worldModel.getPtr(it->mFollower);
                MWWorld::Ptr target;
                if (!follower.isEmpty())
                    follower.getClass().getCreatureStats(follower).getAiSequence().getCombatTarget(target);
                const ESM::RefNum fighting = target.isEmpty() ? ESM::RefNum() : target.getCellRef().getRefNum();
                if (fighting != it->mFighting)
                {
                    it->mFighting = fighting;
                    if (!target.isEmpty())
                        Log(Debug::Info) << "Story: " << follower.getCellRef().getRefId() << ", following "
                                         << it->mCharacter << ", fights " << target.getCellRef().getRefId();
                }
                ++it;
                continue;
            }
            const MWWorld::Ptr follower = worldModel.getPtr(it->mFollower);
            if (follower.isEmpty() || follower.mRef->isDeleted() || follower.getClass().getCreatureStats(follower).isDead())
            {
                it = mEscorts.erase(it);
                continue;
            }
            const osg::Vec3f at = follower.getRefData().getPosition().asVec3();
            if ((at - it->mHome.asVec3()).length() < 96.f)
            {
                restoreContentAi(follower);
                Log(Debug::Info) << "Story: " << follower.getCellRef().getRefId() << " walked home";
                it = mEscorts.erase(it);
                continue;
            }
            it->mStillSeconds = (at - it->mLastPosition).length() < 16.f ? it->mStillSeconds + 0.5f : 0.f;
            it->mLastPosition = at;
            bool watched = false;
            for (const auto& [connection, other] : mPlayers)
            {
                const MWWorld::Ptr body = mBodies.find(other.mBody);
                if (other.mWelcomed && !body.isEmpty() && inView(*follower.getCell(), body, mBodies.gridCenter(other.mBody)))
                    watched = true;
            }
            if (it->mStillSeconds >= 5.f || !scene.isCellActive(*follower.getCell()) || !watched)
            {
                Log(Debug::Info) << "Story: " << follower.getCellRef().getRefId() << " goes home at once ("
                                 << (it->mStillSeconds >= 5.f ? "stuck" : !watched ? "unseen" : "out of the loaded cells")
                                 << ")";
                sendHome(*it, follower, true);
                it = mEscorts.erase(it);
                continue;
            }
            ++it;
        }
    }

    void NetServer::handleSelectMagic(Player& player, const Protocol::SelectMagic& select)
    {
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        if (body.isEmpty())
            return;
        MWMechanics::CreatureStats& stats = body.getClass().getCreatureStats(body);
        MWWorld::InventoryStore& inventory = body.getClass().getInventoryStore(body);
        if (!select.mSpell.empty())
        {
            // Only a spell the character has.
            const ESM::RefId spell = ESM::RefId::deserializeText(select.mSpell);
            if (!stats.getSpells().hasSpell(spell))
            {
                Log(Debug::Info) << "Network: " << player.mName << " does not know " << spell;
                return;
            }
            stats.getSpells().setSelectedSpell(spell);
            inventory.setSelectedEnchantItem(inventory.end());
            Log(Debug::Info) << "Network: " << player.mName << " readies " << spell;
            return;
        }
        const ESM::RefId record = ESM::RefId::deserializeText(select.mItem);
        for (MWWorld::ContainerStoreIterator it = inventory.begin(); it != inventory.end(); ++it)
        {
            if (it->getCellRef().getRefId() == record && !it->getClass().getEnchantment(*it).empty())
            {
                inventory.setSelectedEnchantItem(it);
                stats.getSpells().setSelectedSpell(ESM::RefId());
                Log(Debug::Info) << "Network: " << player.mName << " readies " << record;
                return;
            }
        }
    }

    void NetServer::handleUse(Net::ConnectionId connection, Player& player, const Protocol::UseItem& use)
    {
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        if (body.isEmpty())
            return;
        const ESM::RefId id = ESM::RefId::deserializeText(use.mRecord);
        MWWorld::ContainerStore& store = body.getClass().getContainerStore(body);
        for (MWWorld::ContainerStoreIterator it = store.begin(); it != store.end(); ++it)
        {
            if (it->getCellRef().getRefId() != id)
                continue;
            Log(Debug::Info) << "Network: " << player.mName << " uses " << id;
            // Apparatus, repair tools and filled soul gems open a window on the client, as their use actions do
            // for the local player: not while fighting
            const ESM::RefId& soul = it->getCellRef().getSoul();
            const bool soulGem = it->getType() == ESM::Miscellaneous::sRecordId && !soul.empty()
                && MWBase::Environment::get().getESMStore()->get<ESM::Creature>().search(soul) != nullptr;
            if (it->getType() == ESM::Apparatus::sRecordId || it->getType() == ESM::Repair::sRecordId || soulGem)
            {
                if (!foesOf(body).empty())
                {
                    player.mNotices.emplace_back(it->getType() == ESM::Apparatus::sRecordId ? "#{sInventoryMessage3}"
                            : soulGem                                                     ? "#{sInventoryMessage5}"
                                                                                          : "#{sInventoryMessage2}");
                    return;
                }
                Protocol::ServiceOpen open;
                open.mService = static_cast<std::uint8_t>(it->getType() == ESM::Apparatus::sRecordId ? MWGui::sAlchemy
                        : soulGem                                                                  ? MWGui::sSoulGem
                                                                                                   : MWGui::sSelfRepair);
                open.mGoods.push_back(Containers::itemOf(*it));
                send(connection, open, Net::Delivery::Reliable);
                return;
            }
            // The engine's use action on the body; the inventory sync shows the result
            MWBase::Environment::get().getLuaManager()->useItem(*it, body, false);
            return;
        }
    }

    void NetServer::handleUnequip(Player& player, const Protocol::Unequip& unequip)
    {
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        if (body.isEmpty() || unequip.mSlot >= MWWorld::InventoryStore::Slots)
            return;
        body.getClass().getInventoryStore(body).unequipSlot(unequip.mSlot);
    }

    void NetServer::handleDrop(Net::ConnectionId connection, Player& player, const Protocol::Drop& drop)
    {
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        if (body.isEmpty())
            return;
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        const ESM::RefId id = ESM::RefId::deserializeText(drop.mRecord);
        MWWorld::ContainerStore& store = body.getClass().getContainerStore(body);
        if (store.count(id) < drop.mCount)
            return; // the client dropped something the server's copy does not have

        // Where the client put it if in reach and in a loaded cell, else at the body's feet
        const osg::Vec3f bodyPosition = body.getRefData().getPosition().asVec3();
        osg::Vec3f position(drop.mPosition.mX, drop.mPosition.mY, drop.mPosition.mZ);
        MWWorld::CellStore* cell = body.getCell();
        if ((position - bodyPosition).length() > dropReach)
            position = bodyPosition;
        else if (cell->isExterior())
        {
            MWWorld::CellStore& at = MWBase::Environment::get().getWorldModel()->getExterior(
                ESM::positionToExteriorCellLocation(position.x(), position.y(), cell->getCell()->getWorldSpace()));
            if (MWBase::Environment::get().getWorldScene()->isCellActive(at))
                cell = &at;
            else
                position = bodyPosition;
        }

        ESM::Position placement;
        placement.pos[0] = position.x();
        placement.pos[1] = position.y();
        placement.pos[2] = position.z();
        placement.rot[0] = 0;
        placement.rot[1] = 0;
        placement.rot[2] = drop.mYaw;
        // The stack the client dropped: the one in the state it saw, an unequipped one of alike stacks
        const ESM::RefId soul = drop.mSoul.empty() ? ESM::RefId() : ESM::RefId::deserializeText(drop.mSoul);
        MWWorld::InventoryStore* inventory
            = body.getClass().hasInventoryStore(body) ? &body.getClass().getInventoryStore(body) : nullptr;
        MWWorld::Ptr stack;
        float best = std::numeric_limits<float>::max();
        for (const MWWorld::Ptr& item : store)
        {
            const MWWorld::CellRef& itemRef = item.getCellRef();
            if (itemRef.getRefId() != id || itemRef.getCount() < drop.mCount)
                continue;
            float unlike = std::abs(static_cast<float>(itemRef.getCharge()) - static_cast<float>(drop.mCharge))
                + std::abs(itemRef.getEnchantmentCharge() - drop.mEnchantCharge);
            if (itemRef.getSoul() != soul)
                unlike += 1e9f;
            if (inventory != nullptr && inventory->isEquipped(item))
                unlike += 0.5f;
            if (unlike < best)
            {
                best = unlike;
                stack = item;
            }
        }

        MWWorld::ManualRef ref(world.getStore(), id, drop.mCount);
        const MWWorld::Ptr placed = world.placeObject(ref.getPtr(), cell, placement);
        player.mTouchedCells.insert(placed.getCell());
        placed.getCellRef().setOwner(ESM::RefId());
        if (stack.isEmpty())
            store.remove(id, drop.mCount);
        else
        {
            // Its condition, charge and soul go with it, and its script's state as the dropper's world has it
            const MWWorld::CellRef& from = stack.getCellRef();
            placed.getCellRef().setCharge(from.getCharge());
            placed.getCellRef().setEnchantmentCharge(from.getEnchantmentCharge());
            placed.getCellRef().setSoul(from.getSoul());
            const ESM::RefId& script = stack.getClass().getScript(stack);
            if (!script.empty())
            {
                std::optional<MWScript::Locals> locals;
                if (player.mStory)
                    if (const auto own = player.mStory->objectLocals().find(from.getRefNum());
                        own != player.mStory->objectLocals().end() && own->second.mScript == script)
                        locals = own->second.mLocals;
                placed.getRefData().getLocals() = locals ? *locals : stack.getRefData().getLocals();
            }
            store.remove(stack, drop.mCount);
        }
        Log(Debug::Info) << "Network: " << player.mName << " drops " << drop.mCount << " " << id;

        Protocol::ObjectPlaced message = placedMessage(placed);
        for (auto& [otherConnection, other] : mPlayers)
        {
            if (!other.mWelcomed)
                continue;
            other.mKnownSpawns.insert(refKey(placed.getCellRef().getRefNum()));
            message.mYours = otherConnection == connection ? 1 : 0;
            message.mLocalObject = otherConnection == connection ? drop.mLocalObject : Protocol::RefNum{};
            send(otherConnection, message, Net::Delivery::Reliable);
        }
    }

    void NetServer::reject(Net::ConnectionId connection, const std::string& reason)
    {
        Log(Debug::Warning) << "Network: rejected connection " << connection << ": " << reason;
        mEndpoint->send(connection, Protocol::encode(Protocol::ServerMessage(Protocol::Reject{ reason })),
            Net::Delivery::Reliable);
        mEndpoint->close(connection, reason);
        disconnect(connection, reason);
    }

    void NetServer::disconnect(Net::ConnectionId connection, const std::string& reason)
    {
        const auto found = mPlayers.find(connection);
        if (found == mPlayers.end())
            return;
        const Player player = found->second;
        mPlayers.erase(found);
        if (!player.mJoined)
            return;
        if (!player.mWelcomed || mSettings.mLingerSeconds <= 0)
        {
            leaveWorld(player, reason);
            return;
        }
        // The body lingers so leaving isn't an escape
        if (const MWWorld::Ptr body = mBodies.find(player.mBody); !body.isEmpty())
        {
            MWMechanics::Movement& movement = body.getClass().getMovementSettings(body);
            movement.mPosition[0] = movement.mPosition[1] = movement.mPosition[2] = 0;
            body.getClass().getCreatureStats(body).setAttackingOrSpell(false);
        }
        mLingering[Misc::StringUtils::lowerCase(player.mName)] = Lingering{ player, std::chrono::steady_clock::now() };
        Log(Debug::Info) << "Network: " << player.mName << " disconnected (" << reason << "); the body stays "
                         << mSettings.mLingerSeconds << " s";
    }

    void NetServer::leaveWorld(const Player& player, const std::string& reason)
    {
        Player saving = player;
        releaseEscorts(saving); // undo escorts still under way
        if (player.mStory && player.mWelcomed)
            logStory(player);
        // Saved in savegame form; a load queued after this commit sees it
        try
        {
            if (std::optional<Storage::Write> write = saveIfChanged(saving))
                commitWithWorld({ std::move(*write) });
        }
        catch (const std::exception& e)
        {
            Log(Debug::Error) << "Storage: cannot save " << player.mName << ": " << e.what();
        }
        if (const MWWorld::Ptr body = mBodies.find(player.mBody); !body.isEmpty())
            forgetCrimes(body.getCellRef().getRefNum());
        mBodies.remove(player.mBody);
        if (!player.mWelcomed)
            return;
        for (const auto& [otherConnection, other] : mPlayers)
        {
            if (other.mWelcomed)
                send(otherConnection, Protocol::PlayerLeft{ player.mId }, Net::Delivery::Reliable);
        }
        Log(Debug::Info) << "Network: " << player.mName << " left (" << reason << ")";
    }

    void NetServer::runStories()
    {
        updateReturns();
        const auto run = [&](Player& player) {
            if (!player.mStory || !player.mWelcomed)
                return;
            const MWWorld::Ptr body = mBodies.find(player.mBody);
            if (body.isEmpty())
                return;
            try
            {
                NoticeCapture notices(player.mNotices, player.mChoices);
                StoryScope scope(mStories.mEnvironment, *player.mStory, body);
                player.mStory->scripts().run();
            }
            catch (const std::exception& e)
            {
                Log(Debug::Error) << "Story: " << player.mName << "'s scripts: " << e.what();
            }
        };
        for (auto& [connection, player] : mPlayers)
            run(player);
        for (auto& [key, lingering] : mLingering)
            run(lingering.mPlayer);
    }

    bool NetServer::runsOnceForAll(const ESM::RefId& script)
    {
        const auto [found, added] = mRunsOnceForAll.try_emplace(script, false);
        if (added)
            if (const Interpreter::Program* program
                = MWBase::Environment::get().getScriptManager()->getProgram(script))
                found->second = OMWServer::runsOnceForAll(*program);
        return found->second;
    }

    void NetServer::runLocalScripts()
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        MWBase::ScriptManager& scripts = *MWBase::Environment::get().getScriptManager();

        // Gathered first: a script can add or remove others while it runs.
        std::vector<std::pair<ESM::RefId, ESM::RefNum>> objects;
        MWWorld::LocalScripts& localScripts = world.getLocalScripts();
        localScripts.startIteration();
        std::pair<ESM::RefId, MWWorld::Ptr> script;
        while (localScripts.getNext(script))
        {
            const ESM::RefNum refNum = script.second.getCellRef().getRefNum();
            if (refNum.isSet())
                objects.emplace_back(script.first, refNum);
        }

        // What each character runs, in object order, each in one scope a tick; the activators go first
        struct Run
        {
            ESM::RefId mScript;
            ESM::RefNum mRefNum;
            bool mDied = false;
            bool mMurdered = false;
            std::string mKiller;
        };
        std::vector<Run> runs;
        std::vector<std::pair<Player*, std::vector<std::size_t>>> perCharacter;
        std::set<Player*> activators;

        std::vector<Player*> characters;
        for (const auto& [scriptId, refNum] : objects)
        {
            const MWWorld::Ptr object = worldModel.getPtr(refNum);
            if (object.isEmpty() || object.getCell() == nullptr)
                continue;
            // A carried item goes with its holder (a story's copy of an actor carries its own)
            ESM::RefNum placedAs = refNum;
            if (object.getContainerStore() != nullptr)
                if (const MWWorld::Ptr& holder = object.getContainerStore()->getPtr(); !holder.isEmpty())
                    placedAs = holder.getCellRef().getRefNum();
            // Characters in view, the activator first
            characters.clear();
            const auto activation = mActivations.find(refKey(refNum));
            for (auto& [connection, player] : mPlayers)
            {
                if (!player.mWelcomed || !player.mStory)
                    continue;
                const MWWorld::Ptr body = mBodies.find(player.mBody);
                if (body.isEmpty() || !inView(*object.getCell(), body, mBodies.gridCenter(player.mBody)))
                    continue;
                // Skip what another character's story placed (disabled objects' scripts still run, as vanilla)
                if (!placedAs.hasContentFile() && mPhaseBaseline.contains(refKey(placedAs))
                    && !player.mStory->phase().contains(placedAs))
                    continue;
                // Copied by this character's story: run on its copy
                if (player.mStory->copies().contains(placedAs))
                    continue;
                if (activation != mActivations.end() && activation->second.first == player.mId)
                    characters.insert(characters.begin(), &player);
                else
                    characters.push_back(&player);
            }
            if (characters.empty())
                continue; // nobody's: it waits, as in an inactive cell

            // The same for everyone: one run on the world's locals, the player being the nearest character.
            // A story's own copy of them stays its own, unless it is no different.
            if (runsOnceForAll(scriptId))
            {
                const ESM::Script* record = world.getStore().get<ESM::Script>().search(scriptId);
                if (record != nullptr)
                    object.getRefData().setLocals(*record);
                const MWScript::Locals& worldLocals = object.getRefData().getLocals();
                const osg::Vec3f position = object.getRefData().getPosition().asVec3();
                MWWorld::Ptr nearest;
                float nearestDistance = 0;
                std::erase_if(characters, [&](Player* player) {
                    std::map<ESM::RefNum, Story::ObjectLocals>& copies = player->mStory->objectLocals();
                    if (const auto copy = copies.find(refNum); copy != copies.end() && copy->second.mScript == scriptId)
                    {
                        const MWScript::Locals& own = copy->second.mLocals;
                        if (own.mShorts != worldLocals.mShorts || own.mLongs != worldLocals.mLongs
                            || own.mFloats != worldLocals.mFloats)
                            return false;
                        copies.erase(copy);
                    }
                    const MWWorld::Ptr body = mBodies.find(player->mBody);
                    const float distance = (body.getRefData().getPosition().asVec3() - position).length2();
                    if (nearest.isEmpty() || distance < nearestDistance)
                    {
                        nearest = body;
                        nearestDistance = distance;
                    }
                    return true;
                });
                if (!nearest.isEmpty())
                {
                    try
                    {
                        MWMechanics::RemotePlayerScope player(nearest);
                        MWScript::InterpreterContext context(&object.getRefData().getLocals(), object);
                        scripts.run(scriptId, context);
                    }
                    catch (const std::exception& e)
                    {
                        Log(Debug::Error) << "Story: shared run of " << scriptId << " on "
                                          << object.getCellRef().getRefId() << ": " << e.what();
                    }
                }
                if (characters.empty())
                    continue;
            }

            // Every run sees a death; a player's kill only the killer's, so one story can't move another
            Run& run = runs.emplace_back(Run{ scriptId, refNum });
            if (object.getClass().isActor())
            {
                const MWMechanics::CreatureStats& stats = object.getClass().getCreatureStats(object);
                run.mDied = stats.hasDied();
                run.mMurdered = stats.hasBeenMurdered();
                if (run.mDied || run.mMurdered)
                    run.mKiller = characterWithBody(stats.getKiller());
            }
            for (Player* player : characters)
            {
                auto own = std::find_if(perCharacter.begin(), perCharacter.end(),
                    [&](const auto& entry) { return entry.first == player; });
                if (own == perCharacter.end())
                    own = perCharacter.insert(perCharacter.end(), { player, {} });
                own->second.push_back(runs.size() - 1);
            }
            if (activation != mActivations.end() && characters.front()->mId == activation->second.first)
                activators.insert(characters.front());
        }
        std::stable_partition(perCharacter.begin(), perCharacter.end(),
            [&](const auto& entry) { return activators.contains(entry.first); });

        for (auto& [player, indices] : perCharacter)
        {
            const MWWorld::Ptr body = mBodies.find(player->mBody);
            if (body.isEmpty())
                continue;
            NoticeCapture notices(player->mNotices, player->mChoices);
            StoryScope scope(mStories.mEnvironment, *player->mStory, body);
            for (const std::size_t index : indices)
            {
                const Run& run = runs[index];
                const ESM::RefNum& refNum = run.mRefNum;
                const MWWorld::Ptr current = worldModel.getPtr(refNum); // a run before may have moved it
                if (current.isEmpty() || current.getClass().getScript(current) != run.mScript)
                    continue;
                // In character creation, the people who see it through are its own: they walk, talk and unlock
                // doors for this character alone (vanilla's chargen actors run CharGen scripts)
                if (player->mStory->inChargen() && refNum.hasContentFile() && current.getClass().isActor()
                    && Misc::StringUtils::ciStartsWith(run.mScript.getRefIdString(), "chargen"))
                {
                    const MWWorld::Ptr copy = scope.own(current);
                    if (copy != current)
                        Log(Debug::Info) << "Chargen: " << player->mName << " has its own "
                                         << current.getCellRef().getRefId();
                    continue;
                }
                if (current.getClass().isActor() && (run.mKiller.empty() || run.mKiller == player->mName))
                {
                    MWMechanics::CreatureStats& stats = current.getClass().getCreatureStats(current);
                    if (run.mDied)
                        stats.notifyDied();
                    if (run.mMurdered)
                        stats.notifyMurder();
                }
                // Only the activator sees OnActivate; each run keeps its own hold-back decision
                std::map<ESM::RefNum, unsigned int>& activationStates = player->mStory->activationStates();
                const unsigned int worldActivation = current.getRefData().getActivationState();
                const auto ownActivation = activationStates.find(refNum);
                current.getRefData().setActivationState(ownActivation != activationStates.end()
                        ? ownActivation->second
                        : MWWorld::RefData::withoutPendingActivation(worldActivation));
                try
                {
                    scope.useLocals(current);
                    scope.useActor(current);
                    MWScript::InterpreterContext context(&current.getRefData().getLocals(), current);
                    scripts.run(run.mScript, context);
                }
                catch (const std::exception& e)
                {
                    Log(Debug::Error) << "Story: " << player->mName << "'s run of " << run.mScript << " on "
                                      << current.getCellRef().getRefId() << ": " << e.what();
                }
                if (const MWWorld::Ptr after = worldModel.getPtr(refNum); !after.isEmpty())
                {
                    activationStates[refNum] = after.getRefData().getActivationState();
                    after.getRefData().setActivationState(worldActivation);
                }
            }
        }
        reconcilePhases();
        for (auto it = mActivations.begin(); it != mActivations.end();)
        {
            if (--it->second.second <= 0)
                it = mActivations.erase(it);
            else
                ++it;
        }
    }

    void NetServer::reconcilePhases()
    {
        // Phases of the characters in the world count
        std::vector<const Story*> stories;
        for (const auto& [connection, player] : mPlayers)
            if (player.mStory && player.mWelcomed)
                stories.push_back(player.mStory.get());
        for (const auto& [key, lingering] : mLingering)
            if (lingering.mPlayer.mStory)
                stories.push_back(lingering.mPlayer.mStory.get());

        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        MWBase::World& world = *MWBase::Environment::get().getWorld();

        // Note each story-touched object's original state the first time
        for (const Story* story : stories)
        {
            for (const auto& [refNum, enabled] : story->phase())
            {
                const std::uint64_t key = refKey(refNum);
                if (mPhaseBaseline.contains(key))
                    continue;
                const MWWorld::Ptr object = worldModel.getPtr(refNum);
                // Story-placed objects exist only for those whose phase has them
                if (!object.isEmpty() && object.isInCell())
                    mPhaseBaseline.emplace(
                        key, std::make_pair(refNum, refNum.hasContentFile() && object.getRefData().isEnabled()));
            }
        }
        std::size_t changed = 0;
        // In the world if a present character sees it (its phase or the original); nobody: original
        for (const auto& [key, entry] : mPhaseBaseline)
        {
            bool enabled = stories.empty() ? entry.second : false;
            for (const Story* story : stories)
            {
                const auto found = story->phase().find(entry.first);
                if (found == story->phase().end() ? entry.second : found->second)
                {
                    enabled = true;
                    break;
                }
            }
            const MWWorld::Ptr object = worldModel.getPtr(entry.first);
            if (object.isEmpty() || !object.isInCell() || object.mRef->isDeleted()
                || object.getRefData().isEnabled() == enabled)
                continue;
            if (enabled)
                world.enable(object);
            else
                world.disable(object);
            ++changed;
        }
        if (changed > 0)
            Log(Debug::Info) << "Phases: " << changed << " objects enabled or disabled in the world for the "
                             << stories.size() << " characters in it";

        // A body and what's outside its character's phase pass through and can't fight each other
        std::set<std::pair<ESM::RefNum, ESM::RefNum>> apart;
        const auto separate = [&](const Player& player) {
            const MWWorld::Ptr body = mBodies.find(player.mBody);
            if (body.isEmpty() || !player.mStory)
                return;
            std::vector<ESM::RefNum> own{ body.getCellRef().getRefNum() };
            for (const auto& [original, copy] : player.mStory->copies())
            {
                const MWWorld::Ptr actor = worldModel.getPtr(copy);
                if (!actor.isEmpty() && actor.isInCell() && actor.getClass().isActor())
                    own.push_back(copy);
            }
            for (const auto& [key, entry] : mPhaseBaseline)
            {
                const MWWorld::Ptr object = worldModel.getPtr(entry.first);
                if (object.isEmpty() || !object.isInCell() || !object.getRefData().isEnabled() || visibleFor(player, object))
                    continue;
                for (const ESM::RefNum& mine : own)
                {
                    apart.emplace(mine, entry.first);
                    apart.emplace(entry.first, mine);
                }
            }
        };
        for (const auto& [connection, player] : mPlayers)
            if (player.mWelcomed)
                separate(player);
        for (const auto& [key, lingering] : mLingering)
            separate(lingering.mPlayer);
        if (apart != mApart)
        {
            Log(Debug::Info) << "Phases: " << apart.size() / 2 << " bodies and objects are apart";
            mApart = apart;
            MWMechanics::setApart(std::make_shared<const MWMechanics::ApartPairs>(std::move(apart)));
        }
    }

    bool NetServer::visibleFor(const Player& player, const MWWorld::Ptr& object) const
    {
        if (object.isEmpty())
            return false;
        const ESM::RefNum refNum = object.getCellRef().getRefNum();
        if (player.mStory)
        {
            if (const auto found = player.mStory->phase().find(refNum); found != player.mStory->phase().end())
                return found->second;
            // Uniques it already looted aren't there for it
            if (refNum.hasContentFile() && !player.mStory->lootedUniques().empty()
                && player.mStory->lootedUniques().contains(object.getCellRef().getRefId())
                && mLoot.isSource(object.getCellRef().getRefId(), refNum))
                return false;
        }
        if (const auto baseline = mPhaseBaseline.find(refKey(refNum)); baseline != mPhaseBaseline.end())
            return baseline->second.second;
        return object.getRefData().isEnabled();
    }

    std::vector<MWWorld::Ptr> NetServer::foesOf(const MWWorld::Ptr& body) const
    {
        std::vector<MWWorld::Ptr> foes;
        const auto note = [&](const MWWorld::Ptr& actor) {
            const MWMechanics::CreatureStats& stats = actor.getClass().getCreatureStats(actor);
            if (!stats.isDead() && stats.getAiSequence().isInCombat(body))
                foes.push_back(actor);
            return true;
        };
        for (MWWorld::CellStore* cell : MWBase::Environment::get().getWorldScene()->getActiveCells())
        {
            cell->forEachType<ESM::NPC>(note);
            cell->forEachType<ESM::Creature>(note);
        }
        return foes;
    }

    std::string NetServer::describeFoe(const Player& player, const MWWorld::Ptr& body, const MWWorld::Ptr& foe) const
    {
        const osg::Vec3f at = foe.getRefData().getPosition().asVec3();
        const ESM::RefNum refNum = foe.getCellRef().getRefNum();
        return foe.getCellRef().getRefId().toDebugString() + " (" + std::to_string(refNum.mContentFile) + ":"
            + std::to_string(refNum.mIndex) + ", " + foe.getCell()->getCell()->getId().toDebugString() + ") "
            + std::to_string(static_cast<int>((at - body.getRefData().getPosition().asVec3()).length()))
            + " units away" + (visibleFor(player, foe) ? "" : ", not shown to them")
            + (foe.getRefData().isEnabled() ? "" : ", disabled")
            + (player.mKnownSpawns.contains(refKey(refNum)) || refNum.hasContentFile() ? "" : ", never introduced");
    }

    void NetServer::logStory(const Player& player)
    {
        std::string quests;
        for (const auto& [id, quest] : player.mStory->journal().getQuests())
            quests += (quests.empty() ? "" : ", ") + id.toDebugString() + " " + std::to_string(quest.getIndex());
        std::size_t running = 0;
        std::string runningNames;
        for (const auto& [id, script] : player.mStory->scripts().getScripts())
        {
            if (!script->mRunning)
                continue;
            ++running;
            runningNames += (runningNames.empty() ? "" : ", ") + id.toDebugString();
        }
        // A few NPC locals copies with first values, for checking by eye
        std::string copies;
        std::size_t shown = 0;
        for (const auto& [refNum, object] : player.mStory->objectLocals())
        {
            if (object.mLocals.mShorts.empty() && object.mLocals.mLongs.empty() && object.mLocals.mFloats.empty())
                continue;
            if (shown++ == 8)
            {
                copies += ", ...";
                break;
            }
            std::string values;
            for (const auto value : object.mLocals.mShorts)
                values += (values.empty() ? "" : " ") + std::to_string(value);
            for (const auto value : object.mLocals.mLongs)
                values += (values.empty() ? "" : " ") + std::to_string(value);
            copies += (shown == 1 ? ": " : ", ") + object.mScript.toDebugString() + "(" + values + ")";
        }
        Log(Debug::Info) << "Story: " << player.mName << " has " << player.mStory->journal().getEntries().size()
                         << " journal entries, quests: " << (quests.empty() ? "none" : quests) << "; chargenstate "
                         << player.mStory->globals()[MWWorld::Globals::sCharGenState].getInteger() << "; "
                         << running << " global scripts running (" << runningNames << "); "
                         << player.mStory->objectLocals().size() << " NPC script copies" << copies;
    }

    void NetServer::expireLingering()
    {
        const auto now = std::chrono::steady_clock::now();
        for (auto it = mLingering.begin(); it != mLingering.end();)
        {
            if (now - it->second.mSince < std::chrono::duration<float>(mSettings.mLingerSeconds))
            {
                ++it;
                continue;
            }
            const Player player = it->second.mPlayer;
            it = mLingering.erase(it);
            leaveWorld(player, "gone");
        }
    }

    void NetServer::noticeTeleports()
    {
        for (auto& [connection, player] : mPlayers)
        {
            if (!player.mWelcomed)
                continue;
            const MWWorld::Ptr body = mBodies.find(player.mBody);
            if (body.isEmpty())
                continue;
            const osg::Vec3f position = body.getRefData().getPosition().asVec3();
            // Crossing between exterior cells isn't a teleport; a door, script or jump over a quarter cell is
            const auto* lastCell = static_cast<const MWWorld::CellStore*>(player.mLastCell);
            const MWWorld::CellStore* cell = body.getCell();
            const bool walkedOutside = lastCell != nullptr && lastCell->isExterior() && cell->isExterior()
                && lastCell->getCell()->getWorldSpace() == cell->getCell()->getWorldSpace();
            // Arriving through a door is a teleport, however short
            bool throughDoor = false;
            if (player.mDoorTeleport)
            {
                const Player::DoorTeleport& through = *player.mDoorTeleport;
                throughDoor = (position - player.mLastPosition).length() > 1.f
                    && (position - through.mTo).length() < 128.f
                    && cell->getCell()->getId() == through.mCell;
                if (throughDoor || --player.mDoorTeleport->mTicksLeft <= 0)
                    player.mDoorTeleport.reset();
            }
            if (lastCell != nullptr
                && ((lastCell != cell && !walkedOutside) || (position - player.mLastPosition).length() > 1024.f
                    || throughDoor))
            {
                ++player.mTeleports;
                // Charge the next reports from here
                player.mLastReported.reset();
                player.mGroundZ.reset();
                Log(Debug::Info) << "Network: " << player.mName << " teleported to " << cell->getCell()->getId();
            }
            player.mLastCell = body.getCell();
            player.mLastPosition = position;
        }
    }

    void NetServer::noticeRemovals()
    {
        Protocol::ObjectsRemoved removed;
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        for (auto it = mPendingRemovals.begin(); it != mPendingRemovals.end();)
        {
            const MWWorld::Ptr ptr = worldModel.getPtr(it->mRefNum);
            // Taken items keep their refnum; out of a cell means taken
            if (ptr.isEmpty() || !ptr.isInCell() || ptr.mRef->isDeleted())
            {
                if (!keepForOthers(*it))
                {
                    removed.mObjects.push_back({ it->mRefNum.mIndex, it->mRefNum.mContentFile });
                    freeTakenRefNum(*it);
                }
                it = mPendingRemovals.erase(it);
            }
            else if (--it->mTicksLeft <= 0)
                it = mPendingRemovals.erase(it); // not taken (a script refused, or someone was first)
            else
                ++it;
        }
        if (removed.mObjects.empty())
            return;
        for (const auto& [connection, player] : mPlayers)
        {
            if (player.mWelcomed)
                send(connection, removed, Net::Delivery::Reliable);
        }
    }

    void NetServer::carryLocals(std::uint32_t playerId, const ESM::RefNum& from, const ESM::RefNum& to)
    {
        // A taken item's script goes on as its taker's world had it
        for (auto& [connection, player] : mPlayers)
        {
            if (player.mId != playerId || !player.mStory)
                continue;
            std::map<ESM::RefNum, Story::ObjectLocals>& locals = player.mStory->objectLocals();
            if (const auto had = locals.find(from); had != locals.end())
                locals[to] = had->second;
        }
    }

    void NetServer::freeTakenRefNum(const PendingRemoval& removal)
    {
        if (removal.mCell == nullptr || !removal.mRefNum.hasContentFile())
            return;
        MWWorld::Ptr world;
        removal.mCell->forEach(
            [&](const MWWorld::Ptr& ptr) {
                if (ptr.getCellRef().getRefNum() != removal.mRefNum)
                    return true;
                world = ptr;
                return false;
            },
            true);
        if (world.isEmpty() || !world.mRef->isDeleted())
            return;
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        const MWWorld::Ptr taken = worldModel.getPtr(removal.mRefNum);
        if (!taken.isEmpty() && !taken.isInCell())
        {
            taken.getCellRef().unsetRefNum();
            worldModel.registerPtr(taken);
            carryLocals(removal.mPlayerId, removal.mRefNum, taken.getCellRef().getRefNum());
        }
        worldModel.registerPtr(world);
        mRespawns.noticeTaken(world, Respawns::Clock::now());
    }

    void NetServer::noticeRespawns()
    {
        const auto now = std::chrono::steady_clock::now();
        if (now - mRespawnsNoticed < std::chrono::seconds(2))
            return;
        mRespawnsNoticed = now;
        const MWWorld::CellStore* own = MWBase::Environment::get().getWorld()->getPlayerPtr().getCell();
        for (MWWorld::CellStore* cell : MWBase::Environment::get().getWorldScene()->getActiveCells())
            if (cell != own)
                mRespawns.notice(*cell, Respawns::Clock::now());
        // Respawns that can happen with players around
        const Respawns::Restored restored = mRespawns.restoreInPlace(Respawns::Clock::now());
        tellRestored(restored.mObjects);
        for (const MWWorld::Ptr& container : restored.mContainers)
            sendContainerToViewers(container);

        // Resent when a cell's time changes; an expired, unloaded cell resets on entry and shows none
        std::map<ESM::RefId, Respawns::Clock::time_point> times = mRespawns.resetTimes();
        std::set<ESM::RefId> loaded;
        for (const MWWorld::CellStore* cell : MWBase::Environment::get().getWorldScene()->getActiveCells())
            loaded.insert(cell->getCell()->getId());
        const auto nowReal = Respawns::Clock::now();
        std::erase_if(times, [&](const auto& entry) { return entry.second <= nowReal && !loaded.contains(entry.first); });
        std::map<ESM::RefNum, Respawns::Clock::time_point> objects = mRespawns.objectTimes();
        // Due but still waiting is sent too, so clients don't count past the time
        const auto markDue = [&](auto& map) {
            for (auto& [key, due] : map)
                if (due <= nowReal)
                    due = Respawns::Clock::time_point::min();
        };
        markDue(times);
        markDue(objects);
        if (times != mSentResetTimes || objects != mSentObjectTimes)
        {
            mSentResetTimes = std::move(times);
            mSentObjectTimes = std::move(objects);
            const Protocol::ResetTimes message = resetTimes();
            for (const auto& [connection, player] : mPlayers)
                if (player.mWelcomed)
                    send(connection, message, Net::Delivery::Reliable);
        }
    }

    Protocol::ResetTimes NetServer::resetTimes() const
    {
        Protocol::ResetTimes message;
        const auto now = Respawns::Clock::now();
        for (const auto& [cell, due] : mSentResetTimes)
        {
            if (message.mCells.size() >= Protocol::maxRemovedObjects)
                break;
            const auto left = due == Respawns::Clock::time_point::min()
                ? 0
                : std::chrono::duration_cast<std::chrono::seconds>(due - now).count();
            message.mCells.push_back({ cell.serializeText(), static_cast<std::uint32_t>(std::max<long long>(0, left)) });
        }
        for (const auto& [refNum, due] : mSentObjectTimes)
        {
            if (message.mObjects.size() >= Protocol::maxRemovedObjects)
                break;
            const auto left = due == Respawns::Clock::time_point::min()
                ? 0
                : std::chrono::duration_cast<std::chrono::seconds>(due - now).count();
            message.mObjects.push_back(
                { { refNum.mIndex, refNum.mContentFile }, static_cast<std::uint32_t>(std::max<long long>(0, left)) });
        }
        return message;
    }

    void NetServer::tellRestored(const std::vector<ESM::RefNum>& restored)
    {
        if (restored.empty())
            return;
        // Clients fade back in what they still hide
        Protocol::ObjectsRestored message;
        for (const ESM::RefNum& refNum : restored)
            message.mObjects.push_back({ refNum.mIndex, refNum.mContentFile });
        for (const auto& [connection, player] : mPlayers)
            if (player.mWelcomed)
                send(connection, message, Net::Delivery::Reliable);
    }

    bool NetServer::inTheWayOfRespawn(const MWWorld::Ptr& actor) const
    {
        const ESM::RefNum refNum = actor.getCellRef().getRefNum();
        const osg::Vec3f spot = actor.getCellRef().getPosition().asVec3();
        const MWWorld::CellStore* origin = actor.getCell()->getOriginCell(actor);
        constexpr float bodyWidth = 64.f;
        for (const auto& [connection, player] : mPlayers)
        {
            if (!player.mWelcomed)
                continue;
            if (player.mOpenContainer == refNum)
                return true; // looting the body
            const MWWorld::Ptr body = mBodies.find(player.mBody);
            if (body.isEmpty() || origin == nullptr
                || body.getCell()->getCell()->getWorldSpace() != origin->getCell()->getWorldSpace())
                continue;
            const osg::Vec3f at = body.getRefData().getPosition().asVec3();
            if (std::hypot(at.x() - spot.x(), at.y() - spot.y()) < bodyWidth && std::abs(at.z() - spot.z()) < 128.f)
                return true; // standing where it comes back
        }
        return false;
    }

    std::string NetServer::characterWithBody(const ESM::RefNum& body) const
    {
        if (!body.isSet())
            return {};
        for (const auto& [connection, player] : mPlayers)
        {
            const MWWorld::Ptr ptr = mBodies.find(player.mBody);
            if (!ptr.isEmpty() && ptr.getCellRef().getRefNum() == body)
                return player.mName;
        }
        return {};
    }

    void NetServer::keepDead(Player& player, const ESM::RefNum& actor, const ESM::RefId& record)
    {
        if (!player.mStory)
            return;
        ++player.mStory->deathCounts()[record];
        player.mStory->phase()[actor] = false;
        Log(Debug::Info) << "Story: " << record.toDebugString() << " stays dead for " << player.mName;
    }

    bool NetServer::keepDeadFor(const std::string& character, const ESM::RefNum& actor, const ESM::RefId& record)
    {
        for (auto& [connection, player] : mPlayers)
        {
            if (player.mName != character || !player.mWelcomed || !player.mStory)
                continue;
            keepDead(player, actor, record);
            return true;
        }
        return false;
    }

    bool NetServer::anyoneIn(const ESM::RefId& cell) const
    {
        for (const auto& [connection, player] : mPlayers)
        {
            const MWWorld::Ptr body = mBodies.find(player.mBody);
            if (!body.isEmpty() && body.getCell()->getCell()->getId() == cell)
                return true;
        }
        return false;
    }

    bool NetServer::keepForOthers(const PendingRemoval& removal)
    {
        Player* taker = nullptr;
        for (auto& [connection, player] : mPlayers)
            if (player.mId == removal.mPlayerId && player.mWelcomed && player.mStory)
                taker = &player;
        if (taker == nullptr || removal.mCell == nullptr || !removal.mRefNum.hasContentFile())
            return false;
        MWWorld::Ptr world;
        removal.mCell->forEach(
            [&](const MWWorld::Ptr& ptr) {
                if (ptr.getCellRef().getRefNum() != removal.mRefNum)
                    return true;
                world = ptr;
                return false;
            },
            true);
        if (world.isEmpty() || !world.mRef->isDeleted())
            return false;
        const ESM::RefId record = world.getCellRef().getRefId();
        const LootRules::Source* source = mLoot.uniqueSource(record);
        if (source == nullptr || source->mObject != removal.mRefNum)
            return false;
        taker->mStory->lootedUniques().insert(record);
        if (!mLoot.isQuestItem(record))
            return false;

        // The taker keeps its copy under a new refnum; the world's respawns for everyone else
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        const MWWorld::Ptr taken = worldModel.getPtr(removal.mRefNum);
        if (!taken.isEmpty() && !taken.isInCell())
        {
            taken.getCellRef().unsetRefNum();
            worldModel.registerPtr(taken);
            carryLocals(removal.mPlayerId, removal.mRefNum, taken.getCellRef().getRefNum());
        }
        worldModel.registerPtr(world);
        MWBase::Environment::get().getWorld()->undeleteObject(world);
        world.getCellRef().setCount(source->mCount);
        taker->mStory->phase()[removal.mRefNum] = false;
        taker->mTouchedCells.insert(removal.mCell);
        Log(Debug::Info) << "Loot: " << taker->mName << " has its own " << record << "; it stays for the others";
        return true;
    }

    std::vector<Protocol::InventoryItem> NetServer::contentsFor(const Player& player, const MWWorld::Ptr& container) const
    {
        std::vector<Protocol::InventoryItem> items = Containers::contentsOf(container);
        if (!player.mStory)
            return items;
        const ESM::RefNum holder = container.getCellRef().getRefNum();
        for (auto it = items.begin(); it != items.end();)
        {
            const ESM::RefId record = ESM::RefId::deserializeText(it->mRecord);
            if (mLoot.isSource(record, holder))
            {
                if (mLoot.isQuestItem(record))
                {
                    const auto copies = player.mStory->questCopies().find({ holder, record });
                    if (copies != player.mStory->questCopies().end())
                        it->mCount -= copies->second;
                }
                else if (player.mStory->lootedUniques().contains(record))
                    it->mCount = 0;
            }
            if (it->mCount <= 0)
                it = items.erase(it);
            else
                ++it;
        }
        return items;
    }

    void NetServer::syncInventories()
    {
        for (auto& [connection, player] : mPlayers)
        {
            if (!player.mWelcomed)
                continue;
            const MWWorld::Ptr body = mBodies.find(player.mBody);
            if (body.isEmpty())
                continue;
            std::vector<Protocol::InventoryItem> items = inventoryOf(body);
            if (player.mInventorySent && sameInventory(items, player.mSentInventory))
                continue;
            if (items.size() > Protocol::maxInventoryItems)
                items.resize(Protocol::maxInventoryItems);
            send(connection, Protocol::InventoryState{ items }, Net::Delivery::Reliable);
            player.mSaveBeforeTelling = true; // saved before the player hears of it
            player.mSentInventory = std::move(items);
            player.mInventorySent = true;
        }
        syncCharacters();
        syncActorEquipment();
    }

    void NetServer::syncLoops(Presentation& presentation)
    {
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        MWWorld::Scene& scene = *MWBase::Environment::get().getWorldScene();
        std::vector<Presentation::Loop> loops = presentation.loops();
        std::erase_if(loops, [&](const Presentation::Loop& loop) {
            const MWWorld::Ptr object = worldModel.getPtr(loop.mObject);
            const bool gone = object.isEmpty() || !object.isInCell() || object.mRef->isDeleted()
                || !object.getRefData().isEnabled() || !scene.isCellActive(*object.getCell());
            if (gone)
                presentation.stopLoops(loop.mObject, loop.mSound, loop.mFile);
            return gone;
        });
        for (auto& [connection, player] : mPlayers)
        {
            if (!player.mWelcomed)
                continue;
            const MWWorld::Ptr body = mBodies.find(player.mBody);
            std::map<std::pair<std::uint64_t, std::string>, Protocol::WorldSound> wanted;
            for (const Presentation::Loop& loop : loops)
            {
                if (body.isEmpty())
                    break;
                const MWWorld::Ptr object = worldModel.getPtr(loop.mObject);
                std::pair<std::uint64_t, std::string> key{ refKey(loop.mObject),
                    loop.mSound.empty() ? loop.mFile : loop.mSound.serializeText() };
                // A little farther to stop than to start, so one standing at the edge doesn't flicker
                const float range = player.mLoops.contains(key) ? presentationRange * 1.25f : presentationRange;
                if (object.getCell()->getCell()->getWorldSpace() != body.getCell()->getCell()->getWorldSpace()
                    || (object.getRefData().getPosition().asVec3() - body.getRefData().getPosition().asVec3()).length()
                        > range
                    || !visibleFor(player, object))
                    continue;
                Protocol::WorldSound message;
                message.mAttach = 1;
                message.mObject = toWireRefNum(loop.mObject);
                message.mPosition = toWire(object.getRefData().getPosition().asVec3());
                message.mSound = loop.mSound.serializeText();
                message.mFile = loop.mFile;
                message.mVolume = loop.mVolume;
                message.mPitch = loop.mPitch;
                message.mLoop = 1;
                message.mMode = static_cast<std::uint8_t>(loop.mMode);
                wanted.emplace(std::move(key), std::move(message));
            }
            if (!mEndpoint)
                continue;
            for (const auto& [key, message] : player.mLoops)
            {
                if (wanted.contains(key))
                    continue;
                Protocol::WorldSound stop = message;
                stop.mLoop = 2;
                send(connection, stop, Net::Delivery::Reliable);
            }
            for (const auto& [key, message] : wanted)
                if (!player.mLoops.contains(key))
                    send(connection, message, Net::Delivery::Reliable);
            player.mLoops = std::move(wanted);
        }
    }

    void NetServer::sendPresentation(const std::vector<Presentation::Sound>& sounds,
        const std::vector<Presentation::Effect>& effects, const std::vector<Presentation::ObjectEffect>& objectEffects)
    {
        if (!mEndpoint)
            return;
        std::vector<CastEnded> castsEnded = std::move(mCastsEnded);
        mCastsEnded.clear();
        if (sounds.empty() && effects.empty() && objectEffects.empty() && castsEnded.empty())
            return;
        // So a sound on a body follows that player
        std::map<std::uint64_t, std::uint32_t> bodies;
        const auto key = [](const ESM::RefNum& refNum) {
            return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(refNum.mContentFile)) << 32) | refNum.mIndex;
        };
        for (const auto& [connection, player] : mPlayers)
        {
            const MWWorld::Ptr body = mBodies.find(player.mBody);
            if (!body.isEmpty())
                bodies[key(body.getCellRef().getRefNum())] = player.mId;
        }
        const auto toEveryoneNear = [&](const osg::Vec3f& position, const ESM::RefId& worldspace, const auto& message) {
            for (const auto& [connection, player] : mPlayers)
            {
                if (!player.mWelcomed)
                    continue;
                const MWWorld::Ptr body = mBodies.find(player.mBody);
                if (body.isEmpty())
                    continue;
                if (!worldspace.empty() && body.getCell()->getCell()->getWorldSpace() != worldspace)
                    continue;
                if ((body.getRefData().getPosition().asVec3() - position).length() > presentationRange)
                    continue;
                send(connection, message, Net::Delivery::Reliable);
            }
        };
        for (const Presentation::Sound& sound : sounds)
        {
            Protocol::WorldSound message;
            message.mPosition = toWire(sound.mPosition);
            message.mSound = sound.mSound.serializeText();
            message.mFile = sound.mFile;
            message.mVolume = sound.mVolume;
            message.mPitch = sound.mPitch;
            message.mVoice = sound.mVoice ? 1 : 0;
            message.mSubtitle = sound.mSubtitle;
            if (sound.mObject)
            {
                if (const auto player = bodies.find(key(*sound.mObject)); player != bodies.end())
                {
                    message.mAttach = 2;
                    message.mPlayerId = player->second;
                    // "player"->Say: that player hears it, as in vanilla
                    if (sound.mVoice)
                    {
                        for (const auto& [connection, other] : mPlayers)
                            if (other.mWelcomed && other.mId == player->second)
                                send(connection, message, Net::Delivery::Reliable);
                        continue;
                    }
                }
                else
                {
                    message.mAttach = 1;
                    message.mObject = toWireRefNum(*sound.mObject);
                    // Phased objects are heard only by those who see them
                    const MWWorld::Ptr object
                        = MWBase::Environment::get().getWorldModel()->getPtr(*sound.mObject);
                    if (!object.isEmpty())
                    {
                        for (const auto& [connection, other] : mPlayers)
                        {
                            const MWWorld::Ptr body = mBodies.find(other.mBody);
                            if (!other.mWelcomed || body.isEmpty() || !visibleFor(other, object)
                                || (!sound.mWorldspace.empty()
                                    && body.getCell()->getCell()->getWorldSpace() != sound.mWorldspace)
                                || (body.getRefData().getPosition().asVec3() - sound.mPosition).length()
                                    > presentationRange)
                                continue;
                            send(connection, message, Net::Delivery::Reliable);
                        }
                        continue;
                    }
                }
            }
            toEveryoneNear(sound.mPosition, sound.mWorldspace, message);
        }
        for (const CastEnded& ended : castsEnded)
        {
            Protocol::CastOutcome message;
            if (const auto player = bodies.find(key(ended.mCaster)); player != bodies.end())
            {
                message.mAttach = 2;
                message.mPlayerId = player->second;
            }
            else
                message.mObject = toWireRefNum(ended.mCaster);
            message.mSucceeded = ended.mSucceeded ? 1 : 0;
            toEveryoneNear(ended.mPosition, ended.mWorldspace, message);
        }
        for (const Presentation::ObjectEffect& effect : objectEffects)
        {
            Protocol::ActorEffect message;
            if (const auto player = bodies.find(key(effect.mObject)); player != bodies.end())
            {
                message.mAttach = 2;
                message.mPlayerId = player->second;
            }
            else
                message.mObject = toWireRefNum(effect.mObject);
            message.mRemove = effect.mRemove ? 1 : 0;
            message.mModel = effect.mModel;
            message.mEffectId = effect.mEffectId;
            message.mBone = effect.mBone;
            message.mTexture = effect.mTexture;
            message.mLoop = effect.mLoop ? 1 : 0;
            message.mAmbientLight = effect.mAmbientLight ? 1 : 0;
            toEveryoneNear(effect.mPosition, effect.mWorldspace, message);
        }

        // Some effects spawn twice a tick (two global scripts handle SpawnVfx); send once
        std::vector<const Presentation::Effect*> sent;
        for (const Presentation::Effect& effect : effects)
        {
            const bool repeat = std::any_of(sent.begin(), sent.end(), [&](const Presentation::Effect* other) {
                return other->mModel == effect.mModel && other->mTexture == effect.mTexture
                    && other->mPosition == effect.mPosition;
            });
            if (repeat)
                continue;
            sent.push_back(&effect);
            toEveryoneNear(effect.mPosition, ESM::RefId(),
                Protocol::WorldEffect{ effect.mModel, effect.mTexture, toWire(effect.mPosition), effect.mScale,
                    static_cast<std::uint8_t>(effect.mMagic), static_cast<std::uint8_t>(effect.mAmbientLight) });
        }
    }

    void NetServer::syncActorEquipment()
    {
        // A few times a second
        if (++mTicksSinceEquipmentCheck < 10)
            return;
        mTicksSinceEquipmentCheck = 0;
        for (MWWorld::CellStore* cell : MWBase::Environment::get().getWorldScene()->getActiveCells())
        {
            cell->forEachType<ESM::NPC>([&](const MWWorld::Ptr& actor) {
                const ESM::RefNum refNum = actor.getCellRef().getRefNum();
                if (!refNum.isSet() || mBodies.isBody(refNum) || actor.mRef->isDeleted())
                    return true;
                std::vector<Protocol::InventoryItem> equipment = equipmentOf(actor);
                auto [known, inserted] = mActorEquipment.try_emplace(refKey(refNum), equipment);
                if (inserted || sameInventory(known->second, equipment))
                    return true;
                known->second = equipment;
                const Protocol::ActorEquipment message{ toWireRefNum(refNum), std::move(equipment) };
                for (const auto& [connection, player] : mPlayers)
                {
                    const MWWorld::Ptr body = player.mWelcomed ? mBodies.find(player.mBody) : MWWorld::Ptr();
                    if (!body.isEmpty() && inView(*cell, body, mBodies.gridCenter(player.mBody)))
                        send(connection, message, Net::Delivery::Reliable);
                }
                return true;
            });
        }
    }

    void NetServer::syncStories()
    {
        for (auto& [connection, player] : mPlayers)
        {
            if (!player.mWelcomed || !player.mStory)
                continue;
            for (std::string& notice : player.mNotices)
            {
                if (notice.size() > Protocol::maxReasonLength)
                    notice.resize(Protocol::maxReasonLength);
                send(connection, Protocol::Notice{ std::move(notice) }, Net::Delivery::Reliable);
            }
            player.mNotices.clear();
            // Character creation menus its scripts opened, and what they let the player do
            for (const std::uint8_t mode : player.mChoices.mMenus)
            {
                Log(Debug::Info) << "Chargen: " << player.mName << " is shown menu " << static_cast<int>(mode);
                send(connection, Protocol::ChargenMenu{ mode }, Net::Delivery::Reliable);
            }
            player.mChoices.mMenus.clear();
            if (player.mChoices.mControlsChanged)
            {
                player.mChoices.mControlsChanged = false;
                send(connection, controlState(player), Net::Delivery::Reliable);
            }
            // A bed's script opened the rest window; sleeping there is allowed for a while
            if (player.mChoices.mRestMenu)
            {
                player.mChoices.mRestMenu = false;
                player.mRestBed = std::make_pair(player.mChoices.mRestBed, std::chrono::steady_clock::now());
                Log(Debug::Info) << "Network: " << player.mName << " is shown the rest window";
                send(connection, Protocol::RestMenu{ toWireRefNum(player.mChoices.mRestBed) }, Net::Delivery::Reliable);
            }
            // A new choice: earlier presses no longer answer it
            if (player.mChoices.mAsked)
            {
                Protocol::Choice choice{ std::move(player.mChoices.mAsked->first),
                    std::move(player.mChoices.mAsked->second) };
                if (choice.mText.size() > Protocol::maxDialogueText)
                    choice.mText.resize(Protocol::maxDialogueText);
                if (choice.mButtons.size() > Protocol::maxDialogueChoices)
                    choice.mButtons.resize(Protocol::maxDialogueChoices);
                for (std::string& button : choice.mButtons)
                    if (button.size() > Protocol::maxTopicLength)
                        button.resize(Protocol::maxTopicLength);
                player.mChoices.mButtons = choice.mButtons.size();
                player.mChoices.mPressed = -1;
                player.mChoices.mAsked.reset();
                Log(Debug::Info) << "Network: " << player.mName << " is asked \"" << choice.mText << "\" ("
                                 << choice.mButtons.size() << " buttons)";
                send(connection, std::move(choice), Net::Delivery::Reliable);
            }
            std::uint64_t phaseSummary = player.mStory->phase().size();
            for (const auto& [refNum, enabled] : player.mStory->phase())
                phaseSummary = phaseSummary * 1000003 + refKey(refNum) * 2 + (enabled ? 1 : 0);
            for (const auto& [refNum, lock] : player.mStory->locks())
                phaseSummary = phaseSummary * 1000033 + refKey(refNum) * 7
                    + static_cast<std::uint64_t>(static_cast<std::uint32_t>(lock.mLevel)) * 2 + (lock.mLocked ? 1 : 0);
            if (player.mSentPhase != phaseSummary)
            {
                player.mSentPhase = phaseSummary;
                Protocol::PhaseState phase;
                for (const auto& [refNum, enabled] : player.mStory->phase())
                {
                    if (!refNum.hasContentFile())
                        continue;
                    if (phase.mObjects.size() >= Protocol::maxPhaseObjects)
                        break;
                    phase.mObjects.emplace_back(
                        Protocol::RefNum{ refNum.mIndex, refNum.mContentFile }, static_cast<std::uint8_t>(enabled));
                }
                for (const auto& [refNum, lock] : player.mStory->locks())
                {
                    if (phase.mLocks.size() >= Protocol::maxPhaseObjects)
                        break;
                    phase.mLocks.push_back(Protocol::PhaseState::Lock{ Protocol::RefNum{ refNum.mIndex, refNum.mContentFile },
                        lock.mLevel, static_cast<std::uint8_t>(lock.mLocked ? 1 : 0) });
                }
                send(connection, phase, Net::Delivery::Reliable);
            }
            // In savegame form
            const std::uint64_t summary = journalSummary(player.mStory->journal());
            if (player.mSentJournal == summary)
                continue;
            player.mSentJournal = summary;
            try
            {
                SaveWriter journal(MWBase::Environment::get().getWorld()->getContentFiles());
                Loading::Listener progress;
                player.mStory->journal().write(journal.writer(), progress);
                std::vector<std::byte> records = journal.finish();
                if (records.size() <= Protocol::maxJournalBytes)
                    send(connection, Protocol::JournalState{ std::move(records) }, Net::Delivery::Reliable);
                else
                    Log(Debug::Warning) << "Network: " << player.mName << "'s journal is too large to send";
            }
            catch (const std::exception& e)
            {
                Log(Debug::Error) << "Network: cannot send " << player.mName << "'s journal: " << e.what();
            }
        }
    }

    void NetServer::syncCharacters()
    {
        syncStories();
        for (auto& [connection, player] : mPlayers)
        {
            if (!player.mWelcomed)
                continue;
            const MWWorld::Ptr body = mBodies.find(player.mBody);
            if (body.isEmpty())
                continue;

            calmPaidWitnesses(player, body);
            Protocol::CharacterStats character = characterOf(body);
            if (!player.mSentCharacter || !sameCharacter(*player.mSentCharacter, character))
            {
                if (character.mBounty != (player.mSentCharacter ? player.mSentCharacter->mBounty : 0))
                    Log(Debug::Info) << "Crime: " << player.mName << "'s bounty is " << character.mBounty;
                // Announce skill-ups as vanilla does, except those the server set (jail, console)
                if (player.mSentCharacter && !player.mQuietSkills
                    && player.mSentCharacter->mSkills.size() == character.mSkills.size())
                {
                    const int levelUpTotal = MWBase::Environment::get()
                                                 .getESMStore()
                                                 ->get<ESM::GameSetting>()
                                                 .find("iLevelUpTotal")
                                                 ->mValue.getInteger();
                    for (std::size_t i = 0; i < character.mSkills.size(); ++i)
                    {
                        const Protocol::StatValue& now = character.mSkills[i];
                        if (now.mBase <= player.mSentCharacter->mSkills[i].mBase)
                            continue;
                        const bool levelUp = character.mLevelProgress >= levelUpTotal;
                        Log(Debug::Info) << "Skill: " << player.mName << "'s " << now.mId << " rises to " << now.mBase
                                         << "; level progress " << character.mLevelProgress
                                         << (levelUp ? " (may level up)" : "");
                        send(connection,
                            Protocol::SkillRaised{ now.mId, static_cast<std::int32_t>(now.mBase),
                                static_cast<std::uint8_t>(levelUp ? 1 : 0) },
                            Net::Delivery::Reliable);
                    }
                }
                send(connection, character, Net::Delivery::Reliable);
                player.mSentCharacter = std::move(character);
            }
            player.mQuietSkills = false; // only for what changed by this tick

            // Clients count the time left themselves
            Protocol::PlayerActiveSpells active;
            std::string activeSummary;
            for (const MWMechanics::ActiveSpells::ActiveSpellParams& spell :
                body.getClass().getCreatureStats(body).getActiveSpells())
            {
                if (!spell.hasFlag(ESM::ActiveSpells::Flag_Temporary) || active.mSpells.size() >= Protocol::maxActiveSpells)
                    continue;
                Protocol::ActiveSpellState state;
                state.mId = spell.getActiveSpellId().serializeText();
                state.mSource = spell.getSourceSpellId().serializeText();
                state.mName = spell.getDisplayName();
                for (const ESM::ActiveSpells::Flags flag : { ESM::ActiveSpells::Flag_Temporary,
                         ESM::ActiveSpells::Flag_Stackable, ESM::ActiveSpells::Flag_AffectsBaseValues,
                         ESM::ActiveSpells::Flag_Lua })
                {
                    if (spell.hasFlag(flag))
                        state.mFlags |= flag;
                }
                activeSummary += state.mId + ";";
                for (const ESM::ActiveEffect& effect : spell.getEffects())
                {
                    if (state.mEffects.size() >= Protocol::maxSpellEffects)
                        break;
                    const ESM::RefId* arg = std::get_if<ESM::RefId>(&effect.mArg);
                    state.mEffects.push_back({ effect.mEffectId.serializeText(), arg ? arg->serializeText() : std::string(),
                        effect.mMagnitude, effect.mDuration, effect.mTimeLeft, effect.mEffectIndex });
                    activeSummary += state.mEffects.back().mEffectId + ",";
                }
                active.mSpells.push_back(std::move(state));
            }
            if (player.mSentActiveSpells != activeSummary)
            {
                send(connection, active, Net::Delivery::Reliable);
                player.mSentActiveSpells = std::move(activeSummary);
            }

            // To everyone else, when it changes
            std::vector<Protocol::InventoryItem> equipment;
            for (const Protocol::InventoryItem& item : inventoryOf(body))
            {
                if (item.mSlot >= 0)
                    equipment.push_back(item);
            }
            if (player.mSentEquipment && sameInventory(*player.mSentEquipment, equipment))
                continue;
            for (const auto& [otherConnection, other] : mPlayers)
            {
                if (other.mWelcomed && otherConnection != connection)
                    send(otherConnection, Protocol::PlayerEquipment{ player.mId, equipment }, Net::Delivery::Reliable);
            }
            player.mSentEquipment = std::move(equipment);
        }
    }

    void NetServer::endConversationsWith(const ESM::RefNum& speaker)
    {
        for (auto& [connection, player] : mPlayers)
        {
            if (player.mTalkingTo != speaker || !player.mStory)
                continue;
            const MWWorld::Ptr body = mBodies.find(player.mBody);
            if (!body.isEmpty())
            {
                NoticeCapture notices(player.mNotices, player.mChoices);
                StoryScope scope(mStories.mEnvironment, *player.mStory, body);
                MWBase::Environment::get().getDialogueManager()->goodbyeSelected();
            }
            player.mTalkingTo.reset();
            Protocol::DialogueReply ended{ { speaker.mIndex, speaker.mContentFile }, Protocol::DialogueReply::sEnded };
            send(connection, ended, Net::Delivery::Reliable);
        }
    }

    bool NetServer::arrest(const MWWorld::Ptr& guard, const MWWorld::Ptr& target)
    {
        for (auto& [connection, player] : mPlayers)
        {
            const MWWorld::Ptr body = mBodies.find(player.mBody);
            if (body.isEmpty() || body != target)
                continue;
            if (!player.mWelcomed || !player.mStory)
                return false;
            // One guard talks; the others wait by it until it is done.
            if (player.mArrestedBy)
                return true;
            const ESM::RefNum guardNum = guard.getCellRef().getRefNum();
            StoryScope scope(mStories.mEnvironment, *player.mStory, body);
            scope.useLocals(guard);
            ConversationStep before = beforeStep(player, guard, body);
            MWBase::DialogueManager& dialogue = *MWBase::Environment::get().getDialogueManager();
            if (player.mTalkingTo)
            {
                dialogue.goodbyeSelected(); // the arrest ends whatever conversation it was in
                DialogueCollector none;
                send(connection, dialogueReply(*player.mTalkingTo, Protocol::DialogueReply::sEnded, none),
                    Net::Delivery::Reliable);
            }
            player.mTalkingTo.reset();
            player.mConversationStory = before.mStory;
            player.mConversationSpeakerLocals = before.mSpeakerLocals;
            DialogueCollector said;
            const bool started = dialogue.startDialogue(guard, &said);
            afterStep(player, body, before);
            if (!started)
                return false; // nothing to say: the engine goes on
            player.mTalkingTo = guardNum;
            player.mArrestedBy = guardNum;
            player.mTalkSince = ++mConversations;
            Log(Debug::Info) << "Crime: " << guard.getCellRef().getRefId() << " arrests " << player.mName
                             << " (bounty " << body.getClass().getNpcStats(body).getBounty() << ")";
            send(connection, dialogueReply(guardNum, Protocol::DialogueReply::sForced, said), Net::Delivery::Reliable);
            holdAttackers(player, body);
            return true;
        }
        return false;
    }

    void NetServer::calmPaidWitnesses(Player& player, const MWWorld::Ptr& body)
    {
        // A witness keeps the crime with the offender's story, so the engine's own check never sees it paid
        if (!player.mStory || body.getClass().getNpcStats(body).getBounty() > 0)
            return;
        std::size_t calmed = 0;
        const auto calm = [&](const MWWorld::Ptr& actor) {
            if (actor == body || !actor.getClass().isNpc())
                return true;
            MWMechanics::CreatureStats& stats = actor.getClass().getCreatureStats(actor);
            if (stats.isDead() || !stats.getAiSequence().isInCombat(body) || !player.mStory->forgiven(actor))
                return true;
            stats.getAiSequence().stopCombat({ body });
            ++calmed;
            return true;
        };
        for (MWWorld::CellStore* cell : MWBase::Environment::get().getWorldScene()->getActiveCells())
            cell->forEachType<ESM::NPC>(calm);
        if (calmed > 0)
            Log(Debug::Info) << "Crime: " << player.mName << " paid; " << calmed << " witnesses stop fighting";
    }

    void NetServer::holdAttackers(Player& player, const MWWorld::Ptr& body)
    {
        std::size_t held = player.mHeldAttackers.size();
        const auto hold = [&](const MWWorld::Ptr& actor) {
            if (actor == body || actor.getClass().getCreatureStats(actor).isDead())
                return true;
            MWMechanics::AiSequence& ai = actor.getClass().getCreatureStats(actor).getAiSequence();
            if (!ai.isInCombat(body))
                return true;
            ai.stopCombat({ body });
            const ESM::RefNum refNum = actor.getCellRef().getRefNum();
            if (std::find(player.mHeldAttackers.begin(), player.mHeldAttackers.end(), refNum)
                == player.mHeldAttackers.end())
                player.mHeldAttackers.push_back(refNum);
            return true;
        };
        for (MWWorld::CellStore* cell : MWBase::Environment::get().getWorldScene()->getActiveCells())
        {
            cell->forEachType<ESM::NPC>(hold);
            cell->forEachType<ESM::Creature>(hold);
        }
        if (player.mHeldAttackers.size() > held)
            Log(Debug::Info) << "Crime: " << player.mName << "'s arrest holds off "
                             << player.mHeldAttackers.size() - held << " attackers";
    }

    void NetServer::sentenceToJail(const MWWorld::Ptr& body)
    {
        for (auto& [connection, player] : mPlayers)
        {
            if (mBodies.find(player.mBody) != body)
                continue;
            player.mQuietSkills = true; // the release message names what jail changed
            MWMechanics::NpcStats& stats = body.getClass().getNpcStats(body);
            const int bounty = stats.getBounty();
            stats.setBounty(0);
            MWBase::World& world = *MWBase::Environment::get().getWorld();
            world.getPlayer().recordCrimeId(body);
            world.confiscateStolenItems(body);
            static const int daysMod = MWBase::Environment::get()
                                           .getESMStore()
                                           ->get<ESM::GameSetting>()
                                           .find("iDaysinPrisonMod")
                                           ->mValue.getInteger();
            player.mJailDays = std::max(1, bounty / std::max(1, daysMod));
            Log(Debug::Info) << "Crime: " << player.mName << " goes to jail for " << player.mJailDays
                             << " days (bounty " << bounty << ")";
            return;
        }
    }

    void NetServer::serveSentence(Net::ConnectionId connection, Player& player)
    {
        const int days = player.mJailDays;
        player.mJailDays = 0;
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        if (body.isEmpty() || days <= 0)
            return;
        // As vanilla jail (playerskillhandlers.lua): Security and Sneak rise, others fall, one a day.
        // World time doesn't pass; it's shared.
        MWMechanics::NpcStats& stats = body.getClass().getNpcStats(body);
        Protocol::JailSentence sentence;
        sentence.mDays = static_cast<std::uint16_t>(std::min(days, 0xffff));
        auto& prng = MWBase::Environment::get().getWorld()->getPrng();
        for (int day = 0; day < days; ++day)
        {
            const int index = Misc::Rng::rollDice(ESM::Skill::Length, prng);
            const ESM::RefId skill = ESM::Skill::indexToRefId(index);
            const bool rises = skill == ESM::Skill::Security || skill == ESM::Skill::Sneak;
            MWMechanics::SkillValue& value = stats.getSkill(skill);
            const float base = value.getBase();
            if ((rises && base >= 100) || (!rises && base <= 0))
                continue;
            value.setBase(base + (rises ? 1.f : -1.f));
            sentence.mSkills.push_back({ static_cast<std::uint8_t>(index),
                static_cast<std::int32_t>(value.getBase()), static_cast<std::int8_t>(rises ? 1 : -1) });
        }
        std::string changed;
        for (const auto& skill : sentence.mSkills)
            changed += std::string(changed.empty() ? "" : ", ") + ESM::Skill::indexToRefId(skill.mSkill).toDebugString()
                + (skill.mChange > 0 ? " +1" : " -1");
        Log(Debug::Info) << "Crime: " << player.mName << " serves " << days << " days in jail"
                         << (changed.empty() ? std::string() : "; " + changed);
        send(connection, sentence, Net::Delivery::Reliable);
        // The client fades out first; then the body moves.
        player.mJailAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(700);
    }

    void NetServer::moveToPrisons()
    {
        const auto now = std::chrono::steady_clock::now();
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        for (auto& [connection, player] : mPlayers)
        {
            if (!player.mJailAt || now < *player.mJailAt)
                continue;
            player.mJailAt.reset();
            const MWWorld::Ptr body = mBodies.find(player.mBody);
            if (body.isEmpty())
                continue;
            const MWWorld::ConstPtr marker = world.getClosestMarker(body, ESM::RefId::stringRefId("prisonmarker"));
            if (marker.isEmpty())
            {
                Log(Debug::Warning) << "Crime: no prison marker for " << player.mName << "; released in place";
                continue;
            }
            MWWorld::ActionTeleport(marker.mCell->getCell()->getId(), marker.getRefData().getPosition(), false)
                .execute(body);
            Log(Debug::Info) << "Crime: " << player.mName << " released from jail at " << marker.mCell->getCell()->getId();
        }
    }

    void NetServer::keepCrimes(Player& player, const MWWorld::Ptr& body)
    {
        if (!player.mStory)
            return;
        const ESM::RefNum refNum = body.getCellRef().getRefNum();
        std::set<int>& crimes = player.mStory->crimes();
        crimes.clear();
        for (const auto& [id, offender] : MWBase::Environment::get().getWorld()->getPlayer().crimeOffenders())
            if (offender == refNum)
                crimes.insert(id);
        MWBase::Environment::get().getMechanicsManager()->writeStolenItems(refNum, player.mStory->stolenItems());
    }

    void NetServer::restoreCrimes(Player& player, const MWWorld::Ptr& body)
    {
        if (!player.mStory)
            return;
        const ESM::RefNum refNum = body.getCellRef().getRefNum();
        MWWorld::Player& crimes = MWBase::Environment::get().getWorld()->getPlayer();
        for (const int id : player.mStory->crimes())
            if (!crimes.paidCrimes().contains(id))
                crimes.crimeOffenders()[id] = refNum;
        MWBase::Environment::get().getMechanicsManager()->readStolenItems(refNum, player.mStory->stolenItems());
    }

    void NetServer::forgetCrimes(const ESM::RefNum& body)
    {
        std::map<int, ESM::RefNum>& offenders = MWBase::Environment::get().getWorld()->getPlayer().crimeOffenders();
        std::erase_if(offenders, [&](const auto& crime) { return crime.second == body; });
        MWBase::Environment::get().getMechanicsManager()->readStolenItems(body, ESM::StolenItems());
    }

    void NetServer::endArrest(Net::ConnectionId connection, Player& player)
    {
        player.mArrestedBy.reset();
        const std::vector<ESM::RefNum> held = std::move(player.mHeldAttackers);
        player.mHeldAttackers.clear();
        if (player.mJailDays > 0)
            serveSentence(connection, player);
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        if (body.isEmpty() || body.getClass().getNpcStats(body).getBounty() <= 0)
            return; // paid or served: guards and witnesses calm down
        // Resisting arrest: every pursuing guard attacks, and held-off attackers fight again
        int attacking = 0;
        MWBase::MechanicsManager& mechanics = *MWBase::Environment::get().getMechanicsManager();
        for (const ESM::RefNum& refNum : held)
        {
            const MWWorld::Ptr actor = MWBase::Environment::get().getWorldModel()->getPtr(refNum);
            if (actor.isEmpty() || !actor.isInCell() || actor.getClass().getCreatureStats(actor).isDead()
                || actor.getClass().getCreatureStats(actor).getAiSequence().isInCombat(body))
                continue;
            mechanics.startCombat(actor, body, nullptr);
            ++attacking;
        }
        for (MWWorld::CellStore* cell : MWBase::Environment::get().getWorldScene()->getActiveCells())
        {
            std::vector<MWWorld::Ptr> guards;
            const auto pursuing = [&](const MWWorld::Ptr& actor) {
                const MWMechanics::AiSequence& ai = actor.getClass().getCreatureStats(actor).getAiSequence();
                for (const auto& package : ai)
                    if (package->getTypeId() == MWMechanics::AiPackageTypeId::Pursue && package->targetIs(body))
                        guards.push_back(actor);
                return true;
            };
            cell->forEachType<ESM::NPC>(pursuing);
            for (const MWWorld::Ptr& guard : guards)
            {
                if (guard.getClass().getCreatureStats(guard).isDead())
                    continue;
                mechanics.startCombat(guard, body, nullptr);
                ++attacking;
            }
        }
        Log(Debug::Info) << "Crime: " << player.mName << " resists arrest; " << attacking << " attack (guards and "
                         << held.size() << " held off)";
    }

    void NetServer::watchArrests()
    {
        const float reach = MWBase::Environment::get().getWorld()->getMaxActivationDistance() * 2.f + activationSlack;
        for (auto& [connection, player] : mPlayers)
        {
            if (!player.mArrestedBy)
                continue;
            const MWWorld::Ptr body = mBodies.find(player.mBody);
            const MWWorld::Ptr guard = MWBase::Environment::get().getWorldModel()->getPtr(*player.mArrestedBy);
            const bool near = !body.isEmpty() && !guard.isEmpty() && guard.isInCell()
                && !guard.getClass().getCreatureStats(guard).isDead()
                && (guard.getRefData().getPosition().asVec3() - body.getRefData().getPosition().asVec3()).length() <= reach;
            if (near && player.mTalkingTo == player.mArrestedBy)
            {
                holdAttackers(player, body); // anyone who would join the fight waits too
                continue;
            }
            // Walked away or the conversation ended: as good as goodbye
            if (player.mTalkingTo == player.mArrestedBy && player.mStory && !body.isEmpty())
            {
                StoryScope scope(mStories.mEnvironment, *player.mStory, body);
                MWBase::Environment::get().getDialogueManager()->goodbyeSelected();
                DialogueCollector none;
                send(connection, dialogueReply(*player.mArrestedBy, Protocol::DialogueReply::sEnded, none),
                    Net::Delivery::Reliable);
                player.mTalkingTo.reset();
            }
            endArrest(connection, player);
        }
    }

    void NetServer::holdSpeakers()
    {
        watchArrests();
        // Each speaker's first talker
        std::map<std::uint64_t, std::pair<ESM::RefNum, const Player*>> speakers;
        for (const auto& [connection, player] : mPlayers)
        {
            if (!player.mTalkingTo)
                continue;
            auto [it, inserted] = speakers.try_emplace(refKey(*player.mTalkingTo), *player.mTalkingTo, &player);
            if (!inserted && player.mTalkSince < it->second.second->mTalkSince)
                it->second.second = &player;
        }
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        MWBase::LuaManager& lua = *MWBase::Environment::get().getLuaManager();
        // Nobody talks to these any more
        for (auto it = mHeldSpeakers.begin(); it != mHeldSpeakers.end();)
        {
            if (speakers.contains(it->first))
            {
                ++it;
                continue;
            }
            const MWWorld::Ptr speaker = worldModel.getPtr(it->second.mRefNum);
            if (!speaker.isEmpty())
            {
                if (MWBase::LuaManager::ActorControls* controls = lua.getActorControls(speaker))
                    controls->mDisableAI = it->second.mAIWasOff;
            }
            it = mHeldSpeakers.erase(it);
        }
        for (const auto& [key, held] : speakers)
        {
            const MWWorld::Ptr speaker = worldModel.getPtr(held.first);
            const MWWorld::Ptr talker = mBodies.find(held.second->mBody);
            if (speaker.isEmpty() || talker.isEmpty() || !speaker.getClass().isActor())
                continue;
            MWMechanics::CreatureStats& stats = speaker.getClass().getCreatureStats(speaker);
            MWBase::LuaManager::ActorControls* controls = lua.getActorControls(speaker);
            // No AI controls to switch off: leave it
            if (controls == nullptr)
                continue;
            const float health = stats.getHealth().getCurrent();
            auto [heldIt, holding] = mHeldSpeakers.try_emplace(
                key, HeldSpeaker{ held.first, controls->mDisableAI, health, stats.getAttacked() });
            if (holding)
                Log(Debug::Info) << "Network: " << speaker.getCellRef().getRefId() << " stops to talk with "
                                 << held.second->mName;
            // Attacked, hurt, fighting or dead: the conversation ends and it may defend itself
            if (stats.isDead() || stats.getAiSequence().isInCombat() || health < heldIt->second.mHealth
                || (stats.getAttacked() && !heldIt->second.mWasAttacked))
            {
                controls->mDisableAI = heldIt->second.mAIWasOff;
                mHeldSpeakers.erase(heldIt);
                Log(Debug::Info) << "Network: " << speaker.getCellRef().getRefId()
                                 << " is attacked or in a fight; its conversations end";
                endConversationsWith(held.first);
                continue;
            }
            controls->mDisableAI = true;
            MWMechanics::Movement& movement = speaker.getClass().getMovementSettings(speaker);
            movement.mPosition[0] = movement.mPosition[1] = 0;
            // Face the talker, as the engine does for a greeting NPC
            const osg::Vec3f dir = talker.getRefData().getPosition().asVec3() - speaker.getRefData().getPosition().asVec3();
            MWMechanics::zTurn(speaker, std::atan2(dir.x(), dir.y()), osg::DegreesToRadians(5.f));
        }
    }

    void NetServer::applyInputs()
    {
        holdSpeakers();
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        for (auto& [connection, player] : mPlayers)
        {
            if (!player.mWelcomed)
                continue;
            const MWWorld::Ptr body = mBodies.find(player.mBody);
            if (body.isEmpty())
                continue;
            const Protocol::Input& input = player.mInput;
            MWMechanics::Movement& movement = body.getClass().getMovementSettings(body);
            MWMechanics::CreatureStats& stats = body.getClass().getCreatureStats(body);
            // Dead or on the way to jail: no movement
            if (stats.isDead() || input.mTeleports != player.mTeleports || player.mJailAt)
            {
                stats.setAttackingOrSpell(false);
                // Input from before the last teleport: stand still until the client follows
                movement.mPosition[0] = movement.mPosition[1] = movement.mPosition[2] = 0;
                continue;
            }
            // Pitch aims shots and swings; actors' bodies only turn with the yaw.
            world.rotateObject(body, osg::Vec3f(input.mPitch, 0.f, input.mYaw), MWBase::RotationFlag_none);
            movement.mPosition[0] = input.mRight;
            movement.mPosition[1] = input.mForward;
            player.mJumpedThisTick = input.mJumps != player.mJumpsDone;
            movement.mPosition[2] = player.mJumpedThisTick ? 1.f : 0.f;
            player.mJumpsDone = input.mJumps;
            stats.setMovementFlag(MWMechanics::CreatureStats::Flag_Run, (input.mFlags & Protocol::Input::sRun) != 0);
            stats.setMovementFlag(
                MWMechanics::CreatureStats::Flag_Sneak, (input.mFlags & Protocol::Input::sSneak) != 0);
            // The character controller swings as for the player; server combat decides what it hits
            const auto stance = static_cast<MWMechanics::DrawState>(input.mStance);
            if (stats.getDrawState() != stance)
                stats.setDrawState(stance);
            // A new press holds the attack at least one tick, so quick clicks between inputs aren't lost
            const bool pressed = input.mAttacks != player.mAttacksDone;
            player.mAttacksDone = input.mAttacks;
            stats.setAttackingOrSpell((input.mFlags & Protocol::Input::sAttack) != 0 || pressed);
        }
    }

    const char* NetServer::refuseReportedMove(
        const Player& player, const MWWorld::Ptr& body, const osg::Vec3f& to, bool& grounded) const
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        const MWWorld::Class& cls = body.getClass();
        const MWMechanics::CreatureStats& stats = cls.getCreatureStats(body);
        const osg::Vec3f from = body.getRefData().getPosition().asVec3();
        const MWPhysics::RayCastingInterface& rays = *world.getRayCasting();
        const int solid = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap
            | MWPhysics::CollisionType_Door;
        const osg::Vec3f halfExtents = world.getHalfExtents(body);
        const osg::Vec3f waist(0.f, 0.f, halfExtents.z());
        const bool floats = world.isFlying(body) || world.isSwimming(body)
            || stats.getMagicEffects().getOrDefault(ESM::MagicEffect::WaterWalking).getMagnitude() > 0;
        grounded = floats
            || rays.castRay(to + waist, to - osg::Vec3f(0.f, 0.f, reportedGroundTolerance), solid).mHit;

        // Not moving: nothing to check
        if ((to - from).length2() < 1.f)
            return nullptr;
        if (stats.isDead() || stats.getKnockedDown() || stats.isParalyzed() || cls.getMaxSpeed(body) <= 0.f)
            return "cannot move";
        if (!grounded && to.z() > from.z())
        {
            // No higher than a jump (getJump against gravity) above the last stand height, and above the ground.
            // Both: running downhill rises far above the ground, and the short ray misses some ramps.
            const float jump = cls.getJump(body);
            const float reach = jump * jump / (2.f * Constants::GravityUnits) + reportedJumpMargin;
            if (to.z() - player.mGroundZ.value_or(from.z()) > reach
                && !rays.castRay(to + waist, to - osg::Vec3f(0.f, 0.f, reach), solid).mHit)
                return "too high";
        }

        // Charged from the last report taken: the server's physics may have moved the body since
        const osg::Vec3f charged = to - player.mLastReported.value_or(from);
        if (charged.length() > player.mMoveBudget)
            return "too fast";

        for (const float height : { halfExtents.z(), std::min(reportedLowRay, halfExtents.z() * 1.5f) })
        {
            const osg::Vec3f up(0.f, 0.f, height);
            if (rays.castRay(from + up, to + up, solid).mHit)
                return "through a wall";
        }
        return nullptr;
    }

    void NetServer::settleReportedMoves()
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        const auto now = std::chrono::steady_clock::now();
        for (auto& [connection, player] : mPlayers)
        {
            player.mTookReport = false;
            if (!player.mWelcomed)
                continue;
            MWWorld::Ptr body = mBodies.find(player.mBody);
            if (body.isEmpty())
                continue;
            const MWWorld::Class& cls = body.getClass();
            const float speed
                = std::max(cls.getMaxSpeed(body), cls.getRunSpeed(body)) * reportedSpeedSlack + reportedSpeedAllowance;
            // By real elapsed time, not the tick's: a slow tick bunches inputs up
            const float saving = std::max(speed * reportedSaving, reportedSavingMinimum);
            const float elapsed = player.mBudgetRefilled
                ? std::chrono::duration<float>(now - *player.mBudgetRefilled).count()
                : reportedSaving;
            player.mBudgetRefilled = now;
            player.mMoveBudget = std::min(player.mMoveBudget + speed * elapsed, saving);

            const Protocol::Input& input = player.mInput;
            // Each report once; none made before the last door or script teleport.
            if ((input.mFlags & Protocol::Input::sReported) == 0 || input.mSequence == player.mSettledInput)
                continue;
            player.mSettledInput = input.mSequence;
            if (input.mTeleports != player.mTeleports || player.mJailAt)
            {
                player.mLastReported.reset();
                player.mGroundZ.reset();
                continue;
            }

            const osg::Vec3f to = fromWire(input.mPosition);
            bool grounded = false;
            if (const char* why = refuseReportedMove(player, body, to, grounded))
            {
                // Server physics stands; correct the client and charge its next reports from there
                ++player.mRefusedMoves;
                player.mRefusedWhy = why;
                if (now - player.mRefusedLogged >= std::chrono::seconds(5))
                {
                    Log(Debug::Info) << "Network: refused " << player.mName << "'s reported move "
                                     << player.mRefusedMoves << " times in the last 5 s, last " << why << " (to "
                                     << static_cast<int>(to.x()) << ", " << static_cast<int>(to.y()) << ", "
                                     << static_cast<int>(to.z()) << "; " << static_cast<int>(
                                            (to - player.mLastReported.value_or(body.getRefData().getPosition().asVec3())).length())
                                     << " units, " << static_cast<int>(player.mMoveBudget) << " allowed at "
                                     << static_cast<int>(speed) << " a second)";
                    player.mRefusedMoves = 0;
                    player.mRefusedLogged = now;
                }
                player.mLastReported.reset();
                player.mGroundZ.reset();
                continue;
            }
            if (grounded)
                player.mGroundZ = to.z();
            player.mMoveBudget -= (to - player.mLastReported.value_or(body.getRefData().getPosition().asVec3())).length();
            if (to != body.getRefData().getPosition().asVec3())
                body = world.moveObject(body, to);
            player.mLastReported = to;
            player.mTookReport = true;
        }
    }

    NetServer::Player* NetServer::playerWithBody(const MWWorld::Ptr& actor)
    {
        for (auto& [connection, player] : mPlayers)
            if (player.mWelcomed && mBodies.find(player.mBody) == actor)
                return &player;
        return nullptr;
    }

    void NetServer::handleRest(Net::ConnectionId connection, Player& player, const Protocol::Rest& rest)
    {
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        if (body.isEmpty() || !player.mStory || player.mJailAt)
            return;
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        MWWorld::ESMStore& store = world.getStore();
        MWMechanics::NpcStats& stats = body.getClass().getNpcStats(body);
        if (stats.isDead())
            return;
        NoticeCapture notices(player.mNotices, player.mChoices);
        StoryScope scope(mStories.mEnvironment, *player.mStory, body);

        // As the vanilla rest window: not under water, in the air (unless a bed), or near enemies
        const auto now = std::chrono::steady_clock::now();
        const bool bed = player.mRestBed && now - player.mRestBed->second < std::chrono::minutes(2)
            && !MWBase::Environment::get().getWorldModel()->getPtr(player.mRestBed->first).isEmpty();
        const osg::Vec3f position = body.getRefData().getPosition().asVec3();
        if (world.isUnderwater(body.getCell(), position) || world.isWalkingOnWater(body)
            || (!bed && (world.isFlying(body) || !world.isOnGround(body))))
        {
            player.mNotices.push_back("#{sNotifyMessage1}");
            return;
        }
        if (!foesOf(body).empty())
        {
            player.mNotices.push_back("#{sNotifyMessage2}");
            return;
        }
        // Sleep where the rest window allows it or in a bed, else wait
        const bool sleep
            = rest.mSleep != 0 && (bed || (!body.getCell()->getCell()->noSleep() && !stats.isWerewolf()));
        const int hours = std::clamp<int>(rest.mHours, 1, 24);

        // Vanilla roll for being woken by the region's creatures
        int interruptAt = -1;
        ESM::RefId sleepList;
        if (sleep && body.getCell()->isExterior())
        {
            const ESM::RefId& regionId = body.getCell()->getCell()->getRegion();
            const ESM::Region* region = regionId.empty() ? nullptr : store.get<ESM::Region>().search(regionId);
            if (region != nullptr && !region->mSleepList.empty())
            {
                const int x = Misc::Rng::rollDice(hours, world.getPrng());
                const float fSleepRandMod = store.get<ESM::GameSetting>().find("fSleepRandMod")->mValue.getFloat();
                if (x < fSleepRandMod * hours)
                {
                    const float fSleepRestMod = store.get<ESM::GameSetting>().find("fSleepRestMod")->mValue.getFloat();
                    const int remaining = static_cast<int>(fSleepRestMod * hours);
                    if (remaining != 0)
                    {
                        interruptAt = hours - remaining;
                        sleepList = region->mSleepList;
                    }
                }
            }
        }
        const int rested = interruptAt != -1 ? interruptAt : hours;

        // Hour by hour as the engine's time advancer: rest restores and spells tick
        MWBase::MechanicsManager& mechanics = *MWBase::Environment::get().getMechanicsManager();
        const float timeScale = world.getTimeManager()->getGameTimeScale();
        const float hourSeconds = timeScale != 0.f ? 3600.f / timeScale : 3600.f;
        for (int hour = 0; hour < rested; ++hour)
        {
            mechanics.restoreDynamicStats(body, 1, sleep);
            stats.getActiveSpells().update(body, hourSeconds);
        }
        Log(Debug::Info) << "Rest: " << player.mName << (sleep ? " sleeps " : " waits ") << rested << " of " << hours
                         << " hours" << (bed ? " in a bed" : "") << "; health " << stats.getHealth().getCurrent() << " of "
                         << stats.getHealth().getModified() << ", magicka " << stats.getMagicka().getCurrent() << " of "
                         << stats.getMagicka().getModified();

        if (interruptAt != -1)
        {
            // As vanilla: up to iNumberCreatures from the region's list, by the sleeper
            player.mNotices.push_back("#{sSleepInterrupt}");
            const ESM::CreatureLevList* list = store.get<ESM::CreatureLevList>().search(sleepList);
            const int iNumberCreatures = store.get<ESM::GameSetting>().find("iNumberCreatures")->mValue.getInteger();
            const int count = list != nullptr ? 1 + Misc::Rng::rollDice(iNumberCreatures, world.getPrng()) : 0;
            for (int i = 0; i < count; ++i)
            {
                const ESM::RefId creature = MWMechanics::getLevelledItem(list, true, world.getPrng());
                if (creature.empty())
                    continue;
                MWWorld::ManualRef ref(store, creature, 1);
                const MWWorld::Ptr placed = world.safePlaceObject(ref.getPtr(), body, body.getCell(), 0, 220.f);
                Log(Debug::Info) << "Rest: " << player.mName << " is woken by " << placed.getCellRef().getRefId();
            }
        }

        // A level-up due after sleeping through: the client opens the level-up window once the screen clears
        Protocol::Rested done;
        done.mHours = static_cast<std::uint8_t>(std::max(1, rested));
        if (interruptAt == -1 && sleep
            && stats.getLevelProgress() >= store.get<ESM::GameSetting>().find("iLevelUpTotal")->mValue.getInteger())
        {
            Log(Debug::Info) << "Rest: " << player.mName << " may level up";
            done.mLevelUp = 1;
        }
        send(connection, done, Net::Delivery::Reliable);
    }

    void NetServer::handleLevelUp(Player& player, const Protocol::LevelUp& levelUp)
    {
        const MWWorld::Ptr body = mBodies.find(player.mBody);
        if (body.isEmpty())
            return;
        const MWWorld::ESMStore& store = *MWBase::Environment::get().getESMStore();
        MWMechanics::NpcStats& stats = body.getClass().getNpcStats(body);
        if (stats.getLevelProgress() < store.get<ESM::GameSetting>().find("iLevelUpTotal")->mValue.getInteger())
            return;
        // As the vanilla level-up window: three distinct attributes below 100, if available
        std::size_t open = 0;
        for (const ESM::Attribute& attribute : store.get<ESM::Attribute>())
            open += stats.getAttribute(attribute.mId).getBase() < 100 ? 1 : 0;
        const std::size_t coins = std::min<std::size_t>(3, open);
        std::vector<ESM::RefId> chosen;
        for (const std::string& id : levelUp.mAttributes)
        {
            const ESM::RefId attribute = ESM::RefId::deserializeText(id);
            if (store.get<ESM::Attribute>().search(attribute) == nullptr
                || std::find(chosen.begin(), chosen.end(), attribute) != chosen.end()
                || stats.getAttribute(attribute).getBase() >= 100)
                return;
            chosen.push_back(attribute);
        }
        if (chosen.size() != coins)
            return;
        for (const ESM::RefId& id : chosen)
        {
            MWMechanics::AttributeValue attribute = stats.getAttribute(id);
            attribute.setBase(std::min(100.f, attribute.getBase() + stats.getLevelupAttributeMultiplier(id)));
            stats.setAttribute(id, attribute);
        }
        stats.levelUp();
        Log(Debug::Info) << "Rest: " << player.mName << " is now level " << stats.getLevel();
    }

    const Towns& NetServer::towns() const
    {
        if (!mTowns)
        {
            mTowns = std::make_unique<Towns>(*MWBase::Environment::get().getESMStore());
            std::string names;
            for (const Town& town : mTowns->all())
                names += (names.empty() ? "" : ", ") + town.mName;
            Log(Debug::Info) << "Respawn: " << mTowns->all().size() << " towns to wake in: " << names;
        }
        return *mTowns;
    }

    NetServer::WakePlace NetServer::wakePlace(const Player& player, const MWWorld::Ptr& body) const
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        WakePlace wake;
        static const int wantedBounty = MWBase::Environment::get()
                                            .getESMStore()
                                            ->get<ESM::GameSetting>()
                                            .find("iCrimeThreshold")
                                            ->mValue.getInteger();
        const bool wanted = body.getClass().getNpcStats(body).getBounty() >= wantedBounty;
        // Inside, from where its door out leads: the character may never have been outside
        const std::optional<osg::Vec3f> from = body.getCell()->isExterior()
            ? std::optional<osg::Vec3f>(body.getRefData().getPosition().asVec3())
            : exteriorExit(*body.getCell());
        if (from && (!body.getCell()->isExterior()
                || body.getCell()->getCell()->getWorldSpace() == ESM::Cell::sDefaultWorldspaceId))
        {
            // Only a town it has been to, as its map marks them; with none, the nearest
            const osg::Vec2f at(from->x(), from->y());
            Towns::Nearest nearest = towns().nearest(at, [&](const Town& town) {
                return std::any_of(town.mCells.begin(), town.mCells.end(),
                    [&](const std::pair<int, int>& cell) { return player.mFound.contains(cell); });
            });
            wake.mFound = nearest.mTown != nullptr;
            if (!wake.mFound)
                nearest = towns().nearest(at);
            if (nearest.mTown != nullptr)
            {
                wake.mTown = nearest.mTown->mName;
                wake.mCentre = nearest.mTown->mCentre;
                const osg::Vec3f flat(nearest.mPoint.x(), nearest.mPoint.y(), 0.f);
                wake.mAnchor = osg::Vec3f(nearest.mPoint.x(), nearest.mPoint.y(),
                    world.getTerrainHeightAt(flat, ESM::Cell::sDefaultWorldspaceId) + 64.f);
                // Guards would arrest or attack it on sight; people in town would attack it, like crime
                // witnesses (creatures are avoided in town)
                if (!wanted)
                    for (const auto& [where, reach] : activeHostiles(body, player.mStory.get(), true))
                        if ((where - nearest.mPoint).length() < reach - respawnHostileMargin)
                            wake.mHostileNear = true;
                wake.mOutside = wanted || wake.mHostileNear;
                wake.mInTown = !wake.mOutside;
                return wake;
            }
        }
        // No way out to a town (Mournhold): nearer of the closest Temple and Imperial Cult markers
        const osg::Vec3f markerFrom = from.value_or(player.mLastExterior);
        float bestDistance = std::numeric_limits<float>::max();
        for (const std::string_view id : { "templemarker", "divinemarker" })
        {
            const MWWorld::ConstPtr marker = world.getClosestMarker(body, ESM::RefId::stringRefId(id));
            if (marker.isEmpty())
                continue;
            // A marker found inside, through doors, is nearer than any outside.
            const float distance = marker.mCell->isExterior()
                ? (marker.getRefData().getPosition().asVec3() - markerFrom).length()
                : 0.f;
            if (distance < bestDistance)
            {
                bestDistance = distance;
                wake.mMarker = marker;
            }
        }
        return wake;
    }

    void NetServer::respawnDead()
    {
        moveToPrisons();
        const auto now = std::chrono::steady_clock::now();
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        for (auto& [connection, player] : mPlayers)
        {
            if (!player.mWelcomed)
                continue;
            const MWWorld::Ptr body = mBodies.find(player.mBody);
            if (body.isEmpty())
                continue;
            const osg::Vec3f position = body.getRefData().getPosition().asVec3();
            if (body.getCell()->isExterior())
            {
                player.mLastExterior = position;
                // As the client's map marks a named cell it enters
                const MWWorld::Cell& cell = *body.getCell()->getCell();
                if (!cell.getNameId().empty() && cell.getWorldSpace() == ESM::Cell::sDefaultWorldspaceId
                    && player.mFound.insert({ cell.getGridX(), cell.getGridY() }).second)
                    Log(Debug::Info) << "Network: " << player.mName << " finds " << cell.getNameId();
            }
            if (!body.getClass().getCreatureStats(body).isDead())
            {
                player.mDiedAt.reset();
                // For the log
                std::set<std::uint64_t> foes;
                for (const MWWorld::Ptr& foe : foesOf(body))
                {
                    const std::uint64_t key = refKey(foe.getCellRef().getRefNum());
                    foes.insert(key);
                    if (!player.mFoes.contains(key))
                        Log(Debug::Info) << "Network: " << describeFoe(player, body, foe) << ", fights "
                                         << player.mName;
                }
                player.mFoes = std::move(foes);
                continue;
            }
            if (!player.mDiedAt)
            {
                player.mDiedAt = now;
                std::string foes;
                for (const MWWorld::Ptr& foe : foesOf(body))
                    foes += (foes.empty() ? "" : ", ") + describeFoe(player, body, foe);
                player.mFoes.clear();
                Log(Debug::Info) << "Network: " << player.mName << " died"
                                 << (foes.empty() ? std::string() : "; fighting them: " + foes);
                // Decided as the respawn below decides it
                const WakePlace wake = wakePlace(player, body);
                player.mNotices.push_back(wake.mHostileNear
                        ? "You have died. Those who would attack you are in " + wake.mTown
                            + "; you will wake in the wilds outside it."
                        : wake.mOutside
                        ? "You have died. With a price on your head, you will wake in the wilds outside " + wake.mTown
                            + "."
                        : wake.mInTown ? "You have died. You will wake in " + wake.mTown + "."
                        : wake.mMarker.isEmpty() ? std::string("You have died. You will wake where you fell.")
                                                 : std::string("You have died. You will wake at the nearest temple or shrine."));
                continue;
            }
            if (now - *player.mDiedAt < respawnDelay)
                continue;

            // Dead at the town until its cells load; outside, away from the guards
            if (player.mTownRespawn)
            {
                Player::TownRespawn& outside = *player.mTownRespawn;
                const bool waited = now - outside.mSince >= respawnOutsideWait;
                MWWorld::WorldModel& model = *MWBase::Environment::get().getWorldModel();
                const auto cellAt = [&](const ESM::Position& at) {
                    return model
                        .getExterior(ESM::positionToExteriorCellLocation(
                            at.pos[0], at.pos[1], ESM::Cell::sDefaultWorldspaceId))
                        .getCell()
                        ->getId();
                };
                // First count the guards and aim past their sight; moving the dead body there loads the cells
                if (!outside.mAimed)
                {
                    if (!cellsReadyAround(outside.mAnchor) && !waited)
                        continue;
                    outside.mAimed = true;
                    if (outside.mOutside)
                    {
                        outside.mGuards = activeGuards();
                        outside.mAim = aimOutsideTown(outside);
                    }
                    if (outside.mAim && !cellsReadyAround(*outside.mAim) && !waited)
                    {
                        ESM::Position at{};
                        at.pos[0] = outside.mAim->x();
                        at.pos[1] = outside.mAim->y();
                        at.pos[2] = outside.mAim->z();
                        MWWorld::ActionTeleport(cellAt(at), at, false).execute(body);
                        continue;
                    }
                }
                const osg::Vec3f around = outside.mAim.value_or(outside.mAnchor);
                if (!cellsReadyAround(around) && !waited)
                    continue;
                float nearestGuard = 0.f;
                std::string nearestHostile;
                const std::optional<ESM::Position> spot
                    = spotForTownRespawn(player, body, outside, around, nearestGuard, nearestHostile);
                const std::string town = outside.mTown;
                const osg::Vec3f anchor = outside.mAnchor;
                const osg::Vec2f centre = outside.mCentre;
                const bool inTown = !outside.mOutside;
                player.mTownRespawn.reset();
                MWBase::Environment::get().getMechanicsManager()->resurrect(body);
                player.mDiedAt.reset();
                if (!spot)
                {
                    ESM::Position at{};
                    at.pos[0] = anchor.x();
                    at.pos[1] = anchor.y();
                    at.pos[2] = anchor.z();
                    at.rot[2] = std::atan2(centre.x() - anchor.x(), centre.y() - anchor.y());
                    MWWorld::ActionTeleport(cellAt(at), at, false).execute(body);
                    Log(Debug::Warning) << (inTown ? "Network: no spot in " : "Crime: no spot outside ") << town
                                        << " for " << player.mName << "; respawned at the town's nearest point";
                    continue;
                }
                const ESM::RefId cell = cellAt(*spot);
                MWWorld::ActionTeleport(cell, *spot, false).execute(body);
                if (inTown)
                {
                    Log(Debug::Info) << "Network: " << player.mName << " respawned in " << town << " at ("
                                     << static_cast<int>(spot->pos[0]) << ", " << static_cast<int>(spot->pos[1])
                                     << ", " << static_cast<int>(spot->pos[2]) << ") in " << cell
                                     << (nearestHostile.empty() ? std::string() : ", " + nearestHostile);
                    continue;
                }
                Log(Debug::Info) << "Crime: " << player.mName << " respawned outside " << town << " at ("
                                 << static_cast<int>(spot->pos[0]) << ", " << static_cast<int>(spot->pos[1]) << ", "
                                 << static_cast<int>(spot->pos[2]) << ") in " << cell << ", "
                                 << static_cast<int>(nearestGuard) << " units from the nearest guard"
                                 << (nearestHostile.empty() ? std::string() : ", " + nearestHostile);
                continue;
            }

            const WakePlace wake = wakePlace(player, body);
            const MWWorld::ConstPtr& best = wake.mMarker;
            if (wake.mInTown || wake.mOutside)
            {
                Player::TownRespawn respawn;
                respawn.mAnchor = wake.mAnchor;
                respawn.mTown = wake.mTown;
                respawn.mCentre = wake.mCentre;
                respawn.mSince = now;
                respawn.mOutside = wake.mOutside;
                player.mTownRespawn = std::move(respawn);
                // The dead body goes first, which loads the town
                ESM::Position at{};
                at.pos[0] = wake.mAnchor.x();
                at.pos[1] = wake.mAnchor.y();
                at.pos[2] = wake.mAnchor.z();
                const ESM::ExteriorCellLocation location = ESM::positionToExteriorCellLocation(
                    at.pos[0], at.pos[1], ESM::Cell::sDefaultWorldspaceId);
                MWWorld::ActionTeleport(
                    MWBase::Environment::get().getWorldModel()->getExterior(location).getCell()->getId(), at, false)
                    .execute(body);
                Log(Debug::Info) << "Network: " << player.mName << " wakes "
                                 << (wake.mOutside ? "outside " : "in ") << wake.mTown
                                 << (wake.mFound ? ", the nearest town it has found"
                                                 : ", the nearest town; it has found none");
                if (wake.mOutside)
                    Log(Debug::Info) << "Crime: " << player.mName
                                     << (wake.mHostileNear ? " died with hostiles in reach in town (bounty "
                                                           : " died wanted (bounty ")
                                     << body.getClass().getNpcStats(body).getBounty() << "); comes back outside "
                                     << wake.mTown;
                continue;
            }
            MWBase::Environment::get().getMechanicsManager()->resurrect(body);
            player.mDiedAt.reset();
            if (best.isEmpty())
            {
                Log(Debug::Warning) << "Network: no temple marker for " << player.mName << "; respawned in place";
                continue;
            }
            MWWorld::ActionTeleport(best.mCell->getCell()->getId(), best.getRefData().getPosition(), false).execute(body);
            Log(Debug::Info) << "Network: " << player.mName << " respawned at " << best.getCellRef().getRefId() << " in "
                             << best.mCell->getCell()->getId();
        }
    }

    namespace
    {
        // The marker's cell plus neighbours with the same name; the wilderness has no names
        std::set<std::pair<int, int>> townCellsAt(const osg::Vec3f& marker)
        {
            const MWWorld::Store<ESM::Cell>& cells = MWBase::Environment::get().getESMStore()->get<ESM::Cell>();
            const ESM::ExteriorCellLocation start
                = ESM::positionToExteriorCellLocation(marker.x(), marker.y(), ESM::Cell::sDefaultWorldspaceId);
            const ESM::Cell* first = cells.search(start.mX, start.mY);
            const std::string town = first == nullptr ? std::string() : first->mName;
            std::set<std::pair<int, int>> townCells{ { start.mX, start.mY } };
            std::vector<std::pair<int, int>> open{ { start.mX, start.mY } };
            while (!town.empty() && !open.empty())
            {
                const auto [x, y] = open.back();
                open.pop_back();
                for (int dx = -1; dx <= 1; ++dx)
                    for (int dy = -1; dy <= 1; ++dy)
                    {
                        const std::pair<int, int> next{ x + dx, y + dy };
                        const ESM::Cell* cell = cells.search(next.first, next.second);
                        if (std::abs(next.first - start.mX) > 4 || std::abs(next.second - start.mY) > 4
                            || townCells.contains(next) || cell == nullptr
                            || !Misc::StringUtils::ciEqual(cell->mName, town))
                            continue;
                        townCells.insert(next);
                        open.push_back(next);
                    }
            }
            return townCells;
        }

        // In the content (not open sea), unnamed, not the town's
        bool isWild(int x, int y, const std::set<std::pair<int, int>>& town)
        {
            const ESM::Cell* cell = MWBase::Environment::get().getESMStore()->get<ESM::Cell>().search(x, y);
            return cell != nullptr && cell->mName.empty() && !town.contains({ x, y });
        }

        float nearestOf(const std::vector<osg::Vec3f>& guards, const osg::Vec2f& point)
        {
            float nearest = std::numeric_limits<float>::max();
            for (const osg::Vec3f& guard : guards)
                nearest = std::min(nearest, (osg::Vec2f(guard.x(), guard.y()) - point).length());
            return nearest;
        }
    }

    bool NetServer::cellsReadyAround(const osg::Vec3f& at) const
    {
        const ESM::RefId worldspace = ESM::Cell::sDefaultWorldspaceId;
        const MWWorld::Store<ESM::Cell>& cells = MWBase::Environment::get().getESMStore()->get<ESM::Cell>();
        MWWorld::WorldModel& model = *MWBase::Environment::get().getWorldModel();
        MWWorld::Scene& scene = *MWBase::Environment::get().getWorldScene();
        const ESM::ExteriorCellLocation start = ESM::positionToExteriorCellLocation(at.x(), at.y(), worldspace);
        for (int dx = -1; dx <= 1; ++dx)
            for (int dy = -1; dy <= 1; ++dy)
                if (cells.search(start.mX + dx, start.mY + dy) != nullptr
                    && !scene.isCellActive(model.getExterior({ start.mX + dx, start.mY + dy, worldspace }, false)))
                    return false;
        return true;
    }

    std::vector<osg::Vec3f> NetServer::activeGuards() const
    {
        std::vector<osg::Vec3f> guards;
        for (MWWorld::CellStore* cell : MWBase::Environment::get().getWorldScene()->getActiveCells())
            cell->forEachType<ESM::NPC>([&](const MWWorld::Ptr& npc) {
                if (npc.getRefData().isEnabled() && !npc.mRef->isDeleted() && npc.getClass().isClass(npc, "Guard")
                    && !npc.getClass().getCreatureStats(npc).isDead())
                    guards.push_back(npc.getRefData().getPosition().asVec3());
                return true;
            });
        return guards;
    }

    void NetServer::limitChases()
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        MWWorld::Scene& scene = *MWBase::Environment::get().getWorldScene();
        MWWorld::WorldModel& model = *MWBase::Environment::get().getWorldModel();
        const auto wayBack = [](const MWMechanics::AiSequence& ai) -> std::optional<osg::Vec3f> {
            for (const auto& package : ai)
                if (package->getTypeId() == MWMechanics::AiPackageTypeId::InternalTravel)
                    return package->getDestination();
            return std::nullopt;
        };
        const auto flat = [](const osg::Vec3f& a, const osg::Vec3f& b) {
            return osg::Vec2f(a.x() - b.x(), a.y() - b.y()).length();
        };
        // Evade: restore health, magicka and fatigue every tick on the way back so hits don't stick
        const auto makeWhole = [](const MWWorld::Ptr& actor) {
            MWMechanics::CreatureStats& stats = actor.getClass().getCreatureStats(actor);
            float lostHealth = 0.f;
            for (int index = 0; index < 3; ++index)
            {
                MWMechanics::DynamicStat<float> stat = stats.getDynamic(index);
                if (stat.getCurrent() >= stat.getModified())
                    continue;
                if (index == 0)
                    lostHealth = stat.getModified() - stat.getCurrent();
                stat.setCurrent(stat.getModified());
                stats.setDynamic(index, stat);
            }
            return lostHealth;
        };

        // Exterior active cells only
        for (MWWorld::CellStore* cell : scene.getActiveCells())
        {
            if (!cell->isExterior())
                continue; // interiors stay vanilla: chase until the player leaves the cell
            const auto judge = [&](const MWWorld::Ptr& actor) {
                const ESM::RefNum refNum = actor.getCellRef().getRefNum();
                if (!refNum.isSet() || world.isRemotePlayer(actor) || actor.getClass().getCreatureStats(actor).isDead())
                    return true;
                MWMechanics::AiSequence& ai = actor.getClass().getCreatureStats(actor).getAiSequence();
                const std::optional<osg::Vec3f> travel = wayBack(ai);
                const auto returning = mReturning.find(refNum);
                // Home is kept here once away; the engine's way back may be dropped or be one leg
                const std::optional<osg::Vec3f> home = returning != mReturning.end()
                    ? std::optional<osg::Vec3f>(returning->second.mHome)
                    : travel;
                if (!home)
                    return true;
                const osg::Vec3f position = actor.getRefData().getPosition().asVec3();
                const float away = flat(position, *home);
                if (away <= chaseAway)
                {
                    if (returning != mReturning.end())
                        mReturning.erase(returning); // back
                    return true;
                }
                const bool fighting = ai.isInCombat() || ai.isInPursuit();
                // With evade, fleeing actors aren't limited, so the limit can't save them from their killer
                if (fighting && away > chaseLimit && !(mSettings.mChaseEvade && ai.isFleeing()))
                {
                    const bool again = returning != mReturning.end() && returning->second.mGaveUp;
                    ai.stopCombat();
                    ai.stopPursuit();
                    mReturning[refNum] = Returning{ *home, true };
                    if (mSettings.mChaseEvade)
                        makeWhole(actor);
                    if (!again)
                        Log(Debug::Info) << "Chase: " << actor.getCellRef().getRefId() << " gives up "
                                         << static_cast<int>(away) << " units from where it started; walks back"
                                         << (mSettings.mChaseEvade ? " (evades)" : "");
                }
                else if (returning == mReturning.end())
                    mReturning[refNum] = Returning{ *home, false };
                else if (mSettings.mChaseEvade && returning->second.mGaveUp)
                {
                    if (const float lost = makeWhole(actor); lost >= 1.f)
                        Log(Debug::Info) << "Chase: " << actor.getCellRef().getRefId() << " shrugs off "
                                         << static_cast<int>(lost) << " damage on its way back";
                }
                // The engine drops a way back beyond the travel limit (7168, as vanilla); walk it in legs
                if (!ai.isInCombat() && !ai.isInPursuit() && !wayBack(ai))
                {
                    const osg::Vec3f toHome = *home - position;
                    const osg::Vec3f leg = away <= chaseLeg ? *home : position + toHome * (chaseLeg / toHome.length());
                    ai.stack(MWMechanics::AiInternalTravel(leg.x(), leg.y(), leg.z()), actor, false);
                }
                return true;
            };
            cell->forEachType<ESM::NPC>(judge);
            cell->forEachType<ESM::Creature>(judge);
        }

        // Cell unloaded on the way back: put it home as if it had walked
        for (auto it = mReturning.begin(); it != mReturning.end();)
        {
            const MWWorld::Ptr actor = model.getPtr(it->first);
            if (actor.isEmpty() || !actor.isInCell() || actor.getClass().getCreatureStats(actor).isDead()
                || !actor.getCell()->isExterior())
            {
                Log(Debug::Info) << "Chase: " << (actor.isEmpty() ? std::string("an actor") : actor.getCellRef().getRefId().toDebugString())
                                 << " no longer returns ("
                                 << (actor.isEmpty() ? "gone" : !actor.isInCell() ? "not in a cell"
                                         : actor.getClass().getCreatureStats(actor).isDead() ? "dead" : "inside")
                                 << ")";
                it = mReturning.erase(it);
                continue;
            }
            if (scene.isCellActive(*actor.getCell()))
            {
                ++it;
                continue;
            }
            const osg::Vec3f home = it->second.mHome;
            it = mReturning.erase(it);
            MWWorld::CellStore* from = actor.getCell();
            MWWorld::CellStore& to = model.getExterior(
                ESM::positionToExteriorCellLocation(home.x(), home.y(), from->getCell()->getWorldSpace()));
            if (&to != from && to.getState() != MWWorld::CellStore::State_Loaded)
            {
                Log(Debug::Info) << "Chase: " << actor.getCellRef().getRefId() << " stays in " << from->getCell()->getId()
                                 << " (its home cell is not in memory)";
                continue; // home not in memory: it stays, as vanilla
            }
            const osg::Vec3f left = actor.getRefData().getPosition().asVec3();
            MWMechanics::AiSequence& ai = actor.getClass().getCreatureStats(actor).getAiSequence();
            ai.stopCombat();
            ai.stopPursuit();
            ai.removePackagesById(MWMechanics::AiPackageTypeId::InternalTravel);
            const MWWorld::Ptr moved = world.moveObject(actor, &to, home);
            mReleasedCells.push_back(from);
            if (&to != from)
                mReleasedCells.push_back(&to);
            Log(Debug::Info) << "Chase: " << moved.getCellRef().getRefId() << " was left "
                             << static_cast<int>(flat(left, home)) << " units away from home in "
                             << from->getCell()->getId() << "; put back in " << to.getCell()->getId();
        }
    }

    std::vector<std::pair<osg::Vec2f, float>> NetServer::activeHostiles(
        const MWWorld::Ptr& body, Story* story, bool npcsOnly) const
    {
        // As vanilla isAggressive: Fight plus iFightDistanceBase minus fFightDistanceMultiplier per unit
        // reaches 100 (NPC disposition taken as neutral). Nothing beyond the processing range.
        const MWWorld::Store<ESM::GameSetting>& settings
            = MWBase::Environment::get().getESMStore()->get<ESM::GameSetting>();
        static const float distanceBase
            = static_cast<float>(settings.find("iFightDistanceBase")->mValue.getInteger());
        static const float distanceMult = settings.find("fFightDistanceMultiplier")->mValue.getFloat();
        const float processingRange = static_cast<float>(::Settings::game().mActorsProcessingRange);
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        std::vector<std::pair<osg::Vec2f, float>> hostiles;
        const auto judge = [&](const MWWorld::Ptr& actor) {
            if (!actor.getRefData().isEnabled() || actor.mRef->isDeleted() || world.isRemotePlayer(actor)
                || actor.getClass().getCreatureStats(actor).isDead()
                || (actor.getClass().isNpc() && actor.getClass().isClass(actor, "Guard")))
                return true;
            int fightRating
                = actor.getClass().getCreatureStats(actor).getAiSetting(MWMechanics::AiSetting::Fight).getModified();
            // The character's own: a crime's witnesses hold it against this one alone
            if (story != nullptr && !body.isEmpty())
            {
                int disposition = 50;
                story->relation(actor, body, disposition, fightRating);
            }
            const float fight = static_cast<float>(fightRating);
            const float reach = distanceMult > 0.f ? (fight + distanceBase - 100.f) / distanceMult : processingRange;
            if (reach <= 0.f)
                return true;
            const osg::Vec3f at = actor.getRefData().getPosition().asVec3();
            // With room for it to wander or come looking.
            hostiles.emplace_back(osg::Vec2f(at.x(), at.y()), std::min(reach, processingRange) + respawnHostileMargin);
            return true;
        };
        for (MWWorld::CellStore* cell : MWBase::Environment::get().getWorldScene()->getActiveCells())
        {
            cell->forEachType<ESM::NPC>(judge);
            if (!npcsOnly)
                cell->forEachType<ESM::Creature>(judge);
        }
        return hostiles;
    }

    std::optional<osg::Vec3f> NetServer::aimOutsideTown(const Player::TownRespawn& respawn) const
    {
        const ESM::RefId worldspace = ESM::Cell::sDefaultWorldspaceId;
        const float cellSize = static_cast<float>(ESM::getCellSize(worldspace));
        const std::set<std::pair<int, int>> town = townCellsAt(respawn.mAnchor);
        const osg::Vec2f from(respawn.mAnchor.x(), respawn.mAnchor.y());
        // Wilderness cells up to three from the town's.
        std::set<std::pair<int, int>> around;
        for (const auto& [x, y] : town)
            for (int dx = -3; dx <= 3; ++dx)
                for (int dy = -3; dy <= 3; ++dy)
                    if (isWild(x + dx, y + dy, town))
                        around.insert({ x + dx, y + dy });
        std::optional<osg::Vec2f> best;
        for (const auto& [x, y] : around)
        {
            const osg::Vec2f corner = ESM::indexToPosition({ x, y, worldspace }, false);
            constexpr int steps = 8;
            for (int i = 0; i < steps; ++i)
                for (int j = 0; j < steps; ++j)
                {
                    const osg::Vec2f point
                        = corner + osg::Vec2f((i + 0.5f) * cellSize / steps, (j + 0.5f) * cellSize / steps);
                    if (nearestOf(respawn.mGuards, point) < respawnGuardClearance)
                        continue;
                    if (best && (point - from).length2() >= (*best - from).length2())
                        continue;
                    // Not out at sea (Seyda Neen): the spot is looked for around it
                    const osg::Vec3f flat(point.x(), point.y(), 0.f);
                    if (MWBase::Environment::get().getWorld()->getTerrainHeightAt(flat, worldspace) < 48.f)
                        continue;
                    best = point;
                }
        }
        if (!best)
            return std::nullopt;
        const osg::Vec3f flat(best->x(), best->y(), 0.f);
        return osg::Vec3f(best->x(), best->y(),
            MWBase::Environment::get().getWorld()->getTerrainHeightAt(flat, worldspace) + 64.f);
    }

    std::optional<ESM::Position> NetServer::spotForTownRespawn(const Player& player, const MWWorld::Ptr& body,
        const Player::TownRespawn& respawn, const osg::Vec3f& around, float& nearestGuard,
        std::string& nearestHostile) const
    {
        const ESM::RefId worldspace = ESM::Cell::sDefaultWorldspaceId;
        MWWorld::WorldModel& model = *MWBase::Environment::get().getWorldModel();
        MWWorld::Scene& scene = *MWBase::Environment::get().getWorldScene();
        const osg::Vec3f& marker = respawn.mAnchor;
        const std::set<std::pair<int, int>> town = townCellsAt(marker);

        // Grid points in the loaded town or wilderness cells, nearest the anchor first
        const float cellSize = static_cast<float>(ESM::getCellSize(worldspace));
        const ESM::ExteriorCellLocation centre
            = ESM::positionToExteriorCellLocation(around.x(), around.y(), worldspace);
        std::vector<osg::Vec2f> points;
        for (int dx = -1; dx <= 1; ++dx)
            for (int dy = -1; dy <= 1; ++dy)
            {
                const int x = centre.mX + dx;
                const int y = centre.mY + dy;
                const bool wanted = respawn.mOutside ? isWild(x, y, town) : town.contains({ x, y });
                if (!wanted || !scene.isCellActive(model.getExterior({ x, y, worldspace }, false)))
                    continue;
                const osg::Vec2f corner = ESM::indexToPosition({ x, y, worldspace }, false);
                constexpr int steps = 12;
                for (int i = 0; i < steps; ++i)
                    for (int j = 0; j < steps; ++j)
                        points.push_back(
                            corner + osg::Vec2f((i + 0.5f) * cellSize / steps, (j + 0.5f) * cellSize / steps));
            }
        const osg::Vec2f from(marker.x(), marker.y());
        std::sort(points.begin(), points.end(),
            [&](const osg::Vec2f& a, const osg::Vec2f& b) { return (a - from).length2() < (b - from).length2(); });

        // The town's guards as they were, and every guard in now.
        std::vector<osg::Vec3f> guards = respawn.mGuards;
        const std::vector<osg::Vec3f> here = activeGuards();
        guards.insert(guards.end(), here.begin(), here.end());
        // Nor on top of anything that would attack.
        const std::vector<std::pair<osg::Vec2f, float>> hostiles = activeHostiles(body, player.mStory.get());

        const MWPhysics::RayCastingInterface& rays = *MWBase::Environment::get().getWorld()->getRayCasting();
        const int solid
            = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap | MWPhysics::CollisionType_Door;
        // Pick at random among good spots near the nearest one so nobody camps it and two characters
        // don't land together; else the spot farthest from the guards.
        std::vector<std::pair<ESM::Position, float>> good;
        float firstGood = 0.f;
        std::optional<ESM::Position> farthest;
        float farthestGuard = 0.f;
        for (const osg::Vec2f& point : points)
        {
            if (!good.empty()
                && (good.size() >= respawnChoices || (point - from).length() > firstGood + respawnSpread))
                break;
            // In town the guards don't matter: it is not wanted
            const float guard
                = respawn.mOutside ? nearestOf(guards, point) : std::numeric_limits<float>::max();
            if (guard < respawnGuardClearance && (!good.empty() || (farthest && guard <= farthestGuard)))
                continue; // not far enough, and no better than what there is
            if (std::any_of(hostiles.begin(), hostiles.end(),
                    [&](const auto& hostile) { return (hostile.first - point).length() < hostile.second; }))
                continue;
            // A ray from high above must hit terrain first (no roof, rock or tree), above water, nearly level
            const MWPhysics::RayCastingResult top = rays.castRay(
                osg::Vec3f(point.x(), point.y(), 12000.f), osg::Vec3f(point.x(), point.y(), -4000.f), solid);
            const MWPhysics::RayCastingResult ground
                = rays.castRay(osg::Vec3f(point.x(), point.y(), 12000.f), osg::Vec3f(point.x(), point.y(), -4000.f),
                    MWPhysics::CollisionType_HeightMap);
            if (!top.mHit || !ground.mHit || std::abs(top.mHitPos.z() - ground.mHitPos.z()) > 8.f
                || top.mHitNormal.z() < 0.85f)
                continue;
            const osg::Vec3f at = top.mHitPos;
            MWWorld::CellStore& cell
                = model.getExterior(ESM::positionToExteriorCellLocation(at.x(), at.y(), worldspace), false);
            if (at.z() < cell.getWaterLevel() + 48.f)
                continue;
            // Room around it: nothing within a stride at waist height.
            bool cramped = false;
            for (int k = 0; k < 8 && !cramped; ++k)
            {
                const float angle = k * osg::PI_4;
                const osg::Vec3f waist = at + osg::Vec3f(0.f, 0.f, 64.f);
                cramped = rays.castRay(waist, waist + osg::Vec3f(std::cos(angle), std::sin(angle), 0.f) * 96.f, solid)
                              .mHit;
            }
            if (cramped)
                continue;
            ESM::Position position{};
            position.pos[0] = at.x();
            position.pos[1] = at.y();
            position.pos[2] = at.z() + 8.f;
            // Facing the town, not away from it
            position.rot[2] = std::atan2(respawn.mCentre.x() - at.x(), respawn.mCentre.y() - at.y());
            if (guard >= respawnGuardClearance)
            {
                if (good.empty())
                    firstGood = (point - from).length();
                good.emplace_back(position, guard);
                continue;
            }
            farthest = position;
            farthestGuard = guard;
        }
        if (!good.empty())
        {
            const auto& chosen
                = good[Misc::Rng::rollDice(static_cast<int>(good.size()), MWBase::Environment::get().getWorld()->getPrng())];
            farthest = chosen.first;
            farthestGuard = chosen.second;
        }
        nearestGuard = farthestGuard;
        nearestHostile.clear();
        if (farthest)
        {
            const osg::Vec2f at(farthest->pos[0], farthest->pos[1]);
            const std::pair<osg::Vec2f, float>* nearest = nullptr;
            for (const auto& hostile : hostiles)
                if (nearest == nullptr || (hostile.first - at).length2() < (nearest->first - at).length2())
                    nearest = &hostile;
            if (nearest != nullptr)
                nearestHostile = std::to_string(static_cast<int>((nearest->first - at).length()))
                    + " from the nearest hostile (reach " + std::to_string(static_cast<int>(nearest->second)) + ")";
        }
        return farthest;
    }

    void NetServer::sendSnapshots(std::uint32_t tick)
    {
        if (!mEndpoint || mPlayers.empty())
            return;
        // Scripts may have moved a body since the server phase; flag it as a teleport
        noticeTeleports();
        const MWWorld::Scene::CellStoreCollection& activeCells
            = MWBase::Environment::get().getWorldScene()->getActiveCells();
        // To those who see them, a few times a second
        std::vector<MWWorld::Ptr> moved;
        if (!mMovedObjects.empty() && tick % objectMovesEvery == 0)
        {
            MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
            for (const ESM::RefNum& refNum : mMovedObjects)
            {
                const MWWorld::Ptr ptr = worldModel.getPtr(refNum);
                if (!ptr.isEmpty() && ptr.isInCell() && !ptr.mRef->isDeleted())
                    moved.push_back(ptr);
            }
            mMovedObjects.clear();
        }

        for (auto& [connection, player] : mPlayers)
        {
            if (!player.mWelcomed)
                continue;
            const MWWorld::Ptr body = mBodies.find(player.mBody);
            if (body.isEmpty())
                continue;
            const std::optional<ESM::ExteriorCellLocation> center = mBodies.gridCenter(player.mBody);
            const osg::Vec3f position = body.getRefData().getPosition().asVec3();

            Protocol::Snapshot snapshot;
            snapshot.mTick = tick;
            // A body placed at the report matches the client after the previous input
            snapshot.mAckedInput = player.mInput.mSequence - (player.mTookReport ? 1 : 0);
            snapshot.mPosition = toWire(position);
            snapshot.mYaw = body.getRefData().getPosition().rot[2];
            if (!body.getCell()->isExterior())
                snapshot.mCell = body.getCell()->getCell()->getId().serializeText();
            snapshot.mTeleports = player.mTeleports;
            const MWMechanics::CreatureStats& bodyStats = body.getClass().getCreatureStats(body);
            snapshot.mStats = { bodyStats.getHealth().getCurrent(), bodyStats.getHealth().getModified(),
                bodyStats.getMagicka().getCurrent(), bodyStats.getMagicka().getModified(),
                bodyStats.getFatigue().getCurrent(), bodyStats.getFatigue().getModified() };
            snapshot.mDead = bodyStats.isDead() ? 1 : 0;
            snapshot.mReactions = static_cast<std::uint8_t>((bodyStats.getHitRecovery() ? Protocol::Input::sHit : 0)
                | (bodyStats.getKnockedDown() ? Protocol::Input::sKnockdown : 0));

            const auto addOther = [&](const Player& other) {
                const MWWorld::Ptr otherBody = mBodies.find(other.mBody);
                if (otherBody.isEmpty() || !inView(*otherBody.getCell(), body, center))
                    return;
                const MWMechanics::CreatureStats& otherStats = otherBody.getClass().getCreatureStats(otherBody);
                snapshot.mPlayers.push_back(Protocol::PlayerState{ other.mId,
                    toWire(otherBody.getRefData().getPosition().asVec3()), otherBody.getRefData().getPosition().rot[2],
                    other.mInput.mForward, other.mInput.mRight,
                    static_cast<std::uint8_t>((other.mInput.mFlags & ~(Protocol::Input::sJump | Protocol::Input::sDead))
                        | (other.mJumpedThisTick ? Protocol::Input::sJump : 0)
                        | (otherStats.isDead() ? Protocol::Input::sDead : 0)
                        | (otherStats.getHitRecovery() ? Protocol::Input::sHit : 0)
                        | (otherStats.getKnockedDown() ? Protocol::Input::sKnockdown : 0)),
                    static_cast<std::uint8_t>(otherStats.getDrawState()), healthOf(otherBody),
                    otherBody.getRefData().getPosition().rot[0], otherStats.getSpells().getSelectedSpell().serializeText(),
                    other.mAttacksDone });
            };
            for (const auto& [otherConnection, other] : mPlayers)
            {
                if (other.mWelcomed && otherConnection != connection)
                    addOther(other);
            }
            for (const auto& [name, lingering] : mLingering)
                addOther(lingering.mPlayer);

            // Content actors only; actors made at runtime don't exist on the client yet
            std::vector<MWWorld::Ptr> spawnedInView; // actors made at runtime, for introducing
            const auto addActor = [&](const MWWorld::Ptr& actor) {
                const ESM::RefNum refNum = actor.getCellRef().getRefNum();
                const bool spawned = !refNum.hasContentFile() && refNum.isSet() && !mBodies.isBody(refNum)
                    && !actor.mRef->isDeleted();
                if (spawned && actor.getRefData().isEnabled() && visibleFor(player, actor))
                    spawnedInView.push_back(actor);
                if ((refNum.hasContentFile() || spawned) && actor.getRefData().isEnabled() && visibleFor(player, actor)
                    && snapshot.mActors.size() < Protocol::maxSnapshotActors)
                    snapshot.mActors.push_back(Protocol::ActorState{ { refNum.mIndex, refNum.mContentFile },
                        toWire(actor.getRefData().getPosition().asVec3()), actor.getRefData().getPosition().rot[2],
                        healthOf(actor), animationFlagsOf(actor),
                        static_cast<std::uint8_t>(actor.getClass().getCreatureStats(actor).getDrawState()),
                        actor.getRefData().getPosition().rot[0],
                        actor.getClass().getCreatureStats(actor).getSpells().getSelectedSpell().serializeText(),
                        idleOf(actor) });
                return true;
            };
            const auto addDoor = [&](const MWWorld::Ptr& door) {
                const ESM::RefNum refNum = door.getCellRef().getRefNum();
                if (refNum.hasContentFile() && visibleFor(player, door) && snapshot.mDoors.size() < Protocol::maxSnapshotDoors)
                    snapshot.mDoors.push_back(Protocol::DoorState{ { refNum.mIndex, refNum.mContentFile },
                        static_cast<std::uint8_t>(door.getClass().getDoorState(door)),
                        door.getRefData().getPosition().rot[2] });
                return true;
            };
            const bool itemScan = ++player.mSnapshotsSinceItemScan >= 15;
            if (itemScan)
                player.mSnapshotsSinceItemScan = 0;
            // Dropped and placed items, and a story's own copies of things
            const auto placedItem = [&](const MWWorld::Ptr& ptr) {
                const ESM::RefNum refNum = ptr.getCellRef().getRefNum();
                return !refNum.hasContentFile() && refNum.isSet() && !ptr.mRef->isDeleted()
                    && ptr.getRefData().isEnabled() && !ptr.getClass().isActor() && visibleFor(player, ptr);
            };
            // Its story's lock, else the world's
            Protocol::LockStates lockChanges;
            const auto noteLock = [&](const MWWorld::Ptr& ptr) {
                if (ptr.getType() != ESM::Door::sRecordId && ptr.getType() != ESM::Container::sRecordId)
                    return;
                const ESM::RefNum refNum = ptr.getCellRef().getRefNum();
                if (!refNum.hasContentFile() || ptr.mRef->isDeleted())
                    return;
                std::pair<int, bool> lock{ ptr.getCellRef().getLockLevel(), ptr.getCellRef().isLocked() };
                if (player.mStory)
                {
                    const auto own = player.mStory->locks().find(refNum);
                    if (own != player.mStory->locks().end())
                        lock = { own->second.mLevel, own->second.mLocked };
                }
                // Disarmed or sprung traps are gone for everyone, like picked locks
                const bool disarmed = ptr.getCellRef().getTrap().empty() && !mLoot.contentTrap(refNum).empty();
                const std::tuple<int, bool, bool> state{ lock.first, lock.second, disarmed };
                const std::uint64_t key = refKey(refNum);
                const auto sent = player.mSentLocks.find(key);
                const std::pair<int, bool> content = mLoot.contentLock(refNum);
                const std::tuple<int, bool, bool> told = sent != player.mSentLocks.end()
                    ? sent->second
                    : std::tuple<int, bool, bool>{ content.first, content.second, false };
                if (told == state || lockChanges.mLocks.size() >= Protocol::maxPhaseObjects)
                    return;
                player.mSentLocks[key] = state;
                lockChanges.mLocks.push_back(Protocol::PhaseState::Lock{ toWireRefNum(refNum), lock.first,
                    static_cast<std::uint8_t>(lock.second ? 1 : 0), static_cast<std::uint8_t>(disarmed ? 1 : 0) });
            };
            std::set<const void*> inViewNow;
            Protocol::ObjectMoves objectMoves;
            Protocol::ObjectsRemoved removedInNewCells;
            std::vector<Protocol::ObjectPlaced> placedInNewCells;
            std::vector<Protocol::ActorEquipment> equipmentInNewCells;
            for (MWWorld::CellStore* cell : activeCells)
            {
                if (!inView(*cell, body, center))
                    continue;
                inViewNow.insert(cell);
                if (!player.mKnownCells.contains(cell))
                {
                    // New cell in view: tell the client which content objects are gone
                    cell->forEach(
                        [&](const MWWorld::Ptr& ptr) {
                            const ESM::RefNum refNum = ptr.getCellRef().getRefNum();
                            if (refNum.hasContentFile() && ptr.mRef->isDeleted()
                                && removedInNewCells.mObjects.size() < Protocol::maxRemovedObjects)
                                removedInNewCells.mObjects.push_back({ refNum.mIndex, refNum.mContentFile });
                            else if (placedItem(ptr))
                            {
                                player.mKnownSpawns.insert(refKey(refNum));
                                placedInNewCells.push_back(placedMessage(ptr)); // dropped and placed items
                            }
                            noteLock(ptr);
                            // Moved by scripts before this player came
                            if (movedFromContent(ptr) && visibleFor(player, ptr)
                                && objectMoves.mObjects.size() < Protocol::maxObjectMoves)
                                objectMoves.mObjects.push_back(objectMoveOf(ptr));
                            // Levelled items roll differently on the client
                            if (refNum.isSet() && !mBodies.isBody(refNum) && ptr.getType() == ESM::NPC::sRecordId
                                && !ptr.mRef->isDeleted())
                            {
                                std::vector<Protocol::InventoryItem> equipment = equipmentOf(ptr);
                                mActorEquipment[refKey(refNum)] = equipment;
                                equipmentInNewCells.push_back(
                                    Protocol::ActorEquipment{ toWireRefNum(refNum), std::move(equipment) });
                            }
                            return true;
                        },
                        true);
                }
                else if (itemScan)
                {
                    cell->forEach(
                        [&](const MWWorld::Ptr& ptr) {
                            if (placedItem(ptr) && player.mKnownSpawns.insert(refKey(ptr.getCellRef().getRefNum())).second)
                                placedInNewCells.push_back(placedMessage(ptr)); // placed while in view
                            noteLock(ptr); // unlocked (or locked) while in view
                            return true;
                        },
                        true);
                }
                cell->forEachType<ESM::NPC>(addActor);
                cell->forEachType<ESM::Creature>(addActor);
                cell->forEachType<ESM::Door>(addDoor);
            }

            // Runtime actors: introduced when first in view (the client makes its own copy), removed when gone
            for (const MWWorld::Ptr& actor : spawnedInView)
            {
                const ESM::RefNum refNum = actor.getCellRef().getRefNum();
                if (!player.mKnownSpawns.insert(refKey(refNum)).second)
                    continue;
                placedInNewCells.push_back(placedMessage(actor));
                if (actor.getType() == ESM::NPC::sRecordId)
                {
                    std::vector<Protocol::InventoryItem> equipment = equipmentOf(actor);
                    mActorEquipment[refKey(refNum)] = equipment;
                    equipmentInNewCells.push_back(Protocol::ActorEquipment{ toWireRefNum(refNum), std::move(equipment) });
                }
            }
            for (auto known = player.mKnownSpawns.begin(); known != player.mKnownSpawns.end();)
            {
                const ESM::RefNum refNum{ static_cast<std::uint32_t>(*known & 0xffffffffu),
                    static_cast<std::int32_t>(*known >> 32) };
                const MWWorld::Ptr actor = MWBase::Environment::get().getWorldModel()->getPtr(refNum);
                if (actor.isEmpty() || actor.mRef->isDeleted() || !actor.getRefData().isEnabled()
                    || !visibleFor(player, actor))
                {
                    if (removedInNewCells.mObjects.size() < Protocol::maxRemovedObjects)
                        removedInNewCells.mObjects.push_back({ refNum.mIndex, refNum.mContentFile });
                    known = player.mKnownSpawns.erase(known);
                }
                else
                    ++known;
            }
            for (const MWWorld::Ptr& ptr : moved)
            {
                // A newly viewed cell already sent it above
                if (player.mKnownCells.contains(ptr.getCell()) && inViewNow.contains(ptr.getCell())
                    && visibleFor(player, ptr) && objectMoves.mObjects.size() < Protocol::maxObjectMoves)
                    objectMoves.mObjects.push_back(objectMoveOf(ptr));
            }
            if (!objectMoves.mObjects.empty())
                send(connection, objectMoves, Net::Delivery::Reliable); // where it comes to rest must arrive
            if (!removedInNewCells.mObjects.empty())
                send(connection, removedInNewCells, Net::Delivery::Reliable);
            if (!lockChanges.mLocks.empty())
                send(connection, lockChanges, Net::Delivery::Reliable);
            for (const Protocol::ObjectPlaced& placed : placedInNewCells)
                send(connection, placed, Net::Delivery::Reliable);
            for (const Protocol::ActorEquipment& equipment : equipmentInNewCells)
                send(connection, equipment, Net::Delivery::Reliable);
            player.mKnownCells = std::move(inViewNow);
            send(connection, snapshot, Net::Delivery::Unreliable);
        }
    }
}
