#include "clienthook.hpp"
#include "joinwindow.hpp"
#include "remotedialogue.hpp"
#include "../openmw/mwclass/creaturelevlist.hpp"
#include "../openmw/mwclass/door.hpp"

#include <sstream>

#include "../openmw/mwbase/journal.hpp"

#include <components/esm3/loadacti.hpp>
#include <components/esm3/loadbook.hpp>
#include <components/esm3/loadligh.hpp>
#include <components/esm3/loadlock.hpp>
#include <components/esm3/loadprob.hpp>
#include <components/sceneutil/positionattitudetransform.hpp>
#include <components/esm3/esmreader.hpp>
#include <components/esm3/esmwriter.hpp>
#include <components/esm3/formatversion.hpp>
#include <components/esm/records.hpp>
#include <components/loadinglistener/loadinglistener.hpp>

#include <chrono>
#include <fstream>

#include <osg/Timer>
#include <cmath>
#include <stdexcept>
#include <thread>

#include <components/debug/debuglog.hpp>
#include <components/esm/util.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadcont.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/esm3/loadcrea.hpp>
#include <components/esm3/loaddoor.hpp>
#include <components/esm3/loadskil.hpp>
#include <components/esm3/loadspel.hpp>
#include <components/l10n/manager.hpp>
#include <components/misc/strings/algorithm.hpp>
#include <components/multiplayer/protocol/codec.hpp>
#include <components/settings/values.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/vfs/manager.hpp>
#include <components/vfs/pathutil.hpp>

#include "../openmw/mwbase/environment.hpp"
#include "../openmw/mwbase/inputmanager.hpp"
#include "../openmw/mwbase/luamanager.hpp"
#include "../openmw/mwbase/mechanicsmanager.hpp"
#include "../openmw/mwbase/soundmanager.hpp"
#include "../openmw/mwbase/statemanager.hpp"
#include "../openmw/mwbase/windowmanager.hpp"
#include "../openmw/mwbase/world.hpp"
#include "../openmw/mwgui/levelupdialog.hpp"
#include "../openmw/mwgui/mainmenu.hpp"
#include "../openmw/mwgui/mode.hpp"
#include "../openmw/mwmechanics/alchemy.hpp"
#include "../openmw/mwgui/pickpocketitemmodel.hpp"
#include "../openmw/mwmechanics/mechanicsmanagerimp.hpp"
#include "../openmw/mwworld/globals.hpp"
#include "../openmw/mwworld/weather.hpp"
#include "../openmw/mwgui/servicehook.hpp"
#include "../openmw_server/createdrecords.hpp"
#include "../openmw/mwgui/tradewindow.hpp"
#include "../openmw/mwgui/waitdialog.hpp"
#include "../openmw/mwmechanics/actorutil.hpp"
#include "../openmw/mwmechanics/creaturestats.hpp"
#include "../openmw/mwmechanics/npcstats.hpp"
#include "../openmw/mwmechanics/spellutil.hpp"
#include "../openmw/mwmechanics/activespells.hpp"
#include "../openmw/mwmechanics/spells.hpp"
#include "../openmw/mwrender/animation.hpp"
#include "../openmw/mwmechanics/drawstate.hpp"
#include "../openmw/mwmechanics/movement.hpp"
#include "../openmw/mwworld/cellstore.hpp"
#include "../openmw/mwworld/class.hpp"
#include "../openmw/mwworld/worldimp.hpp"
#include "../openmw/mwworld/datetimemanager.hpp"
#include "../openmw/mwworld/doorstate.hpp"
#include "../openmw/mwworld/player.hpp"
#include "../openmw/mwworld/esmstore.hpp"
#include "../openmw/mwworld/inventorystore.hpp"
#include "../openmw/mwworld/manualref.hpp"
#include "../openmw/mwworld/scene.hpp"
#include "../openmw/mwworld/worldmodel.hpp"
#include "../openmw/mwgui/console.hpp"
#include "../openmw/mwgui/mode.hpp"

namespace OMWMp
{
    namespace Net = Multiplayer::Net;
    namespace Protocol = Multiplayer::Protocol;

    namespace
    {
        constexpr auto joinTimeout = std::chrono::seconds(20);
        constexpr double mapSaveInterval = 300; // seconds; also after each loading screen
        // Game units (a character is ~128 tall). Errors below the dead zone are left alone, larger
        // ones are blended out over ~100 ms, and past the snap threshold applied at once.
        constexpr float selfCorrectionDeadZone = 16.f;
        constexpr float selfCorrectionSnap = 512.f;
        // Within this an idling actor moves by its own idle, not the server's
        constexpr float idleSlack = 24.f;
        // Further is another place (door, script): followed as a teleport
        constexpr float selfCorrectionTeleport = 4096.f;
        constexpr float correctionRate = 10.f; // per second
        // A landing or strafe start disagrees for a tick or two and fixes itself; correct only
        // what lasts.
        constexpr double correctionPatience = 0.2; // seconds
        constexpr double interpolationDelay = 0.1; // seconds, three ticks at 30 Hz
        constexpr double trackTimeout = 2.0; // seconds without a sample before dropping the track

        std::uint64_t key(const Protocol::RefNum& refNum)
        {
            return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(refNum.mContentFile)) << 32)
                | refNum.mIndex;
        }

        // Tiny offsets are skipped to leave physics alone; pitch only aims, bodies turn by yaw
        void place(const MWWorld::Ptr& ptr, const osg::Vec3f& position, float yaw, float pitch = 0.f)
        {
            const osg::Vec3f offset = position - ptr.getRefData().getPosition().asVec3();
            if (offset.length2() > 0.25f)
                MWBase::Environment::get().getWorld()->moveObjectBy(ptr, offset, false);
            const float* rot = ptr.getRefData().getPosition().rot;
            if (std::abs(rot[2] - yaw) > 0.001f || std::abs(rot[0] - pitch) > 0.001f)
                MWBase::Environment::get().getWorld()->rotateObject(
                    ptr, osg::Vec3f(pitch, 0.f, yaw), MWBase::RotationFlag_none);
        }

        osg::Vec3f fromWire(const Protocol::Vec3& v)
        {
            return { v.mX, v.mY, v.mZ };
        }

        Protocol::Vec3 toWire(const osg::Vec3f& v)
        {
            return { v.x(), v.y(), v.z() };
        }

        std::map<std::string, int> countsOf(MWWorld::ContainerStore& store)
        {
            std::map<std::string, int> counts;
            for (MWWorld::ContainerStoreIterator it = store.begin(); it != store.end(); ++it)
                counts[it->getCellRef().getRefId().serializeText()] += it->getCellRef().getCount();
            return counts;
        }

        // The server tells stacks apart by record and wear
        std::string stackKeyOf(const std::string& record, int charge, float enchantCharge, const std::string& soul)
        {
            return record + '|' + std::to_string(charge) + '|' + std::to_string(enchantCharge) + '|' + soul;
        }

        std::string stackKeyOf(const Protocol::InventoryItem& item)
        {
            return stackKeyOf(item.mRecord, item.mCharge, item.mEnchantCharge, item.mSoul);
        }

        std::string stackKeyOf(const MWWorld::Ptr& item)
        {
            const MWWorld::CellRef& ref = item.getCellRef();
            return stackKeyOf(ref.getRefId().serializeText(),
                item.getType() == ESM::Light::sRecordId ? -1 : ref.getCharge(), ref.getEnchantmentCharge(),
                ref.getSoul().empty() ? std::string() : ref.getSoul().serializeText());
        }

        // Keeps the server's wear
        MWWorld::ContainerStoreIterator addItem(
            MWWorld::ContainerStore& store, const Protocol::InventoryItem& item, int count)
        {
            const ESM::RefId id = ESM::RefId::deserializeText(item.mRecord);
            MWWorld::ManualRef ref(*MWBase::Environment::get().getESMStore(), id, count);
            MWWorld::CellRef& cellRef = ref.getPtr().getCellRef();
            if (item.mCharge != -1 && ref.getPtr().getType() != ESM::Light::sRecordId)
                cellRef.setCharge(item.mCharge);
            if (item.mEnchantCharge != -1.f)
                cellRef.setEnchantmentCharge(item.mEnchantCharge);
            if (!item.mSoul.empty())
                cellRef.setSoul(ESM::RefId::deserializeText(item.mSoul));
            return store.add(ref.getPtr(), count, false);
        }

        bool isLootable(const MWWorld::Ptr& ptr)
        {
            if (ptr.getType() == ESM::Container::sRecordId)
                return true;
            return ptr.getClass().isActor() && ptr.getClass().getCreatureStats(ptr).isDead();
        }

        // Health is a fraction of full health; dying and resurrecting follow the server
        void mirrorHealth(const MWWorld::Ptr& actor, std::uint8_t health, bool dead)
        {
            MWMechanics::CreatureStats& stats = actor.getClass().getCreatureStats(actor);
            if (!dead && stats.isDead())
                MWBase::Environment::get().getMechanicsManager()->resurrect(actor);
            MWMechanics::DynamicStat<float> stat = stats.getHealth();
            const float wanted = dead ? 0.f : std::max(1.f, stat.getModified() * health / 255.f);
            if (std::abs(stat.getCurrent() - wanted) > 0.5f)
            {
                stat.setCurrent(wanted);
                stats.setHealth(stat);
            }
        }

        // Puts this player's key in place of each marked action, like vanilla's ^Action
        std::string withOwnKeys(const std::string& text)
        {
            std::string result;
            std::size_t at = 0;
            MWBase::InputManager* input = MWBase::Environment::get().getInputManager();
            while (at < text.size())
            {
                const std::size_t open = text.find(Protocol::actionKeyMarker, at);
                const std::size_t close
                    = open == std::string::npos ? std::string::npos : text.find(Protocol::actionKeyMarker, open + 1);
                if (close == std::string::npos)
                {
                    result += text.substr(at);
                    break;
                }
                result += text.substr(at, open - at);
                const std::string_view action(text.data() + open + 1, close - open - 1);
                std::string key = "None";
                for (const int candidate : input->getActionKeySorting())
                {
                    if (input->getActionDescription(candidate) == action)
                    {
                        key = input->joystickLastUsed() ? input->getActionControllerBindingName(candidate)
                                                        : input->getActionKeyBindingName(candidate);
                        break;
                    }
                }
                result += key;
                at = close + 1;
            }
            return result;
        }

        std::string accountText(const Protocol::AccountInfo& info, const std::string& account)
        {
            std::string characters;
            for (const std::string& character : info.mCharacters)
                characters += (characters.empty() ? "" : ", ") + character;
            return (info.mNotice.empty() ? "" : info.mNotice + ". ") + "Characters of " + account + ": "
                + (characters.empty() ? "none" : characters);
        }

        MWWorld::CellStore* activeExteriorCellAt(const osg::Vec3f& position)
        {
            const ESM::ExteriorCellLocation location
                = ESM::positionToExteriorCellLocation(position.x(), position.y(), ESM::Cell::sDefaultWorldspaceId);
            MWWorld::CellStore& cell = MWBase::Environment::get().getWorldModel()->getExterior(location);
            return MWBase::Environment::get().getWorldScene()->isCellActive(cell) ? &cell : nullptr;
        }

    }

    ClientHook::ClientHook(std::string address, Login login, std::vector<std::string> contentFiles,
        std::filesystem::path userConfig)
        : mAddress(std::move(address))
        , mFromMenu(mAddress.empty())
        , mUserConfig(std::move(userConfig))
        , mName(login.mCharacter)
        , mLogin(std::move(login))
        , mContentFiles(std::move(contentFiles))
    {
        MWWorld::Class::setToolTipExtra([this](const MWWorld::ConstPtr& object) { return respawnLine(object); });
        // No single-player games while joined; Multiplayer before a game starts
        MWGui::MainMenu::setHooks(
            [this](std::vector<std::string>& buttons) {
                if (mWelcomed)
                {
                    std::erase_if(buttons, [](const std::string& id) {
                        return id == "newgame" || id == "savegame" || id == "loadgame";
                    });
                    return;
                }
                if (!mFromMenu
                    || MWBase::Environment::get().getStateManager()->getState() != MWBase::StateManager::State_NoGame)
                    return;
                if (!MWBase::Environment::get().getResourceSystem()->getVFS()->exists(
                        VFS::Path::NormalizedView("textures/menu_multiplayer.dds")))
                {
                    Log(Debug::Error) << "Multiplayer: textures/menu_multiplayer.dds is missing; no Multiplayer button";
                    return;
                }
                buttons.insert(std::find(buttons.begin(), buttons.end(), "options"), "multiplayer");
            },
            [this](const std::string& button) {
                if (button != "multiplayer")
                    return false;
                openJoinWindow();
                return true;
            });
    }

    ClientHook::~ClientHook()
    {
        MWGui::MainMenu::setHooks({}, {});
        if (mJoinWindow && mJoinWindow->isVisible())
            mJoinWindow->setVisible(false);
        mJoinWindow.reset();
        if (mWelcomed && mEndpoint && !mDisconnected
            && MWBase::Environment::get().getStateManager()->getState() != MWBase::StateManager::State_NoGame)
        {
            // The map since the last save, before the connection closes
            sendMap();
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
            while ((!mMapOut.empty() || mEndpoint->unacknowledged(mConnection) > 0)
                && std::chrono::steady_clock::now() < deadline)
            {
                pumpMap();
                mEvents.clear();
                mEndpoint->poll(mEvents);
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        }
        MWWorld::Class::setToolTipExtra({});
        MWWorld::WeatherManager::setChangesHeld(false);
        MWGui::Console::setCommandHook({});
        MWMechanics::setToolHooks({}, {});
        MWGui::WaitDialog::setRestHook({});
        MWGui::LevelupDialog::setLevelUpHook({});
        MWGui::TradeWindow::setOfferHook({});
        MWGui::TradeWindow::setActorGoodsOnly(false);
        MWGui::serviceHook() = {};
        MWGui::PickpocketItemModel::setHooks({}, {});
        MWMechanics::MechanicsManager::setChargenHook({});
        MWWorld::World::setBoltHook({});
    }

    std::string ClientHook::respawnLine(const MWWorld::ConstPtr& object) const
    {
        // Greyed so it reads as a note, not part of the object
        const auto line = [](const std::string& text) { return "#{fontcolourhtml=disabled}" + text; };
        const auto inTime = [&](double due) -> std::string {
            if (due == 0.0)
                return {};
            const double left = due - now();
            if (left < 60) // or just due; the server says next whether it waits
                return line("Respawns in less than a minute");
            const int minutes = static_cast<int>(std::ceil(left / 60));
            return line("Respawns in " + std::to_string(minutes) + (minutes == 1 ? " minute" : " minutes"));
        };
        const bool actor = object.getClass().isActor();
        if (actor || object.getType() == ESM::Container::sRecordId)
        {
            const ESM::RefNum refNum = object.getCellRef().getRefNum();
            if (actor)
            {
                const MWWorld::Ptr body = MWBase::Environment::get().getWorldModel()->getPtr(refNum);
                if (body.isEmpty() || !body.getClass().getCreatureStats(body).isDead())
                    return {};
            }
            const auto found = mObjectTimes.find(key(Protocol::RefNum{ refNum.mIndex, refNum.mContentFile }));
            if (found == mObjectTimes.end())
                return {};
            if (found->second == 0.0)
                return line(actor ? "Respawns soon" : "Respawns when everyone leaves");
            return inTime(found->second);
        }
        const MWWorld::ConstPtr& door = object;
        if (!door.getClass().isDoor() || !door.getCellRef().getTeleport() || mResetTimes.empty())
            return {};
        // Interiors only; outside, looted containers show their own
        const ESM::RefId cell = door.getCellRef().getDestCell();
        if (cell.empty())
            return {};
        const auto found = mResetTimes.find(cell.serializeText());
        if (found == mResetTimes.end())
            return {};
        // "Respawns", not "resets": player drops stay
        if (found->second == 0.0)
            return line("Respawns when everyone leaves");
        return inTime(found->second);
    }

    bool ClientHook::startGame()
    {
        // From the menu, the join window connects
        if (mFromMenu)
            return false;
        beginJoin();
        while (!mWelcomed)
        {
            // The stored map comes first; the wait restarts with each piece
            if (mMapIn.size() != mJoinMapSeen)
            {
                mJoinMapSeen = mMapIn.size();
                mJoinDeadline = std::chrono::steady_clock::now() + joinTimeout;
            }
            if (std::chrono::steady_clock::now() > mJoinDeadline)
                throw std::runtime_error("The server at " + mAddress + " did not answer");
            poll();
            if (mRejected)
                throw std::runtime_error("The server refused to let you join: " + *mRejected);
            // Only listing or deleting characters
            if (mAccountInfo && (mName.empty() || !mLogin.mDeleteCharacter.empty()))
                throw std::runtime_error(accountText(*mAccountInfo, mLogin.mAccount));
            if (mDisconnected)
                throw std::runtime_error("Disconnected from " + mAddress + " while joining");
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        enterGame();
        return true;
    }

    void ClientHook::beginJoin()
    {
        mEndpoint.reset();
        mConnection = 0;
        mDisconnected = false;
        mDisconnectReason.clear();
        mWelcomed = false;
        mRejected.reset();
        mAccountInfo.reset();
        mMapIn.clear();
        mEarlyMessages.clear();
        mJoinClock.reset();
        std::string error;
        mEndpoint = Net::Endpoint::connect(mAddress, error);
        if (!mEndpoint)
            throw std::runtime_error("Could not connect to " + mAddress + ": " + error);
        Log(Debug::Info) << "Multiplayer: connecting to " << mAddress << " as "
                         << (mName.empty() ? "account " + mLogin.mAccount : mName);
        mJoinDeadline = std::chrono::steady_clock::now() + joinTimeout;
        mJoinMapSeen = 0;
    }

    void ClientHook::openJoinWindow()
    {
        if (!mJoinWindow)
        {
            // The last server and account joined
            std::string server = "127.0.0.1:" + std::to_string(Net::defaultPort);
            std::string account = mLogin.mAccount;
            std::ifstream remembered(mUserConfig / "multiplayer.cfg");
            for (std::string line; std::getline(remembered, line);)
            {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                if (line.starts_with("server="))
                    server = line.substr(7);
                else if (line.starts_with("account=") && account.empty())
                    account = line.substr(8);
            }
            JoinWindow::Callbacks callbacks;
            const auto start = [this](const std::string& busy) {
                try
                {
                    beginJoin();
                    mJoining = true;
                    mJoinWindow->setBusy(busy);
                }
                catch (const std::exception& e)
                {
                    endJoin();
                    if (mLogin.mCharacter.empty())
                        mJoinWindow->showLogin(e.what());
                    else
                        mJoinWindow->showCharacters(mLogin.mAccount, mListed, e.what());
                }
            };
            callbacks.mConnect = [this, start](const std::string& server, const std::string& account,
                                     const std::string& password) {
                mAddress = server;
                mLogin = Login{ account, password, {}, {} };
                mName.clear();
                start("Connecting to " + server + "...");
            };
            callbacks.mPlay = [this, start](const std::string& character) {
                mLogin.mCharacter = character;
                mLogin.mDeleteCharacter.clear();
                mName = character;
                start("Joining as " + character + "...");
            };
            callbacks.mDelete = [this, start](const std::string& character) {
                mLogin.mCharacter = character;
                mLogin.mDeleteCharacter = character;
                mName = character;
                start("Deleting " + character + "...");
            };
            callbacks.mCancel = [this] { endJoin(); };
            mJoinWindow = std::make_unique<JoinWindow>(std::move(callbacks), server, account);
        }
        else
            mJoinWindow->showLogin({});
        mJoinWindow->setVisible(true);
    }

    void ClientHook::endJoin()
    {
        mJoining = false;
        mEndpoint.reset();
        mConnection = 0;
    }

    void ClientHook::updateJoin()
    {
        poll();
        const bool playing = !mName.empty() && mLogin.mDeleteCharacter.empty();
        const auto fail = [&](const std::string& reason) {
            endJoin();
            Log(Debug::Warning) << "Multiplayer: " << reason;
            if (mLogin.mCharacter.empty())
                mJoinWindow->showLogin(reason);
            else
                mJoinWindow->showCharacters(mLogin.mAccount, mListed, reason);
        };
        if (mRejected)
            return fail(*mRejected);
        if (mAccountInfo && !playing)
        {
            mListed = mAccountInfo->mCharacters;
            const std::string notice = mAccountInfo->mNotice.empty() ? std::string() : mAccountInfo->mNotice + ".";
            endJoin();
            rememberLogin();
            mLogin.mCharacter.clear();
            mLogin.mDeleteCharacter.clear();
            mName.clear();
            mJoinWindow->showCharacters(mLogin.mAccount, mListed, notice);
            return;
        }
        if (mWelcomed)
        {
            mJoining = false;
            rememberLogin();
            mJoinWindow->setVisible(false);
            MWBase::Environment::get().getWindowManager()->removeGuiMode(MWGui::GM_MainMenu);
            enterGame();
            return;
        }
        if (mDisconnected)
            return fail(mConnection == 0 ? "Could not reach " + mAddress + ": " + mDisconnectReason
                                         : "The server closed the connection: " + mDisconnectReason);
        if (mMapIn.size() != mJoinMapSeen)
        {
            mJoinMapSeen = mMapIn.size();
            mJoinDeadline = std::chrono::steady_clock::now() + joinTimeout;
        }
        if (std::chrono::steady_clock::now() > mJoinDeadline)
            return fail("The server at " + mAddress + " did not answer");
    }

    void ClientHook::rememberLogin() const
    {
        std::ofstream file(mUserConfig / "multiplayer.cfg");
        file << "server=" << mAddress << "\naccount=" << mLogin.mAccount << "\n";
    }

    void ClientHook::enterGame()
    {
        // The server spawns levelled creatures; never roll them here, even in the first cells
        MWClass::CreatureLevList::setSpawning(false);

        // The server decides where the character starts
        MWBase::Environment::get().getStateManager()->newGame(true);
        // The server's date and weather before the first cell, so the sky starts as it is there
        MWWorld::WeatherManager::setChangesHeld(true);
        if (mJoinClock)
        {
            applyClock(*mJoinClock, true);
            mJoinClock.reset();
        }
        ESM::Position position;
        position.pos[0] = mWelcome.mPosition.mX;
        position.pos[1] = mWelcome.mPosition.mY;
        position.pos[2] = mWelcome.mPosition.mZ;
        position.rot[0] = 0;
        position.rot[1] = 0;
        position.rot[2] = mWelcome.mYaw;
        const ESM::ExteriorCellLocation location = ESM::positionToExteriorCellLocation(
            position.pos[0], position.pos[1], ESM::Cell::sDefaultWorldspaceId);
        const ESM::RefId cell = mWelcome.mCell.empty() ? ESM::RefId::esm3ExteriorCell(location.mX, location.mY)
                                                       : ESM::RefId::deserializeText(mWelcome.mCell);
        applyMap();
        MWBase::Environment::get().getWorld()->changeToCell(cell, position, true, false);
        mMapDue = now() + mapSaveInterval;

        // Morrowind scripts run on the server per character; Lua stays on for the UI
        if (MWBase::Environment::get().getWorld()->getScriptsEnabled())
            MWBase::Environment::get().getWorld()->toggleScripts();

        // The server runs the AI; actors follow its snapshots
        MWBase::MechanicsManager& mechanics = *MWBase::Environment::get().getMechanicsManager();
        if (mechanics.isAIActive())
            mechanics.toggleAI();

        mDialogue = std::make_unique<RemoteDialogueManager>(
            [this](const Protocol::ClientMessage& message) {
                if (mEndpoint && !mDisconnected)
                    mEndpoint->send(mConnection, Protocol::encode(message), Net::Delivery::Reliable);
            },
            [this](const MWWorld::Ptr& actor) { return serverRef(actor); });
        // The environment is only handed out const; hooks may swap the dialogue manager
        const_cast<MWBase::Environment&>(MWBase::Environment::get()).setDialogueManager(*mDialogue);

        // The server checks and performs activations
        MWWorld::Player& localPlayer = MWBase::Environment::get().getWorld()->getPlayer();
        localPlayer.setActivationInterceptor([this](const MWWorld::Ptr& object) { return interceptActivation(object); });
        // The server uses items; drops are reported to it
        localPlayer.setUseInterceptor([this](const MWWorld::Ptr& item) {
            // As stock's use: a potion or ingredient leaves the rest of its stack on the cursor, anything else
            // goes back. The server's answer shows once nothing is held
            if (item.getType() == ESM::Potion::sRecordId || item.getType() == ESM::Ingredient::sRecordId)
                MWBase::Environment::get().getWindowManager()->consumeDraggedItem();
            else
                MWBase::Environment::get().getWindowManager()->finishDragging();
            // Books open here; the server reads them too, for skill books
            if (item.getType() == ESM::Book::sRecordId)
                openBook(item);
            if (mEndpoint && !mDisconnected)
                mEndpoint->send(mConnection,
                    Protocol::encode(Protocol::ClientMessage(
                        Protocol::UseItem{ item.getCellRef().getRefId().serializeText() })),
                    Net::Delivery::Reliable);
            return true;
        });
        // Take button of a book or scroll
        localPlayer.setTakeInterceptor([this](const MWWorld::Ptr& object) {
            const std::optional<Protocol::RefNum> target = object.isInCell() ? serverRefOf(object) : std::nullopt;
            if (target && mEndpoint && !mDisconnected)
                mEndpoint->send(mConnection,
                    Protocol::encode(Protocol::ClientMessage(Protocol::Activate{ *target, 1 })),
                    Net::Delivery::Reliable);
            return true;
        });
        localPlayer.setDropListener([this](const MWWorld::Ptr& dropped) { sendDrop(dropped); });
        // The server decides what a swing hits
        MWMechanics::setLocalHitsEnabled(false);
        // The server respawns the player
        localPlayer.setDeathInterceptor([] { return true; });
        // "server LINE" runs LINE on the server as this character, if it runs with --test-console
        MWGui::Console::setCommandHook([this](const std::string& command) {
            constexpr std::string_view prefix = "server ";
            if (command.size() <= prefix.size() || !Misc::StringUtils::ciStartsWith(command, prefix))
                return false;
            if (mEndpoint && !mDisconnected)
                mEndpoint->send(mConnection,
                    Protocol::encode(Protocol::ClientMessage(Protocol::TestConsole{ command.substr(prefix.size()) })),
                    Net::Delivery::Reliable);
            return true;
        });
        // The server picks or probes what we faced when swinging; here it only animates
        MWMechanics::setToolHooks([](const MWWorld::Ptr&) { return MWWorld::Ptr(); }, {});
        // Bolts wait for the server's cast roll; failed casts fizzle
        MWWorld::World::setBoltHook([this](const MWWorld::Ptr& caster, const ESM::RefId& source, ESM::RefNum item) {
            PendingBolt& pending = mBolts[caster.mRef];
            pending.mCaster = caster;
            pending.mReleases.push_back(PendingBolt::Release{ source, item, now() });
            return true;
        });
        // The server rests and levels the character; world time is shared and doesn't move
        MWGui::WaitDialog::setRestHook([this](int hours, bool sleep) {
            // The screen darkens once the server says how long it rested
            if (mEndpoint && !mDisconnected)
                mEndpoint->send(mConnection,
                    Protocol::encode(Protocol::ClientMessage(Protocol::Rest{
                        static_cast<std::uint8_t>(std::clamp(hours, 1, 24)), static_cast<std::uint8_t>(sleep ? 1 : 0) })),
                    Net::Delivery::Reliable);
            return true;
        });
        // The server prices and haggles the trade; the merchant's goods are what it sent
        MWGui::TradeWindow::setActorGoodsOnly(true);
        MWGui::TradeWindow::setOfferHook([this](const MWWorld::Ptr& merchant, int balance,
                                             const std::vector<MWGui::ItemStack>& bought,
                                             const std::vector<MWGui::ItemStack>& sold) {
            Protocol::Trade trade;
            trade.mMerchant = serverRef(merchant);
            trade.mBalance = balance;
            for (const MWGui::ItemStack& stack : bought)
                trade.mBought.push_back(wireItem(stack.mBase, static_cast<int>(stack.mCount)));
            for (const MWGui::ItemStack& stack : sold)
                trade.mSold.push_back(wireItem(stack.mBase, static_cast<int>(stack.mCount)));
            if (mEndpoint && !mDisconnected)
                mEndpoint->send(mConnection, Protocol::encode(Protocol::ClientMessage(trade)), Net::Delivery::Reliable);
            return true;
        });
        // Training, spells, repair and travel: the server does them
        // Character creation's menus run here; each choice goes to the server, which builds the character
        MWMechanics::MechanicsManager::setChargenHook([this](const MWMechanics::MechanicsManager::ChargenChoice& made) {
            using Kind = MWMechanics::MechanicsManager::ChargenChoice::Kind;
            if (!mInChargen || !mEndpoint || mDisconnected)
                return;
            Protocol::ChargenChoice choice;
            switch (made.mKind)
            {
                case Kind::Race:
                    choice.mKind = Protocol::ChargenChoice::sRace;
                    choice.mRace = made.mRace.serializeText();
                    choice.mHead = made.mHead.serializeText();
                    choice.mHair = made.mHair.serializeText();
                    choice.mFemale = made.mMale ? 0 : 1;
                    break;
                case Kind::Class:
                    choice.mKind = Protocol::ChargenChoice::sClass;
                    choice.mId = made.mId.serializeText();
                    break;
                case Kind::MadeClass:
                    if (made.mClass == nullptr)
                        return;
                    choice.mKind = Protocol::ChargenChoice::sMadeClass;
                    choice.mName = made.mClass->mName;
                    choice.mDescription = made.mClass->mDescription;
                    choice.mSpecialization = made.mClass->mData.mSpecialization;
                    for (const ESM::RefId& attribute : made.mClass->mData.mAttribute)
                        choice.mAttributes.push_back(attribute.serializeText());
                    for (const ESM::RefId& skill : made.mClass->mData.mMajorSkills)
                        choice.mMajorSkills.push_back(skill.serializeText());
                    for (const ESM::RefId& skill : made.mClass->mData.mMinorSkills)
                        choice.mMinorSkills.push_back(skill.serializeText());
                    break;
                case Kind::Birthsign:
                    choice.mKind = Protocol::ChargenChoice::sBirthsign;
                    choice.mId = made.mId.serializeText();
                    break;
                case Kind::Name:
                    choice.mKind = Protocol::ChargenChoice::sName;
                    choice.mName = made.mName;
                    break;
            }
            mEndpoint->send(mConnection, Protocol::encode(Protocol::ClientMessage(choice)), Net::Delivery::Reliable);
        });
        // The server rolls each take and the last look; the window shows what it noticed
        MWGui::PickpocketItemModel::setHooks(
            [this](const MWWorld::Ptr&, const MWWorld::Ptr& item, int count) {
                if (mPickpocketVictim && mEndpoint && !mDisconnected)
                    mEndpoint->send(mConnection,
                        Protocol::encode(Protocol::ClientMessage(Protocol::ContainerMove{
                            *mPickpocketVictim, item.getCellRef().getRefId().serializeText(), count, 1 })),
                        Net::Delivery::Reliable);
                return false;
            },
            [this](const MWWorld::Ptr&) {
                if (mPickpocketVictim && mEndpoint && !mDisconnected)
                    mEndpoint->send(mConnection,
                        Protocol::encode(Protocol::ClientMessage(Protocol::ContainerClose{ *mPickpocketVictim })),
                        Net::Delivery::Reliable);
                mPickpocketVictim.reset();
            });
        MWGui::serviceHook() = [this](const MWWorld::Ptr& actor, const MWGui::ServiceUse& use) {
            Protocol::ServiceUse wire;
            // Brewing and enchanting with one's own soul gem name nobody
            if (actor != MWBase::Environment::get().getWorld()->getPlayerPtr())
                wire.mActor = serverRef(actor);
            wire.mService = static_cast<std::uint8_t>(use.mService);
            if (!use.mId.empty())
                wire.mId = use.mService == MWBase::DialogueManager::Travel ? use.mId.getRefIdString()
                                                                           : use.mId.serializeText();
            if (!use.mItem.isEmpty())
                wire.mItem = wireItem(use.mItem, use.mItem.getCellRef().getCount());
            if (!use.mGem.isEmpty())
                wire.mGem = wireItem(use.mGem, 1);
            if (use.mService == MWGui::sSelfRepair || use.mService == MWGui::sRecharge)
                mReopenTool = wire.mGem;
            wire.mName = use.mName;
            wire.mCastStyle = use.mCastStyle;
            wire.mCount = use.mCount;
            for (const ESM::IndexedENAMstruct& indexed : use.mEffects.mList)
            {
                const ESM::ENAMstruct& effect = indexed.mData;
                Protocol::MagicEffect each;
                each.mEffect = effect.mEffectID.serializeText();
                if (!effect.mSkill.empty())
                    each.mSkill = effect.mSkill.serializeText();
                if (!effect.mAttribute.empty())
                    each.mAttribute = effect.mAttribute.serializeText();
                each.mRange = effect.mRange;
                each.mArea = effect.mArea;
                each.mDuration = effect.mDuration;
                each.mMagnitudeMin = effect.mMagnMin;
                each.mMagnitudeMax = effect.mMagnMax;
                wire.mEffects.push_back(std::move(each));
            }
            for (const MWWorld::Ptr& ingredient : use.mIngredients)
                wire.mIngredients.push_back(wireItem(ingredient, ingredient.getCellRef().getCount()));
            if (mEndpoint && !mDisconnected)
                mEndpoint->send(mConnection, Protocol::encode(Protocol::ClientMessage(wire)), Net::Delivery::Reliable);
            return true;
        };
        MWGui::LevelupDialog::setLevelUpHook([this](const std::vector<ESM::RefId>& attributes) {
            Protocol::LevelUp levelUp;
            for (const ESM::RefId& attribute : attributes)
                levelUp.mAttributes.push_back(attribute.serializeText());
            if (mEndpoint && !mDisconnected)
                mEndpoint->send(mConnection, Protocol::encode(Protocol::ClientMessage(levelUp)), Net::Delivery::Reliable);
            return true;
        });

        for (Protocol::ServerMessage& message : mEarlyMessages)
            handle(std::move(message));
        mEarlyMessages.clear();
        Log(Debug::Info) << "Multiplayer: joined as player " << mWelcome.mPlayerId;
    }

    void ClientHook::poll()
    {
        mEvents.clear();
        mEndpoint->poll(mEvents);
        for (Net::Event& event : mEvents)
        {
            switch (event.mType)
            {
                case Net::Event::Type::Connected:
                {
                    mConnection = event.mConnection;
                    Protocol::Hello hello;
                    hello.mName = mName;
                    hello.mContentFiles = mContentFiles;
                    hello.mAccount = mLogin.mAccount;
                    hello.mPassword = mLogin.mPassword;
                    hello.mDeleteCharacter = mLogin.mDeleteCharacter;
                    mEndpoint->send(
                        mConnection, Protocol::encode(Protocol::ClientMessage(hello)), Net::Delivery::Reliable);
                    break;
                }
                case Net::Event::Type::Disconnected:
                    mDisconnected = true;
                    mDisconnectReason = event.mReason;
                    Log(Debug::Error) << "Multiplayer: disconnected: " << event.mReason;
                    if (mWelcomed)
                        MWBase::Environment::get().getWindowManager()->messageBox(
                            "Disconnected from the server: " + event.mReason);
                    break;
                case Net::Event::Type::Message:
                {
                    Protocol::ServerMessage message;
                    try
                    {
                        message = Protocol::decodeServer(event.mData);
                    }
                    catch (const Protocol::DecodeError& e)
                    {
                        Log(Debug::Error) << "Multiplayer: bad message from the server: " << e.what();
                        break;
                    }
                    if (const auto* reject = std::get_if<Protocol::Reject>(&message))
                    {
                        Log(Debug::Error) << "Multiplayer: refused: " << reject->mReason;
                        mRejected = reject->mReason;
                        continue;
                    }
                    if (const auto* account = std::get_if<Protocol::AccountInfo>(&message))
                    {
                        Log(Debug::Info) << "Multiplayer: " << accountText(*account, mLogin.mAccount);
                        mAccountInfo = *account;
                        continue;
                    }
                    if (const auto* welcome = std::get_if<Protocol::Welcome>(&message))
                    {
                        mWelcome = *welcome;
                        mWelcomed = true;
                    }
                    else if (const auto* piece = std::get_if<Protocol::MapPiece>(&message))
                    {
                        // Sent before Welcome
                        if (piece->mOffset == 0)
                            mMapIn.clear();
                        if (!mWelcomed && piece->mOffset == mMapIn.size())
                            mMapIn.insert(mMapIn.end(), piece->mData.begin(), piece->mData.end());
                    }
                    else if (const auto* clock = std::get_if<Protocol::WorldClock>(&message);
                        clock != nullptr
                        && MWBase::Environment::get().getStateManager()->getState()
                            == MWBase::StateManager::State_NoGame)
                        mJoinClock = *clock;
                    else if (MWBase::Environment::get().getStateManager()->getState()
                        == MWBase::StateManager::State_NoGame)
                        mEarlyMessages.push_back(std::move(message)); // the game hasn't started yet
                    else
                        handle(std::move(message));
                    break;
                }
            }
        }
    }

    void ClientHook::handle(Protocol::ServerMessage&& message)
    {
        if (!std::holds_alternative<Protocol::Snapshot>(message) && message.index() < mSceneEvents.mMessages.size())
            ++mSceneEvents.mMessages[message.index()];
        if (const auto* reply = std::get_if<Protocol::DialogueReply>(&message))
        {
            if (mDialogue)
                mDialogue->apply(*reply);
            return;
        }
        if (const auto* notice = std::get_if<Protocol::Notice>(&message))
        {
            MWBase::Environment::get().getWindowManager()->messageBox(withOwnKeys(notice->mText));
            return;
        }
        if (const auto* service = std::get_if<Protocol::ServiceOpen>(&message))
        {
            openService(*service);
            return;
        }
        if (const auto* done = std::get_if<Protocol::ServiceDone>(&message))
        {
            serviceDone(*done);
            return;
        }
        if (const auto* pickpocket = std::get_if<Protocol::PickpocketState>(&message))
        {
            applyPickpocket(*pickpocket);
            return;
        }
        if (const auto* looks = std::get_if<Protocol::PlayerAppearance>(&message))
        {
            applyAppearance(*looks);
            return;
        }
        if (const auto* controls = std::get_if<Protocol::ControlState>(&message))
        {
            applyControls(*controls);
            return;
        }
        if (const auto* menu = std::get_if<Protocol::ChargenMenu>(&message))
        {
            openChargenMenu(menu->mMode);
            return;
        }
        if (const auto* clock = std::get_if<Protocol::WorldClock>(&message))
        {
            applyClock(*clock, false);
            return;
        }
        if (const auto* records = std::get_if<Protocol::Records>(&message))
        {
            // The server's generated ids are its own; the ones made here (other players' bodies) start far above
            OMWServer::CreatedRecords::raiseCounter(std::uint64_t(1) << 40);
            for (const std::vector<std::byte>& record : records->mRecords)
            {
                try
                {
                    OMWServer::CreatedRecords::apply(record);
                }
                catch (const std::exception& e)
                {
                    Log(Debug::Error) << "Multiplayer: cannot read a made record: " << e.what();
                }
            }
            MWBase::Environment::get().getWorld()->getStore().rebuildIdsIndex();
            return;
        }
        if (const auto* traded = std::get_if<Protocol::TradeResult>(&message))
        {
            if (const MWWorld::Ptr merchant = localObject(traded->mMerchant);
                !merchant.isEmpty() && merchant.getClass().isActor())
                merchant.getClass().getCreatureStats(merchant).setGoldPool(traded->mGold);
            // 0 haggled down, 1 traded, 2 refused (its notice says why), 3 stolen goods taken back
            MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
            if (!windows.containsMode(MWGui::GM_Barter))
                return;
            if (traded->mAccepted <= 1)
                windows.getTradeWindow()->offerAnswered(traded->mAccepted == 1);
            else if (traded->mAccepted == 3)
            {
                windows.removeGuiMode(MWGui::GM_Barter);
                windows.exitCurrentGuiMode();
            }
            return;
        }
        if (const auto* restMenu = std::get_if<Protocol::RestMenu>(&message))
        {
            // A bed's script opened it on the server
            const MWWorld::Ptr bed = localObject(restMenu->mBed);
            const MWWorld::Ptr player = MWBase::Environment::get().getWorld()->getPlayerPtr();
            MWBase::Environment::get().getWindowManager()->pushGuiMode(MWGui::GM_Rest, bed.isEmpty() ? player : bed);
            return;
        }
        if (const auto* raised = std::get_if<Protocol::SkillRaised>(&message))
        {
            // Worded as in playerskillhandlers.lua
            const ESM::Skill* record = MWBase::Environment::get().getESMStore()->get<ESM::Skill>().search(
                ESM::RefId::deserializeText(raised->mSkill));
            if (record == nullptr)
                return;
            MWBase::Environment::get().getSoundManager()->playSound(ESM::RefId::stringRefId("skillraise"), 1.f, 1.f);
            const auto l10n = MWBase::Environment::get().getL10nManager()->getContext("Mechanics");
            MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
            windows.messageBox(l10n->formatMessage("SkillIncreasedTo", { "skill", "level" },
                                   { icu::UnicodeString::fromUTF8(record->mName), raised->mLevel }),
                MWGui::ShowInDialogueMode_Never);
            if (raised->mLevelUp)
                windows.messageBox("#{sLevelUpMsg}", MWGui::ShowInDialogueMode_Never);
            return;
        }
        if (std::get_if<Protocol::LevelUpReady>(&message))
        {
            MWBase::Environment::get().getWindowManager()->pushGuiMode(MWGui::GM_Levelup);
            return;
        }
        if (const auto* rested = std::get_if<Protocol::Rested>(&message))
        {
            // A second of dark screen per hour, in place of vanilla's progress bar
            MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
            const float dark = static_cast<float>(rested->mHours);
            windows.fadeScreenOut(0.5f);
            windows.fadeScreenIn(0.5f, false, dark);
            if (rested->mLevelUp)
                mLevelUpAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(static_cast<int>(1000 * (dark + 1.f)));
            return;
        }
        if (const auto* moves = std::get_if<Protocol::ObjectMoves>(&message))
        {
            // Latest wins, and restarts the wait for an object not here yet
            for (const Protocol::ObjectMove& move : moves->mObjects)
                mObjectMoves[key(move.mRefNum)] = { now(), move };
            return;
        }
        if (const auto* choice = std::get_if<Protocol::Choice>(&message))
        {
            // The pressed button goes back to the server's script
            MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
            windows.readPressedButton(); // drop any press left from an earlier box
            windows.interactiveMessageBox(withOwnKeys(choice->mText), choice->mButtons);
            mChoiceOpen = true;
            return;
        }
        if (const auto* journal = std::get_if<Protocol::JournalState>(&message))
        {
            applyJournal(*journal);
            return;
        }
        if (const auto* phase = std::get_if<Protocol::PhaseState>(&message))
        {
            // What this character's story enabled or disabled; also applied as cells load
            std::map<std::uint64_t, bool> objects;
            for (const auto& [refNum, enabled] : phase->mObjects)
                objects[key(refNum)] = enabled != 0;
            // Objects no longer in the phase go back to the content's state
            for (const auto& [object, enabled] : mPhase)
            {
                if (!objects.contains(object))
                    objects[object] = !enabled;
            }
            mPhase = std::move(objects);
            for (const Protocol::PhaseState::Lock& lock : phase->mLocks)
                mLocks[key(lock.mRefNum)] = { lock.mLevel, lock.mLocked != 0, lock.mDisarmed != 0 };
            mFramesSincePhase = 10;
            return;
        }
        if (const auto* locks = std::get_if<Protocol::LockStates>(&message))
        {
            // Locks as this player sees them: unlocked by anyone, or by its story
            for (const Protocol::PhaseState::Lock& lock : locks->mLocks)
                mLocks[key(lock.mRefNum)] = { lock.mLevel, lock.mLocked != 0, lock.mDisarmed != 0 };
            mFramesSincePhase = 10;
            return;
        }
        if (const auto* snapshot = std::get_if<Protocol::Snapshot>(&message))
        {
            if (snapshot->mTick > mLatestTick)
                ingestSnapshot(*snapshot);
        }
        else if (const auto* inventory = std::get_if<Protocol::InventoryState>(&message))
        {
            // Rebuilding the inventory under a dragged item would drop it, and under the barter window lose
            // the offer; the repair window lists the items themselves, so it opens again over the new ones
            MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
            const bool wait = windows.isDraggingItem() || windows.containsMode(MWGui::GM_Barter)
                || windows.containsMode(MWGui::GM_Enchanting);
            // One held back is older than this: applied later, it would bring back what this changed
            mDeferredInventory.reset();
            if (wait)
                mDeferredInventory = *inventory;
            else if (windows.containsMode(MWGui::GM_Alchemy))
            {
                // It lists the ingredients themselves: opened again over the new ones, with the same picked
                MWGui::alchemyReopening() = true;
                windows.removeGuiMode(MWGui::GM_Alchemy);
                MWGui::alchemyReopening() = false;
                applyInventory(*inventory);
                windows.pushGuiMode(MWGui::GM_Alchemy);
            }
            else if (windows.containsMode(MWGui::GM_Repair) || windows.containsMode(MWGui::GM_Recharge))
            {
                // They hold the tool or soul gem itself: shown again if only wear changed, else opened again
                // with it from the new items
                const MWGui::GuiMode mode
                    = windows.containsMode(MWGui::GM_Repair) ? MWGui::GM_Repair : MWGui::GM_Recharge;
                const MWWorld::Ptr player = MWBase::Environment::get().getWorld()->getPlayerPtr();
                if (updateWear(player.getClass().getInventoryStore(player), *inventory))
                    windows.inventoryUpdated(player);
                else
                {
                    windows.removeGuiMode(mode);
                    applyInventory(*inventory);
                    const MWWorld::Ptr tool = mReopenTool ? ownTool(*mReopenTool) : MWWorld::Ptr();
                    if (!tool.isEmpty())
                        windows.pushGuiMode(mode, tool);
                }
            }
            else if (windows.containsMode(MWGui::GM_MerchantRepair))
            {
                const MWWorld::Ptr repairer = mReopenRepair ? localObject(*mReopenRepair) : MWWorld::Ptr();
                windows.removeGuiMode(MWGui::GM_MerchantRepair);
                applyInventory(*inventory);
                if (!repairer.isEmpty())
                    windows.pushGuiMode(MWGui::GM_MerchantRepair, repairer);
            }
            else
                applyInventory(*inventory);
        }
        else if (const auto* times = std::get_if<Protocol::ResetTimes>(&message))
        {
            // Counted down locally from arrival
            mResetTimes.clear();
            const double at = now();
            for (const Protocol::ResetTimes::Cell& cell : times->mCells)
                mResetTimes[cell.mCell] = cell.mSeconds == 0 ? 0.0 : at + cell.mSeconds;
            mObjectTimes.clear();
            for (const Protocol::ResetTimes::Object& object : times->mObjects)
                mObjectTimes[key(object.mRefNum)] = object.mSeconds == 0 ? 0.0 : at + object.mSeconds;
        }
        else if (const auto* jail = std::get_if<Protocol::JailSentence>(&message))
        {
            // Like the vanilla jail screen: fade out while the server moves the body
            MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
            windows.removeGuiMode(MWGui::GM_Dialogue);
            // No control until the screen comes back, as in vanilla
            MWBase::Environment::get().getInputManager()->toggleControlSwitch("playercontrols", false);
            windows.fadeScreenOut(0.5f);
            windows.fadeScreenIn(0.5f, false, 1.f);
            const auto l10n = MWBase::Environment::get().getL10nManager()->getContext("Mechanics");
            std::string text = l10n->formatMessage("ReleasedFromPrison", { "days" }, { static_cast<int>(jail->mDays) });
            std::map<int, std::pair<int, int>> skills; // by index: value now, total change
            for (const Protocol::JailSentence::Skill& skill : jail->mSkills)
            {
                auto& [value, change] = skills[skill.mSkill];
                value = skill.mValue;
                change += skill.mChange;
            }
            const MWWorld::Store<ESM::Skill>& store = MWBase::Environment::get().getESMStore()->get<ESM::Skill>();
            for (const auto& [index, skill] : skills)
            {
                const ESM::Skill* record = store.search(ESM::Skill::indexToRefId(index));
                if (record == nullptr || skill.second == 0)
                    continue;
                text += "\n"
                    + l10n->formatMessage(skill.second > 0 ? "SkillIncreasedTo" : "SkillDecreasedTo",
                        { "skill", "level" }, { icu::UnicodeString::fromUTF8(record->mName), skill.first });
            }
            mJailMessage = std::make_pair(now() + 1.5, std::move(text));
        }
        else if (const auto* restored = std::get_if<Protocol::ObjectsRestored>(&message))
        {
            // Respawned on the server: show it again, fading in if it was gone here
            MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
            for (const Protocol::RefNum& refNum : restored->mObjects)
            {
                mRemoved.erase(key(refNum));
                const MWWorld::Ptr ptr = worldModel.getPtr(ESM::RefNum{ refNum.mIndex, refNum.mContentFile });
                if (ptr.isEmpty() || !ptr.isInCell())
                    continue;
                const bool gone = ptr.mRef->isDeleted()
                    || (ptr.getClass().isActor() && ptr.getClass().getCreatureStats(ptr).isDead());
                if (ptr.mRef->isDeleted())
                    MWBase::Environment::get().getWorld()->undeleteObject(ptr);
                if (gone)
                    mFading[key(refNum)] = now();
            }
        }
        else if (const auto* removed = std::get_if<Protocol::ObjectsRemoved>(&message))
        {
            for (const Protocol::RefNum& refNum : removed->mObjects)
            {
                if (refNum.mContentFile >= 0)
                {
                    mRemoved.insert(key(refNum));
                    continue;
                }
                // Server-placed: remove our copy
                const auto local = mServerToLocal.find(key(refNum));
                if (local == mServerToLocal.end())
                    continue;
                mRemoved.insert(local->second);
                mLocalToServer.erase(local->second);
                mServerToLocal.erase(local);
            }
            mFramesSinceRemovals = 1000; // apply at the next frame
        }
        else if (const auto* placed = std::get_if<Protocol::ObjectPlaced>(&message))
            applyPlaced(*placed);
        else if (const auto* contents = std::get_if<Protocol::ContainerContents>(&message))
        {
            // Only the latest of a container's contents counts
            std::erase_if(mDeferredContainers, [&](const Protocol::ContainerContents& held) {
                return key(held.mContainer) == key(contents->mContainer);
            });
            if (MWBase::Environment::get().getWindowManager()->isDraggingItem())
                mDeferredContainers.push_back(*contents);
            else
                applyContainer(*contents);
        }
        else if (const auto* character = std::get_if<Protocol::CharacterStats>(&message))
            applyCharacter(*character);
        else if (const auto* sound = std::get_if<Protocol::WorldSound>(&message))
            playSound(*sound);
        else if (const auto* actorEffect = std::get_if<Protocol::ActorEffect>(&message))
            applyActorEffect(*actorEffect);
        else if (const auto* outcome = std::get_if<Protocol::CastOutcome>(&message))
            applyCastOutcome(*outcome);
        else if (const auto* active = std::get_if<Protocol::PlayerActiveSpells>(&message))
            applyActiveSpells(*active);
        else if (const auto* actorEquipment = std::get_if<Protocol::ActorEquipment>(&message))
            applyActorEquipment(*actorEquipment);
        else if (const auto* effect = std::get_if<Protocol::WorldEffect>(&message))
        {
            if (!effect->mModel.empty())
                MWBase::Environment::get().getWorld()->spawnEffect(VFS::Path::Normalized(effect->mModel),
                    effect->mTexture, fromWire(effect->mPosition), effect->mScale, effect->mMagic != 0,
                    effect->mAmbientLight != 0);
        }
        else if (const auto* equipment = std::get_if<Protocol::PlayerEquipment>(&message))
        {
            Puppet& puppet = mPuppets[equipment->mPlayerId];
            puppet.mEquipment = equipment->mItems;
            puppet.mEquipmentChanged = true;
        }
        else if (const auto* joined = std::get_if<Protocol::PlayerJoined>(&message))
        {
            Puppet& puppet = mPuppets[joined->mPlayerId];
            puppet.mName = joined->mName;
            puppet.mLooks = Protocol::PlayerAppearance{ joined->mPlayerId, joined->mRace, joined->mHead, joined->mHair,
                joined->mFemale, {}, joined->mName };
            MWBase::Environment::get().getWindowManager()->messageBox(joined->mName + " joined");
        }
        else if (const auto* left = std::get_if<Protocol::PlayerLeft>(&message))
        {
            const auto found = mPuppets.find(left->mPlayerId);
            if (found != mPuppets.end())
                MWBase::Environment::get().getWindowManager()->messageBox(found->second.mName + " left");
            removePuppet(left->mPlayerId);
        }
    }

    void ClientHook::beforeSimulation(float dt)
    {
        if (mJoining && mJoinWindow)
            updateJoin();
        if (!mWelcomed || mDisconnected)
            return;
        // The server's scripts wait while character creation's menus are open
        if (mChargenMenuOpen)
        {
            MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
            bool open = false;
            for (const MWGui::GuiMode mode : { MWGui::GM_Name, MWGui::GM_Race, MWGui::GM_Class, MWGui::GM_ClassPick,
                     MWGui::GM_ClassCreate, MWGui::GM_ClassGenerate, MWGui::GM_Birth, MWGui::GM_Review })
                open = open || windows.containsMode(mode);
            if (!open)
            {
                mChargenMenuOpen = false;
                Protocol::ChargenChoice done;
                done.mKind = Protocol::ChargenChoice::sDone;
                if (mEndpoint)
                    mEndpoint->send(
                        mConnection, Protocol::encode(Protocol::ClientMessage(done)), Net::Delivery::Reliable);
            }
        }
        // Kept to compare with the server's answer to this input
        const MWWorld::Ptr player = MWBase::Environment::get().getWorld()->getPlayerPtr();
        if (mSequence > 0)
            mPredicted[mSequence] = player.getRefData().getPosition().asVec3();

        // Read here: mechanics clear the jump control once it starts, before afterMechanics
        if (const auto* controls = MWBase::Environment::get().getLuaManager()->getActorControls(player))
        {
            if (controls->mJump && !mJumpHeld)
                ++mJumps;
            mJumpHeld = controls->mJump;
            // A click can start and end between two server ticks
            const bool attacking = controls->mUse != MWMechanics::AttackType::NoAttack;
            if (attacking && !mAttackHeld)
            {
                ++mAttacks;
                reportToolTarget(player);
            }
            mAttackHeld = attacking;
        }

        if (mPendingCorrection.length2() > 0.25f)
        {
            const osg::Vec3f step = mPendingCorrection * std::min(1.f, dt * correctionRate);
            MWBase::Environment::get().getWorld()->moveObjectBy(player, step, false);
            for (auto& [sequence, position] : mPredicted)
                position += step;
            mPendingCorrection -= step;
        }

        // Menus pause through Lua pause tags, message boxes and the console directly; the shared world keeps running
        MWWorld::DateTimeManager& time = *MWBase::Environment::get().getWorld()->getTimeManager();
        time.setPausedOnlyWithoutGame(true);
        while (!time.getPausedTags().empty())
            time.unpause(*time.getPausedTags().begin());

        // Log frames where the hook takes over 2 ms, at most twice a second
        double marks[9];
        int marked = 0;
        const auto mark = [&] { marks[marked++] = now(); };
        mark();
        poll();
        mark();
        applyRemovals();
        applyObjectMoves();
        resolveBolts();
        mark();
        applyPhase();
        mark();
        reportUnequips();
        mark();
        // As in vanilla, an item dragged out of a container is taken at once; server updates
        // wait for the drop so the drag goes on.
        reportContainerMoves();
        if (!MWBase::Environment::get().getWindowManager()->isDraggingItem()
            && !MWBase::Environment::get().getWindowManager()->containsMode(MWGui::GM_Barter)
            && !MWBase::Environment::get().getWindowManager()->containsMode(MWGui::GM_Enchanting))
            applyDeferredItems();
        mark();
        reportSelectedMagic();
        mark();
        if (mClockOffset)
        {
            const double renderTime = now() + *mClockOffset - interpolationDelay;
            for (auto& [id, puppet] : mPuppets)
                drawPuppet(puppet, renderTime);
            mark();
            drawActors(renderTime);
            mark();
        }
        logSceneEvents();
        const double total = marks[marked - 1] - marks[0];
        if (total > 0.002 && marks[0] - mSlowFrameLogged > 0.5)
        {
            mSlowFrameLogged = marks[0];
            static constexpr const char* names[] = { "poll", "removals", "phase", "unequips", "container moves",
                "selected magic", "puppets", "actors" };
            std::string parts;
            for (int i = 1; i < marked; ++i)
                parts += std::string(i > 1 ? ", " : "") + names[i - 1] + " "
                    + std::to_string(static_cast<int>((marks[i] - marks[i - 1]) * 1e6)) + " us";
            Log(Debug::Info) << "Multiplayer: slow frame in the hook, " << static_cast<int>(total * 1e6) << " us ("
                             << parts << "; " << mEvents.size() << " network events, " << mActorTracks.size()
                             << " actors, " << mPuppets.size() << " players)";
        }
    }

    double ClientHook::now() const
    {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    void ClientHook::ingestSnapshot(const Protocol::Snapshot& snapshot)
    {
        mLatestTick = snapshot.mTick;
        const double serverTime = snapshot.mTick / static_cast<double>(mWelcome.mTickRate);

        // Smoothed so network jitter doesn't shake what's drawn
        const double offset = serverTime - now();
        if (!mClockOffset || std::abs(offset - *mClockOffset) > 1.0)
            mClockOffset = offset;
        else
            *mClockOffset += (offset - *mClockOffset) * 0.05;

        if (!followTeleport(snapshot))
            correctSelf(snapshot);
        applyOwnStats(snapshot);
        for (auto& [id, puppet] : mPuppets)
            puppet.mInView = false;
        for (const Protocol::PlayerState& state : snapshot.mPlayers)
        {
            Puppet& puppet = mPuppets[state.mPlayerId];
            puppet.mTrack.push({ serverTime, fromWire(state.mPosition), state.mYaw });
            puppet.mLastState = state;
            puppet.mInView = true;
        }
        for (const Protocol::ActorState& state : snapshot.mActors)
        {
            mActorTracks[key(state.mRefNum)].push({ serverTime, fromWire(state.mPosition), state.mYaw });
            ActorStatus& status = mActorStatus[key(state.mRefNum)];
            status.mHealth = state.mHealth;
            status.mFlags = state.mFlags;
            status.mStance = state.mStance;
            status.mPitch = state.mPitch;
            status.mSpell = state.mSpell;
            status.mIdle = state.mIdle;
        }
        applyDoors(snapshot);
    }

    void ClientHook::applyOwnStats(const Protocol::Snapshot& snapshot)
    {
        const MWWorld::Ptr player = MWBase::Environment::get().getWorld()->getPlayerPtr();
        MWMechanics::CreatureStats& stats = player.getClass().getCreatureStats(player);
        if (!snapshot.mDead && stats.isDead())
        {
            MWBase::Environment::get().getMechanicsManager()->resurrect(player);
            // The engine ends the game on death; resume as after the Resurrect command
            MWBase::StateManager& state = *MWBase::Environment::get().getStateManager();
            if (state.getState() == MWBase::StateManager::State_Ended)
                state.resumeGame();
            Log(Debug::Info) << "Multiplayer: respawned";
        }
        else if (snapshot.mDead && !stats.isDead())
            Log(Debug::Info) << "Multiplayer: died"; // the server says where it will wake
        // Once per hit, as vanilla does for the player
        const std::uint8_t started = snapshot.mReactions & ~mAppliedReactions;
        if (started & Protocol::Input::sHit)
            stats.setHitRecovery(true);
        if (started & Protocol::Input::sKnockdown)
            stats.setKnockedDown(true);
        mAppliedReactions = snapshot.mReactions;

        const float values[3][2] = { { snapshot.mStats.mHealth, snapshot.mStats.mHealthBase },
            { snapshot.mStats.mMagicka, snapshot.mStats.mMagickaBase },
            { snapshot.mStats.mFatigue, snapshot.mStats.mFatigueBase } };
        for (int i = 0; i < 3; ++i)
        {
            const float current = (i == 0 && snapshot.mDead) ? 0.f : values[i][0];
            const MWMechanics::DynamicStat<float>& stat = stats.getDynamic(i);
            if (std::abs(stat.getCurrent() - current) > 0.01f || std::abs(stat.getModified() - values[i][1]) > 0.01f)
                stats.setDynamic(i, MWMechanics::DynamicStat<float>(values[i][1], 0.f, current)); // base, modifier
        }
    }

    void ClientHook::applyActiveSpells(const Protocol::PlayerActiveSpells& active)
    {
        // The server's spells on the player: the HUD shows them and their effects apply here,
        // while what they do to the world stays on the server.
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        const MWWorld::Ptr player = world.getPlayerPtr();
        MWMechanics::ActiveSpells& spells = player.getClass().getCreatureStats(player).getActiveSpells();
        std::set<std::string> wanted;
        for (const Protocol::ActiveSpellState& spell : active.mSpells)
            wanted.insert(spell.mId);
        for (auto it = mMirroredSpells.begin(); it != mMirroredSpells.end();)
        {
            if (wanted.count(it->first) != 0)
            {
                ++it;
                continue;
            }
            spells.removeEffectsByActiveSpellId(player, it->second);
            it = mMirroredSpells.erase(it);
        }
        // The server owns every temporary spell on the player: one it didn't send goes
        std::set<ESM::RefId> mirrored;
        for (const auto& [server, local] : mMirroredSpells)
            mirrored.insert(local);
        std::vector<ESM::RefId> strays;
        for (const MWMechanics::ActiveSpells::ActiveSpellParams& spell : spells)
            if (spell.hasFlag(ESM::ActiveSpells::Flag_Temporary) && !mirrored.contains(spell.getActiveSpellId()))
                strays.push_back(spell.getActiveSpellId());
        for (const ESM::RefId& stray : strays)
            spells.removeEffectsByActiveSpellId(player, stray);
        if (!strays.empty())
            Log(Debug::Info) << "Multiplayer: removed " << strays.size() << " active spells the server didn't send";
        ESM::ActiveSpells added;
        for (const Protocol::ActiveSpellState& spell : active.mSpells)
        {
            if (mMirroredSpells.count(spell.mId) != 0)
                continue;
            ESM::ActiveSpells::ActiveSpellParams params;
            params.mActiveSpellId = world.getStore().generateId(); // its own, apart from this client's spells
            params.mSourceSpellId = ESM::RefId::deserializeText(spell.mSource);
            params.mDisplayName = spell.mName;
            params.mFlags = static_cast<ESM::ActiveSpells::Flags>(spell.mFlags);
            params.mWorsenings = -1;
            for (const Protocol::ActiveEffectState& state : spell.mEffects)
            {
                ESM::ActiveEffect effect;
                effect.mEffectId = ESM::RefId::deserializeText(state.mEffectId);
                effect.mArg = ESM::RefId::deserializeText(state.mArg);
                // The server already rolled magnitude and applied resistances and reflection
                effect.mMagnitude = effect.mMinMagnitude = effect.mMaxMagnitude = state.mMagnitude;
                effect.mDuration = state.mDuration;
                effect.mTimeLeft = state.mTimeLeft;
                effect.mEffectIndex = state.mIndex;
                effect.mFlags = ESM::ActiveEffect::Flag_Ignore_Resistances | ESM::ActiveEffect::Flag_Ignore_Reflect
                    | ESM::ActiveEffect::Flag_Ignore_SpellAbsorption;
                params.mEffects.push_back(effect);
            }
            mMirroredSpells[spell.mId] = params.mActiveSpellId;
            added.mSpells.push_back(std::move(params));
        }
        if (!added.mSpells.empty())
            spells.readState(added);
    }

    void ClientHook::applyActorEquipment(const Protocol::ActorEquipment& equipment)
    {
        // Match each slot to the server's, adding missing items to our copy of the inventory
        const MWWorld::Ptr actor = localObject(equipment.mActor);
        if (actor.isEmpty() || !actor.isInCell()
            || !MWBase::Environment::get().getWorldScene()->isCellActive(*actor.getCell()))
        {
            // Not loaded here yet: dress it when it is
            mPendingEquipment[key(equipment.mActor)] = equipment;
            return;
        }
        mPendingEquipment.erase(key(equipment.mActor));
        ++mSceneEvents.mEquipment;
        if (!actor.getClass().hasInventoryStore(actor))
            return;
        MWWorld::InventoryStore& inventory = actor.getClass().getInventoryStore(actor);
        const MWWorld::ESMStore& records = *MWBase::Environment::get().getESMStore();
        std::array<ESM::RefId, MWWorld::InventoryStore::Slots> wanted;
        for (const Protocol::InventoryItem& item : equipment.mItems)
        {
            if (item.mSlot >= 0 && item.mSlot < MWWorld::InventoryStore::Slots)
                wanted[item.mSlot] = ESM::RefId::deserializeText(item.mRecord);
        }
        for (int slot = 0; slot < MWWorld::InventoryStore::Slots; ++slot)
        {
            const MWWorld::ContainerStoreIterator current = inventory.getSlot(slot);
            const ESM::RefId currentId = current == inventory.end() ? ESM::RefId() : current->getCellRef().getRefId();
            if (currentId == wanted[slot])
                continue;
            if (wanted[slot].empty())
            {
                // Unequipping fires the event that redraws the NPC without the item
                inventory.unequipSlot(slot);
                continue;
            }
            if (records.find(wanted[slot]) == 0)
                continue;
            MWWorld::ContainerStoreIterator item = inventory.begin();
            for (; item != inventory.end(); ++item)
            {
                if (item->getCellRef().getRefId() == wanted[slot])
                    break;
            }
            if (item == inventory.end())
                item = static_cast<MWWorld::ContainerStore&>(inventory).add(wanted[slot], 1, false);
            try
            {
                inventory.equip(slot, item);
            }
            catch (const std::exception& e)
            {
                Log(Debug::Warning) << "Multiplayer: could not dress " << actor.getCellRef().getRefId() << " in "
                                    << wanted[slot] << ": " << e.what();
            }
        }
    }

    void ClientHook::updateMap()
    {
        const double time = now();
        const MWWorld::CellStore* cell = MWBase::Environment::get().getWorld()->getPlayerPtr().getCell();
        if (cell == nullptr)
            return;
        if (cell != mMapCell)
        {
            if (mMapCell != nullptr && (!cell->isExterior() || !mMapCell->isExterior()))
                mMapDue = std::min(mMapDue, time);
            mMapCell = cell;
        }
        if (!mMapPrepared)
        {
            if (time >= mMapDue)
            {
                // As a save does: the global map's PNG is written on a worker meanwhile
                MWBase::Environment::get().getWindowManager()->asyncPrepareSaveMap();
                mMapPrepared = time;
            }
            return;
        }
        if (time - *mMapPrepared < 1.0)
            return;
        mMapPrepared.reset();
        mMapDue = time + mapSaveInterval;
        sendMap();
    }

    void ClientHook::sendMap()
    {
        if (!mEndpoint || mDisconnected)
            return;
        try
        {
            queueMap();
        }
        catch (const std::exception& e)
        {
            Log(Debug::Warning) << "Multiplayer: cannot save the explored map: " << e.what();
        }
    }

    void ClientHook::queueMap()
    {
        // Savegame records: the global map and markers, then each cell's fog
        MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
        for (MWWorld::CellStore* active : MWBase::Environment::get().getWorldScene()->getActiveCells())
            windows.writeFog(active);
        std::ostringstream stream;
        ESM::ESMWriter writer;
        writer.setFormatVersion(ESM::CurrentSaveGameFormatVersion);
        writer.setVersion(0);
        writer.setType(0);
        writer.setAuthor("");
        writer.setDescription("");
        writer.save(stream);
        Loading::Listener progress;
        windows.write(writer, progress);
        MWBase::Environment::get().getWorldModel()->forEachLoadedCellStore([&](MWWorld::CellStore& cell) {
            if (cell.getFog() == nullptr)
                return;
            writer.startRecord(ESM::REC_CSTA);
            writer.writeCellId(cell.getCell()->getId());
            cell.writeFog(writer);
            writer.endRecord(ESM::REC_CSTA);
        });
        writer.close();
        const std::string map = stream.str();
        const std::size_t hash = std::hash<std::string>{}(map);
        if (hash == mSentMap)
            return;
        if (map.size() > Protocol::maxMapBytes)
        {
            Log(Debug::Warning) << "Multiplayer: the explored map is too large to keep (" << map.size() << " bytes)";
            return;
        }
        // A newer map starts over; the server drops the older one's pieces
        mMapOut = map;
        mMapOutSent = 0;
        mSentMap = hash;
    }

    void ClientHook::pumpMap()
    {
        while (mMapOutSent < mMapOut.size() && mEndpoint && !mDisconnected
            && mEndpoint->unacknowledged(mConnection) < Protocol::mapBacklog)
        {
            const auto* bytes = reinterpret_cast<const std::byte*>(mMapOut.data());
            const std::size_t end = std::min(mMapOut.size(), mMapOutSent + Protocol::maxMapPiece);
            mEndpoint->send(mConnection,
                Protocol::encode(Protocol::ClientMessage(Protocol::MapPiece{ static_cast<std::uint32_t>(mMapOut.size()),
                    static_cast<std::uint32_t>(mMapOutSent), std::vector<std::byte>(bytes + mMapOutSent, bytes + end) })),
                Net::Delivery::Reliable);
            mMapOutSent = end;
        }
        if (mMapOutSent >= mMapOut.size())
        {
            mMapOut.clear();
            mMapOutSent = 0;
        }
    }

    void ClientHook::applyMap()
    {
        if (mMapIn.empty())
            return;
        try
        {
            ESM::ESMReader reader;
            reader.open(std::make_unique<std::istringstream>(
                            std::string(reinterpret_cast<const char*>(mMapIn.data()), mMapIn.size())),
                "map");
            MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
            MWWorld::WorldModel& cells = *MWBase::Environment::get().getWorldModel();
            while (reader.hasMoreRecs())
            {
                const std::uint32_t type = reader.getRecName().toInt();
                reader.getRecHeader();
                if (type == ESM::REC_GMAP || type == ESM::REC_MARK)
                    windows.readRecord(reader, type);
                else if (type == ESM::REC_CSTA)
                {
                    const ESM::RefId id = reader.getCellId();
                    if (MWWorld::CellStore* cell = cells.findCell(id, false))
                        cell->readFog(reader);
                    else
                        reader.skipRecord();
                }
                else
                    reader.skipRecord();
            }
            Log(Debug::Info) << "Multiplayer: the explored map is back (" << mMapIn.size() / 1024 << " KiB)";
        }
        catch (const std::exception& e)
        {
            Log(Debug::Warning) << "Multiplayer: cannot read the explored map: " << e.what();
        }
        mMapIn.clear();
    }

    void ClientHook::applyJournal(const Protocol::JournalState& state)
    {
        // Vanilla save records; replaces our journal
        MWBase::Journal& journal = *MWBase::Environment::get().getJournal();
        try
        {
            ESM::ESMReader reader;
            reader.open(std::make_unique<std::istringstream>(
                            std::string(reinterpret_cast<const char*>(state.mRecords.data()), state.mRecords.size())),
                "journal");
            journal.clear();
            while (reader.hasMoreRecs())
            {
                const ESM::NAME name = reader.getRecName();
                reader.getRecHeader();
                if (name.toInt() == ESM::REC_JOUR || name.toInt() == ESM::REC_QUES)
                    journal.readRecord(reader, name.toInt());
                else
                    reader.skipRecord();
            }
        }
        catch (const std::exception& e)
        {
            Log(Debug::Error) << "Multiplayer: cannot read the journal the server sent: " << e.what();
        }
    }

    void ClientHook::reportSelectedMagic()
    {
        // The server does the casting
        MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
        Protocol::SelectMagic selected;
        const MWWorld::Ptr& item = windows.getSelectedEnchantItem();
        if (!item.isEmpty())
            selected.mItem = item.getCellRef().getRefId().serializeText();
        else
            selected.mSpell = windows.getSelectedSpell().serializeText();
        if (selected.mSpell == mSentMagic.mSpell && selected.mItem == mSentMagic.mItem)
            return;
        mSentMagic = selected;
        if (mEndpoint && !mDisconnected && (!selected.mSpell.empty() || !selected.mItem.empty()))
            mEndpoint->send(mConnection, Protocol::encode(Protocol::ClientMessage(selected)), Net::Delivery::Reliable);
    }

    void ClientHook::applyCastOutcome(const Protocol::CastOutcome& outcome)
    {
        MWWorld::Ptr caster;
        if (outcome.mAttach == 2)
        {
            if (outcome.mPlayerId == mWelcome.mPlayerId)
                caster = MWBase::Environment::get().getWorld()->getPlayerPtr();
            else if (const auto puppet = mPuppets.find(outcome.mPlayerId);
                puppet != mPuppets.end() && puppet->second.mRefNum)
                caster = MWBase::Environment::get().getWorldModel()->getPtr(*puppet->second.mRefNum);
        }
        else
            caster = localObject(outcome.mObject);
        if (caster.isEmpty() || !caster.isInCell())
            return;
        PendingBolt& pending = mBolts[caster.mRef];
        pending.mCaster = caster;
        pending.mOutcomes.push_back(PendingBolt::Outcome{ outcome.mSucceeded != 0, now() });
    }

    void ClientHook::resolveBolts()
    {
        // Pair each local release with the server's outcome, whichever comes first
        constexpr double patience = 2.0; // seconds either waits for the other
        const double at = now();
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        for (auto it = mBolts.begin(); it != mBolts.end();)
        {
            PendingBolt& pending = it->second;
            while (!pending.mReleases.empty() && !pending.mOutcomes.empty())
            {
                const PendingBolt::Release release = pending.mReleases.front();
                const bool succeeded = pending.mOutcomes.front().mSucceeded;
                pending.mReleases.pop_front();
                pending.mOutcomes.pop_front();
                MWWorld::Ptr caster = pending.mCaster;
                if (caster.isEmpty() || !caster.isInCell() || caster.mRef->isDeleted()
                    || !MWBase::Environment::get().getWorldScene()->isCellActive(*caster.getCell()))
                    continue; // gone from view meanwhile
                if (succeeded)
                    world.launchMagicBolt(release.mSource, caster, osg::Vec3f(0, 1, 0), release.mItem, std::nullopt);
                else if (const ESM::Spell* spell = world.getStore().get<ESM::Spell>().search(release.mSource))
                {
                    const ESM::RefId school = MWMechanics::getSpellSchool(spell, caster);
                    if (const ESM::Skill* skill = world.getStore().get<ESM::Skill>().search(school); skill && skill->mSchool)
                        MWBase::Environment::get().getSoundManager()->playSound3D(
                            caster, skill->mSchool->mFailureSound, 1.0f, 1.0f);
                }
            }
            while (!pending.mReleases.empty() && at - pending.mReleases.front().mAt > patience)
                pending.mReleases.pop_front();
            while (!pending.mOutcomes.empty() && at - pending.mOutcomes.front().mAt > patience)
                pending.mOutcomes.pop_front();
            if (pending.mReleases.empty() && pending.mOutcomes.empty())
                it = mBolts.erase(it);
            else
                ++it;
        }
    }

    void ClientHook::applyActorEffect(const Protocol::ActorEffect& effect)
    {
        MWWorld::Ptr target;
        if (effect.mAttach == 2)
        {
            if (effect.mPlayerId == mWelcome.mPlayerId)
                target = MWBase::Environment::get().getWorld()->getPlayerPtr();
            else if (const auto puppet = mPuppets.find(effect.mPlayerId);
                puppet != mPuppets.end() && puppet->second.mRefNum)
                target = MWBase::Environment::get().getWorldModel()->getPtr(*puppet->second.mRefNum);
        }
        else
            target = localObject(effect.mObject);
        if (target.isEmpty() || !target.isInCell())
            return;
        MWRender::Animation* animation = MWBase::Environment::get().getWorld()->getAnimation(target);
        if (animation == nullptr)
            return;
        if (effect.mRemove)
        {
            animation->removeEffect(effect.mEffectId);
            return;
        }
        if (!effect.mModel.empty())
            animation->addEffect(effect.mModel, effect.mEffectId, effect.mLoop != 0, effect.mBone, effect.mTexture,
                effect.mAmbientLight != 0);
    }

    Protocol::RefNum ClientHook::serverRef(const MWWorld::Ptr& object) const
    {
        // The content's RefNum, or the server's for a copy we placed
        const ESM::RefNum refNum = object.getCellRef().getRefNum();
        Protocol::RefNum server{ refNum.mIndex, refNum.mContentFile };
        if (const auto known = mLocalToServer.find(key(server)); known != mLocalToServer.end())
            server = { static_cast<std::uint32_t>(known->second & 0xffffffffu),
                static_cast<std::int32_t>(known->second >> 32) };
        return server;
    }

    Protocol::InventoryItem ClientHook::wireItem(const MWWorld::Ptr& item, int count)
    {
        Protocol::InventoryItem wire;
        const MWWorld::CellRef& ref = item.getCellRef();
        wire.mRecord = ref.getRefId().serializeText();
        wire.mCount = count;
        if (item.getClass().hasItemHealth(item))
            wire.mCharge = ref.getCharge();
        wire.mEnchantCharge = ref.getEnchantmentCharge();
        if (!ref.getSoul().empty())
            wire.mSoul = ref.getSoul().serializeText();
        return wire;
    }

    void ClientHook::applyAppearance(const Protocol::PlayerAppearance& looks)
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        if (looks.mPlayerId == mWelcome.mPlayerId)
        {
            // Its own, as the server built it (character creation's menus already showed it here), with its name
            // (the review menu and papers read it)
            if (!looks.mName.empty())
                mName = looks.mName;
            const MWWorld::Ptr player = world.getPlayerPtr();
            ESM::NPC record = *player.get<ESM::NPC>()->mBase;
            if (!mName.empty() && record.mName != mName)
            {
                record.mName = mName;
                world.getStore().insert(record);
            }
            const ESM::RefId race = ESM::RefId::deserializeText(looks.mRace);
            const ESM::RefId head = ESM::RefId::deserializeText(looks.mHead);
            const ESM::RefId hair = ESM::RefId::deserializeText(looks.mHair);
            if (!race.empty()
                && (record.mRace != race || record.mHead != head || record.mHair != hair
                    || record.isMale() != (looks.mFemale == 0)))
            {
                record.mRace = race;
                record.mHead = head;
                record.mHair = hair;
                record.setIsMale(looks.mFemale == 0);
                world.getStore().insert(record);
                world.renderPlayer();
            }
            if (!looks.mBirthsign.empty())
                world.getPlayer().setBirthSign(ESM::RefId::deserializeText(looks.mBirthsign));
            return;
        }
        // Another player's: its body is made again with them
        const auto found = mPuppets.find(looks.mPlayerId);
        if (found == mPuppets.end())
            return;
        Puppet& puppet = found->second;
        bool changed = puppet.mLooks.mRace != looks.mRace || puppet.mLooks.mHead != looks.mHead
            || puppet.mLooks.mHair != looks.mHair || puppet.mLooks.mFemale != looks.mFemale;
        if (!looks.mName.empty() && looks.mName != puppet.mName)
        {
            MWBase::Environment::get().getWindowManager()->messageBox(puppet.mName + " is now " + looks.mName);
            puppet.mName = looks.mName;
            changed = true;
        }
        puppet.mLooks = looks;
        if (!changed || !puppet.mRefNum)
            return;
        const MWWorld::Ptr body = MWBase::Environment::get().getWorldModel()->getPtr(*puppet.mRefNum);
        if (!body.isEmpty() && body.isInCell())
        {
            world.removeRemotePlayer(body);
            world.deleteObject(body);
        }
        puppet.mRefNum.reset();
        puppet.mEquipmentChanged = true;
    }

    void ClientHook::applyControls(const Protocol::ControlState& state)
    {
        // What the character's scripts let it do: move, look, fight, cast, and which menus it has
        MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
        if (state.mChargen && !mInChargen)
            windows.setNewGame(true);
        mInChargen = state.mChargen != 0;
        MWBase::InputManager& input = *MWBase::Environment::get().getInputManager();
        for (const auto& [name, enabled] : state.mSwitches)
            input.toggleControlSwitch(name, enabled != 0);
        windows.disallowAll();
        if (state.mAllowedWindows != 0)
            windows.allow(static_cast<MWGui::GuiWindow>(state.mAllowedWindows));
    }

    void ClientHook::openChargenMenu(std::uint8_t mode)
    {
        MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
        if (!mInChargen)
        {
            windows.setNewGame(true);
            mInChargen = true;
        }
        windows.pushGuiMode(static_cast<MWGui::GuiMode>(mode));
        mChargenMenuOpen = true;
    }

    void ClientHook::applyClock(const Protocol::WorldClock& clock, bool joining)
    {
        // The time runs here too; set it only when it has drifted (a paused menu, a slow frame)
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        MWWorld::DateTimeManager& time = *world.getTimeManager();
        const double serverHours = clock.mDaysPassed * 24.0 + clock.mHour;
        const double hereHours = time.getGameTime() / 3600.0;
        if (joining || std::abs(serverHours - hereHours) > 0.05)
        {
            world.setGlobalInt(MWWorld::Globals::sYear, clock.mYear);
            world.setGlobalInt(MWWorld::Globals::sMonth, clock.mMonth);
            world.setGlobalInt(MWWorld::Globals::sDay, clock.mDay);
            world.setGlobalInt(MWWorld::Globals::sDaysPassed, clock.mDaysPassed);
            world.setGlobalFloat(MWWorld::Globals::sGameHour, clock.mHour);
        }
        if (time.getGameTimeScale() != clock.mTimeScale)
            world.setGlobalFloat(MWWorld::Globals::sTimeScale, clock.mTimeScale);
        // Each region's weather; the one here changes as ChangeWeather changes it
        for (const Protocol::WorldClock::RegionWeather& weather : clock.mWeather)
        {
            const ESM::RefId region = ESM::RefId::deserializeText(weather.mRegion);
            const ESM::RefId id = ESM::RefId::deserializeText(weather.mWeather);
            if (world.getRegionWeather(region) != id)
                world.changeWeather(region, id);
        }
    }

    void ClientHook::applyPickpocket(const Protocol::PickpocketState& state)
    {
        MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
        const MWWorld::Ptr victim = localObject(state.mActor);
        if (!state.mOpen)
        {
            // Caught: the window closes without a last look
            if (mPickpocketVictim && key(*mPickpocketVictim) == key(state.mActor))
            {
                mPickpocketVictim.reset();
                windows.removeGuiMode(MWGui::GM_Container);
            }
            return;
        }
        if (victim.isEmpty() || !victim.getClass().isNpc())
            return;
        // Its unequipped items here become the ones the server says it noticed
        MWWorld::InventoryStore& inventory = victim.getClass().getInventoryStore(victim);
        std::vector<MWWorld::Ptr> old;
        for (const MWWorld::Ptr& item : inventory)
            if (!inventory.isEquipped(item))
                old.push_back(item);
        for (const MWWorld::Ptr& item : old)
            inventory.remove(item, item.getCellRef().getCount());
        const MWWorld::ESMStore& records = *MWBase::Environment::get().getESMStore();
        for (const Protocol::InventoryItem& item : state.mItems)
            if (records.find(ESM::RefId::deserializeText(item.mRecord)) != 0)
                addItem(static_cast<MWWorld::ContainerStore&>(inventory), item, item.mCount);
        windows.inventoryUpdated(victim);
        const bool open = mPickpocketVictim && key(*mPickpocketVictim) == key(state.mActor)
            && windows.containsMode(MWGui::GM_Container);
        mPickpocketVictim = state.mActor;
        if (!open)
            windows.pushGuiMode(MWGui::GM_Container, victim);
    }

    MWWorld::Ptr ClientHook::ownTool(const Protocol::InventoryItem& wanted)
    {
        // The player's stack of it, the most worn first: a used tool was split from its stack
        const MWWorld::Ptr player = MWBase::Environment::get().getWorld()->getPlayerPtr();
        MWWorld::Ptr found;
        for (const MWWorld::Ptr& item : player.getClass().getContainerStore(player))
        {
            const MWWorld::CellRef& ref = item.getCellRef();
            const std::string soul = ref.getSoul().empty() ? std::string() : ref.getSoul().serializeText();
            if (!Misc::StringUtils::ciEqual(ref.getRefId().serializeText(), wanted.mRecord) || soul != wanted.mSoul)
                continue;
            if (found.isEmpty()
                || (item.getClass().hasItemHealth(item)
                    && item.getClass().getItemHealth(item) < found.getClass().getItemHealth(found)))
                found = item;
        }
        return found;
    }

    void ClientHook::openService(const Protocol::ServiceOpen& service)
    {
        MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
        // One's own apparatus, repair tool or filled soul gem used: its window, as its use action opens it
        if (service.mService == MWGui::sAlchemy)
        {
            windows.pushGuiMode(MWGui::GM_Alchemy);
            return;
        }
        if (service.mService == MWGui::sSelfRepair || service.mService == MWGui::sSoulGem)
        {
            const MWWorld::Ptr tool = service.mGoods.empty() ? MWWorld::Ptr() : ownTool(service.mGoods.front());
            if (tool.isEmpty())
                return;
            mReopenTool = service.mGoods.front();
            if (service.mService == MWGui::sSelfRepair)
                windows.pushGuiMode(MWGui::GM_Repair, tool);
            else
                windows.showSoulgemDialog(tool);
            return;
        }
        const MWWorld::Ptr actor = localObject(service.mActor);
        if (actor.isEmpty() || !actor.getClass().isActor())
            return;
        if (service.mService == MWBase::DialogueManager::Barter)
        {
            // Its goods as the server has them: what it carries unequipped, and its containers'
            MWWorld::ContainerStore& store = actor.getClass().getContainerStore(actor);
            MWWorld::InventoryStore* inventory
                = actor.getClass().hasInventoryStore(actor) ? &actor.getClass().getInventoryStore(actor) : nullptr;
            std::vector<MWWorld::Ptr> old;
            for (const MWWorld::Ptr& item : store)
                if (inventory == nullptr || !inventory->isEquipped(item))
                    old.push_back(item);
            for (const MWWorld::Ptr& item : old)
                store.remove(item, item.getCellRef().getCount());
            const MWWorld::ESMStore& records = *MWBase::Environment::get().getESMStore();
            for (const Protocol::InventoryItem& good : service.mGoods)
            {
                const ESM::RefId record = ESM::RefId::deserializeText(good.mRecord);
                if (records.find(record) == 0)
                    continue;
                MWWorld::ManualRef ref(records, record, good.mCount);
                MWWorld::CellRef& cellRef = ref.getPtr().getCellRef();
                if (good.mCharge != -1)
                    cellRef.setCharge(good.mCharge);
                cellRef.setEnchantmentCharge(good.mEnchantCharge);
                if (!good.mSoul.empty())
                    cellRef.setSoul(ESM::RefId::deserializeText(good.mSoul));
                store.add(ref.getPtr(), good.mCount, false);
            }
            actor.getClass().getCreatureStats(actor).setGoldPool(service.mGold);
            windows.pushGuiMode(MWGui::GM_Barter, actor);
            return;
        }
        actor.getClass().getCreatureStats(actor).setGoldPool(service.mGold);
        if (service.mService == MWBase::DialogueManager::Repair)
            mReopenRepair = service.mActor;
        switch (service.mService)
        {
            case MWBase::DialogueManager::Spells:
                windows.pushGuiMode(MWGui::GM_SpellBuying, actor);
                break;
            case MWBase::DialogueManager::Spellmaking:
                windows.pushGuiMode(MWGui::GM_SpellCreation, actor);
                break;
            case MWBase::DialogueManager::Enchanting:
                windows.pushGuiMode(MWGui::GM_Enchanting, actor);
                break;
            case MWBase::DialogueManager::Training:
                windows.pushGuiMode(MWGui::GM_Training, actor);
                break;
            case MWBase::DialogueManager::Repair:
                windows.pushGuiMode(MWGui::GM_MerchantRepair, actor);
                break;
            case MWBase::DialogueManager::Travel:
                windows.pushGuiMode(MWGui::GM_Travel, actor);
                break;
            default:
                break;
        }
    }

    void ClientHook::serviceDone(const Protocol::ServiceDone& done)
    {
        MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
        // Brewing: the result code, as AlchemyWindow::createPotions shows it
        if (done.mService == MWGui::sAlchemy)
        {
            switch (static_cast<MWMechanics::Alchemy::Result>(done.mDone))
            {
                case MWMechanics::Alchemy::Result_NoName:
                    windows.messageBox("#{sNotifyMessage37}");
                    break;
                case MWMechanics::Alchemy::Result_NoMortarAndPestle:
                    windows.messageBox("#{sNotifyMessage45}");
                    break;
                case MWMechanics::Alchemy::Result_LessThanTwoIngredients:
                    windows.messageBox("#{sNotifyMessage6a}");
                    break;
                case MWMechanics::Alchemy::Result_Success:
                    windows.playSound(ESM::RefId::stringRefId("potion success"));
                    windows.messageBox(done.mId == "1" ? "#{sPotionSuccess}" : "#{sPotionSuccess} (" + done.mId + ")");
                    break;
                default:
                    windows.messageBox("#{sNotifyMessage8}");
                    windows.playSound(ESM::RefId::stringRefId("potion fail"));
                    break;
            }
            return;
        }
        // Repairing and recharging: 1 done, 2 the roll failed; the server's notice tells which
        if (done.mService == MWGui::sSelfRepair || done.mService == MWGui::sRecharge)
        {
            const bool repairing = done.mService == MWGui::sSelfRepair;
            if (done.mDone == 1)
                windows.playSound(ESM::RefId::stringRefId(repairing ? "Repair" : "Enchant Success"));
            else if (done.mDone == 2)
                windows.playSound(ESM::RefId::stringRefId(repairing ? "Repair Fail" : "Enchant Fail"));
            return;
        }
        // Enchanting: 1 made, 2 the roll failed (the soul is spent), 3 stolen goods taken back
        if (done.mService == MWBase::DialogueManager::Enchanting)
        {
            if (done.mDone == 1)
            {
                windows.playSound(ESM::RefId::stringRefId("enchant success"));
                windows.messageBox("#{sEnchantmentMenu12}");
                windows.removeGuiMode(MWGui::GM_Enchanting);
            }
            else if (done.mDone == 2)
            {
                windows.playSound(ESM::RefId::stringRefId("enchant fail"));
                windows.messageBox("#{sNotifyMessage34}");
                windows.removeGuiMode(MWGui::GM_Enchanting);
            }
            else if (done.mDone == 3)
            {
                windows.removeGuiMode(MWGui::GM_Enchanting);
                windows.exitCurrentGuiMode();
            }
            return;
        }
        // As each window finishes; the server's inventory, stats and position follow
        if (!done.mDone)
            return; // its notice says why
        const MWWorld::Ptr actor = localObject(done.mActor);
        const MWWorld::Ptr player = MWBase::Environment::get().getWorld()->getPlayerPtr();
        switch (done.mService)
        {
            case MWBase::DialogueManager::Training:
                windows.fadeScreenOut(0.2f);
                windows.fadeScreenIn(0.2f, false, 0.2f);
                windows.removeGuiMode(MWGui::GM_Training);
                windows.exitCurrentGuiMode();
                break;
            case MWBase::DialogueManager::Spells:
                // Known here now too, so the list drops it as the stock window does
                player.getClass().getCreatureStats(player).getSpells().add(ESM::RefId::deserializeText(done.mId));
                windows.playSound(ESM::RefId::stringRefId("Item Gold Up"));
                if (!actor.isEmpty() && windows.containsMode(MWGui::GM_SpellBuying))
                {
                    windows.removeGuiMode(MWGui::GM_SpellBuying);
                    windows.pushGuiMode(MWGui::GM_SpellBuying, actor);
                }
                break;
            case MWBase::DialogueManager::Repair:
                windows.playSound(ESM::RefId::stringRefId("Repair"));
                break;
            case MWBase::DialogueManager::Travel:
                // A guild guide's spell, as TravelWindow::onTravelButtonClick plays it
                if (!actor.isEmpty() && !actor.getCell()->isExterior())
                    windows.playSound(ESM::RefId::stringRefId("mysticism cast"));
                windows.removeGuiMode(MWGui::GM_Travel);
                windows.exitCurrentGuiMode();
                windows.fadeScreenOut(1.f);
                windows.fadeScreenIn(1.f, false, 1.f);
                break;
            case MWBase::DialogueManager::Spellmaking:
                // The spell's record came first
                if (MWBase::Environment::get().getESMStore()->get<ESM::Spell>().search(
                        ESM::RefId::deserializeText(done.mId)))
                    player.getClass().getCreatureStats(player).getSpells().add(ESM::RefId::deserializeText(done.mId));
                windows.playSound(ESM::RefId::stringRefId("Mysticism Hit"));
                windows.removeGuiMode(MWGui::GM_SpellCreation);
                break;
            default:
                break;
        }
    }

    void ClientHook::playLoop(const Protocol::WorldSound& sound)
    {
        const MWWorld::Ptr target = localObject(sound.mObject);
        if (target.isEmpty() || !target.isInCell() || !target.getRefData().isEnabled())
            return;
        MWBase::SoundManager& sounds = *MWBase::Environment::get().getSoundManager();
        const auto mode = static_cast<MWSound::PlayMode>(sound.mMode | static_cast<int>(MWSound::PlayMode::Loop));
        if (!sound.mSound.empty())
        {
            const ESM::RefId id = ESM::RefId::deserializeText(sound.mSound);
            if (!sounds.getSoundPlaying(target, id))
                sounds.playSound3D(target, id, sound.mVolume, sound.mPitch, MWSound::Type::Sfx, mode);
        }
        else if (!sound.mFile.empty())
        {
            const VFS::Path::Normalized file(sound.mFile);
            if (!sounds.getSoundPlaying(target, file))
                sounds.playSound3D(target, file, sound.mVolume, sound.mPitch, MWSound::Type::Sfx, mode);
        }
    }

    void ClientHook::updateLoops()
    {
        const auto now = std::chrono::steady_clock::now();
        if (mLoops.empty() || now < mNextLoopCheck)
            return;
        mNextLoopCheck = now + std::chrono::milliseconds(500);
        for (const auto& [key, sound] : mLoops)
            playLoop(sound);
    }

    void ClientHook::playSound(const Protocol::WorldSound& sound)
    {
        if (sound.mLoop != 0)
        {
            std::pair<std::uint64_t, std::string> key{
                (static_cast<std::uint64_t>(static_cast<std::uint32_t>(sound.mObject.mContentFile)) << 32)
                    | sound.mObject.mIndex,
                sound.mSound.empty() ? sound.mFile : sound.mSound };
            if (sound.mLoop == 1)
            {
                mLoops[key] = sound;
                playLoop(sound);
                return;
            }
            mLoops.erase(key);
            const MWWorld::Ptr target = localObject(sound.mObject);
            if (target.isEmpty() || !target.isInCell())
                return;
            MWBase::SoundManager& sounds = *MWBase::Environment::get().getSoundManager();
            if (!sound.mSound.empty())
                sounds.stopSound3D(target, ESM::RefId::deserializeText(sound.mSound));
            else if (!sound.mFile.empty())
                sounds.stopSound3D(target, VFS::Path::Normalized(sound.mFile));
            return;
        }
        // On our copy of the object so it follows it, else at the position
        MWWorld::Ptr target;
        if (sound.mAttach == 2)
        {
            if (sound.mPlayerId == mWelcome.mPlayerId)
                target = MWBase::Environment::get().getWorld()->getPlayerPtr();
            else if (const auto puppet = mPuppets.find(sound.mPlayerId);
                puppet != mPuppets.end() && puppet->second.mRefNum)
                target = MWBase::Environment::get().getWorldModel()->getPtr(*puppet->second.mRefNum);
        }
        else if (sound.mAttach == 1)
            target = localObject(sound.mObject);
        if (!target.isEmpty() && !target.isInCell())
            target = MWWorld::Ptr();

        MWBase::SoundManager& sounds = *MWBase::Environment::get().getSoundManager();
        if (sound.mVoice)
        {
            // As the script's Say: the speaker's lips move; the subtitle as this player set it
            if (!target.isEmpty() && !sound.mFile.empty())
                sounds.say(target, VFS::Path::Normalized(sound.mFile));
            if (Settings::gui().mSubtitles && !sound.mSubtitle.empty())
                MWBase::Environment::get().getWindowManager()->messageBox(sound.mSubtitle);
            return;
        }
        if (!sound.mSound.empty())
        {
            const ESM::RefId id = ESM::RefId::deserializeText(sound.mSound);
            if (!target.isEmpty())
                sounds.playSound3D(target, id, sound.mVolume, sound.mPitch);
            else
                sounds.playSound3D(fromWire(sound.mPosition), id, sound.mVolume, sound.mPitch, MWSound::Type::Sfx,
                    MWSound::PlayMode::Normal);
        }
        else if (!sound.mFile.empty() && !target.isEmpty())
            sounds.playSound3D(target, VFS::Path::Normalized(sound.mFile), sound.mVolume, sound.mPitch);
    }

    void ClientHook::applyCharacter(const Protocol::CharacterStats& character)
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        const MWWorld::Ptr player = world.getPlayerPtr();
        MWMechanics::NpcStats& stats = player.getClass().getNpcStats(player);
        stats.setLevel(character.mLevel);
        stats.setBounty(character.mBounty);
        stats.setLevelProgress(character.mLevelProgress);
        for (const Protocol::StatValue& attribute : character.mAttributes)
        {
            const ESM::RefId id = ESM::RefId::deserializeText(attribute.mId);
            MWMechanics::AttributeValue value = stats.getAttribute(id);
            value.setBase(attribute.mBase);
            value.restore(value.getDamage());
            value.damage(attribute.mDamage); // damaged until restored (shown in red)
            stats.setAttribute(id, value);
            stats.setSkillIncreasesForAttribute(id, attribute.mIncreases); // the level-up window's bonuses
        }
        for (const Protocol::StatValue& skill : character.mSkills)
        {
            MWMechanics::SkillValue& value = stats.getSkill(ESM::RefId::deserializeText(skill.mId));
            value.setBase(skill.mBase);
            value.restore(value.getDamage());
            value.damage(skill.mDamage);
        }
        MWMechanics::Spells& spells = stats.getSpells();
        std::vector<std::string> known;
        for (const ESM::Spell* spell : spells)
            known.push_back(spell->mId.serializeText());
        if (known != character.mSpells)
        {
            const MWWorld::ESMStore& records = *MWBase::Environment::get().getESMStore();
            spells.clear(true);
            for (const std::string& id : character.mSpells)
            {
                if (const ESM::Spell* spell = records.get<ESM::Spell>().search(ESM::RefId::deserializeText(id)))
                    spells.add(spell);
            }
            // A spell chosen before the list arrived may have been refused; resend
            mSentMagic = Protocol::SelectMagic();
        }
        const ESM::RefId classId = ESM::RefId::deserializeText(character.mClass);
        MWWorld::ESMStore& store = world.getStore();
        const ESM::NPC* record = player.get<ESM::NPC>()->mBase;
        if (record->mClass != classId && store.get<ESM::Class>().search(classId) != nullptr)
        {
            ESM::NPC changed = *record;
            changed.mClass = classId;
            store.insert(changed); // the player's own record (id "Player") is replaced in place
        }
    }

    void ClientHook::applyInventory(const Protocol::InventoryState& inventory)
    {
        const MWWorld::Ptr player = MWBase::Environment::get().getWorld()->getPlayerPtr();
        MWWorld::InventoryStore& store = player.getClass().getInventoryStore(player);
        const MWWorld::ESMStore& records = *MWBase::Environment::get().getESMStore();
        if (updateWear(store, inventory))
        {
            // Only wear changed (a hit, a used lockpick): don't re-equip mid-swing
            MWBase::Environment::get().getWindowManager()->inventoryUpdated(player);
            return;
        }
        // clear() leaves the selected magic item on the old stack: the HUD would show it as it was
        const std::optional<std::string> selected = store.getSelectedEnchantItem() != store.end()
            ? std::optional<std::string>(stackKeyOf(*store.getSelectedEnchantItem()))
            : std::nullopt;
        store.clear();
        mServerEquipment.fill(std::string());
        for (const Protocol::InventoryItem& item : inventory.mItems)
        {
            if (item.mSlot >= 0 && item.mSlot < static_cast<int>(mServerEquipment.size()))
                mServerEquipment[item.mSlot] = item.mRecord;
        }
        for (const Protocol::InventoryItem& item : inventory.mItems)
        {
            const ESM::RefId id = ESM::RefId::deserializeText(item.mRecord);
            if (records.find(id) == 0)
            {
                Log(Debug::Warning) << "Multiplayer: the server's inventory has an unknown item " << item.mRecord;
                continue;
            }
            const MWWorld::ContainerStoreIterator added
                = addItem(static_cast<MWWorld::ContainerStore&>(store), item, item.mCount);
            if (item.mSlot >= 0 && item.mSlot < MWWorld::InventoryStore::Slots && added != store.end())
            {
                try
                {
                    store.equip(item.mSlot, added);
                }
                catch (const std::exception& e)
                {
                    Log(Debug::Warning) << "Multiplayer: could not equip " << item.mRecord << ": " << e.what();
                }
            }
        }
        // The same item again, by record, as it is now
        MWWorld::ContainerStoreIterator reselected = store.end();
        if (selected)
        {
            const std::string record = selected->substr(0, selected->find('|'));
            for (MWWorld::ContainerStoreIterator it = store.begin(); it != store.end(); ++it)
            {
                if (it->getCellRef().getRefId().serializeText() != record)
                    continue;
                if (reselected == store.end() || stackKeyOf(*it) == *selected)
                    reselected = it;
            }
        }
        store.setSelectedEnchantItem(reselected);
        if (reselected != store.end())
            MWBase::Environment::get().getWindowManager()->setSelectedEnchantItem(*reselected);
    }

    bool ClientHook::updateWear(MWWorld::InventoryStore& store, const Protocol::InventoryState& inventory)
    {
        // Pair stacks by record, count and slot
        std::vector<MWWorld::Ptr> local;
        for (MWWorld::ContainerStoreIterator it = store.begin(); it != store.end(); ++it)
            local.push_back(*it);
        if (local.size() != inventory.mItems.size())
            return false;
        std::vector<bool> taken(local.size(), false);
        std::vector<std::pair<MWWorld::Ptr, const Protocol::InventoryItem*>> pairs;
        for (const Protocol::InventoryItem& item : inventory.mItems)
        {
            bool found = false;
            for (std::size_t i = 0; i < local.size() && !found; ++i)
            {
                const MWWorld::Ptr& here = local[i];
                if (taken[i] || here.getCellRef().getRefId().serializeText() != item.mRecord
                    || here.getCellRef().getCount() != item.mCount)
                    continue;
                const bool equippedHere = item.mSlot >= 0
                    ? store.getSlot(item.mSlot) != store.end() && store.getSlot(item.mSlot)->mRef == here.mRef
                    : !store.isEquipped(here);
                if (!equippedHere)
                    continue;
                taken[i] = true;
                pairs.emplace_back(here, &item);
                found = true;
            }
            if (!found)
                return false;
        }
        bool changed = false;
        for (const auto& [here, item] : pairs)
        {
            if (stackKeyOf(here) == stackKeyOf(*item))
                continue;
            MWWorld::CellRef& ref = here.getCellRef();
            if (here.getType() != ESM::Light::sRecordId)
                ref.setCharge(item->mCharge);
            ref.setEnchantmentCharge(item->mEnchantCharge);
            ref.setSoul(item->mSoul.empty() ? ESM::RefId() : ESM::RefId::deserializeText(item->mSoul));
            changed = true;
        }
        return changed || !pairs.empty();
    }

    void ClientHook::reportUnequips()
    {
        // The inventory screen unequips directly; the server confirms
        if (++mFramesSinceEquipmentCheck < 5)
            return;
        mFramesSinceEquipmentCheck = 0;
        const MWWorld::Ptr player = MWBase::Environment::get().getWorld()->getPlayerPtr();
        MWWorld::InventoryStore& store = player.getClass().getInventoryStore(player);
        for (int slot = 0; slot < MWWorld::InventoryStore::Slots; ++slot)
        {
            if (mServerEquipment[slot].empty() || store.getSlot(slot) != store.end())
                continue;
            mServerEquipment[slot].clear();
            if (mEndpoint && !mDisconnected)
                mEndpoint->send(mConnection,
                    Protocol::encode(Protocol::ClientMessage(Protocol::Unequip{ static_cast<std::int8_t>(slot) })),
                    Net::Delivery::Reliable);
        }
    }

    void ClientHook::sendDrop(const MWWorld::Ptr& dropped)
    {
        if (!mEndpoint || mDisconnected)
            return;
        MWBase::Environment::get().getWorldModel()->registerPtr(dropped); // gives it a reference number
        const ESM::RefNum local = dropped.getCellRef().getRefNum();
        Protocol::Drop drop;
        drop.mRecord = dropped.getCellRef().getRefId().serializeText();
        drop.mCount = dropped.getCellRef().getCount();
        drop.mPosition = { dropped.getRefData().getPosition().pos[0], dropped.getRefData().getPosition().pos[1],
            dropped.getRefData().getPosition().pos[2] };
        drop.mYaw = dropped.getRefData().getPosition().rot[2];
        drop.mLocalObject = { local.mIndex, local.mContentFile };
        drop.mCharge = dropped.getCellRef().getCharge();
        drop.mEnchantCharge = dropped.getCellRef().getEnchantmentCharge();
        if (!dropped.getCellRef().getSoul().empty())
            drop.mSoul = dropped.getCellRef().getSoul().serializeText();
        mEndpoint->send(mConnection, Protocol::encode(Protocol::ClientMessage(drop)), Net::Delivery::Reliable);
    }

    void ClientHook::applyPlaced(const Protocol::ObjectPlaced& placed)
    {
        const std::uint64_t serverKey = key(placed.mRefNum);
        if (placed.mYours)
        {
            // Our own drop: keep the copy the inventory screen made
            const std::uint64_t localKey = key(placed.mLocalObject);
            mServerToLocal[serverKey] = localKey;
            mLocalToServer[localKey] = serverKey;
            return;
        }
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        if (const auto known = mServerToLocal.find(serverKey); known != mServerToLocal.end())
        {
            const MWWorld::Ptr existing = worldModel.getPtr(ESM::RefNum{
                static_cast<std::uint32_t>(known->second & 0xffffffffu), static_cast<std::int32_t>(known->second >> 32) });
            if (!existing.isEmpty() && !existing.mRef->isDeleted())
                return; // already here
        }
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        const ESM::RefId record = ESM::RefId::deserializeText(placed.mRecord);
        if (world.getStore().find(record) == 0)
            return;
        ESM::Position position;
        position.pos[0] = placed.mPosition.mX;
        position.pos[1] = placed.mPosition.mY;
        position.pos[2] = placed.mPosition.mZ;
        position.rot[0] = placed.mRotX;
        position.rot[1] = placed.mRotY;
        position.rot[2] = placed.mYaw;
        MWWorld::CellStore* cell = nullptr;
        if (placed.mCell.empty())
            cell = &worldModel.getExterior(ESM::positionToExteriorCellLocation(
                position.pos[0], position.pos[1], ESM::Cell::sDefaultWorldspaceId));
        else
            cell = &worldModel.getCell(ESM::RefId::deserializeText(placed.mCell));
        MWWorld::ManualRef ref(world.getStore(), record, placed.mCount);
        ref.getPtr().getCellRef().setScale(placed.mScale);
        ref.getPtr().getCellRef().setCharge(placed.mCharge);
        ref.getPtr().getCellRef().setEnchantmentCharge(placed.mEnchantCharge);
        if (!placed.mSoul.empty())
            ref.getPtr().getCellRef().setSoul(ESM::RefId::deserializeText(placed.mSoul));
        const MWWorld::Ptr copy = world.placeObject(ref.getPtr(), cell, position);
        ++mSceneEvents.mPlaced;
        worldModel.registerPtr(copy);
        const ESM::RefNum local = copy.getCellRef().getRefNum();
        const std::uint64_t localKey = key(Protocol::RefNum{ local.mIndex, local.mContentFile });
        mServerToLocal[serverKey] = localKey;
        mLocalToServer[localKey] = serverKey;
    }

    void ClientHook::applyPhase()
    {
        if ((mPhase.empty() && mLocks.empty()) || ++mFramesSincePhase < 10)
            return;
        mFramesSincePhase = 0;
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        for (const auto& [object, enabled] : mPhase)
        {
            const ESM::RefNum refNum{ static_cast<std::uint32_t>(object & 0xffffffffu), static_cast<std::int32_t>(object >> 32) };
            const MWWorld::Ptr ptr = worldModel.getPtr(refNum);
            if (ptr.isEmpty() || !ptr.isInCell() || ptr.getRefData().isEnabled() == enabled)
                continue;
            if (enabled)
            {
                world.enable(ptr);
                ++mSceneEvents.mEnabled;
            }
            else
            {
                world.disable(ptr);
                ++mSceneEvents.mDisabled;
            }
        }
        for (const auto& [object, lock] : mLocks)
        {
            const MWWorld::Ptr ptr = worldModel.getPtr(
                ESM::RefNum{ static_cast<std::uint32_t>(object & 0xffffffffu), static_cast<std::int32_t>(object >> 32) });
            if (ptr.isEmpty() || !ptr.isInCell())
                continue;
            MWWorld::CellRef& ref = ptr.getCellRef();
            if (ref.getLockLevel() != lock.mLevel || ref.isLocked() != lock.mLocked)
            {
                ref.setLockLevel(lock.mLevel);
                ref.setLocked(lock.mLocked);
            }
            // The "Trapped" tooltip reads the local trap
            if (lock.mDisarmed && !ref.getTrap().empty())
            {
                mDisarmedTraps[object] = ref.getTrap();
                ref.setTrap(ESM::RefId());
            }
            else if (!lock.mDisarmed && ref.getTrap().empty())
            {
                if (const auto trap = mDisarmedTraps.find(object); trap != mDisarmedTraps.end())
                {
                    ref.setTrap(trap->second);
                    mDisarmedTraps.erase(trap);
                }
            }
        }
    }

    void ClientHook::updateFades()
    {
        // Fade respawns in over 2 s. Runs after mechanics, which set actor fades each frame.
        constexpr double fadeSeconds = 2.0;
        if (mFading.empty())
            return;
        const double at = now();
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        for (auto it = mFading.begin(); it != mFading.end();)
        {
            const ESM::RefNum refNum{ static_cast<std::uint32_t>(it->first & 0xffffffffu),
                static_cast<std::int32_t>(it->first >> 32) };
            const float fade = static_cast<float>(std::clamp((at - it->second) / fadeSeconds, 0.0, 1.0));
            const MWWorld::Ptr ptr = worldModel.getPtr(refNum);
            if (!ptr.isEmpty() && ptr.isInCell())
                if (MWRender::Animation* animation = world.getAnimation(ptr))
                    animation->setAlpha(fade, 1.f);
            if (fade >= 1.f)
                it = mFading.erase(it);
            else
                ++it;
        }
    }

    void ClientHook::applyRemovals()
    {
        // Kept on the list: a cell loaded later still has them
        if (mRemoved.empty() || ++mFramesSinceRemovals < 10)
            return;
        mFramesSinceRemovals = 0;
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        for (const std::uint64_t removed : mRemoved)
        {
            const ESM::RefNum refNum{ static_cast<std::uint32_t>(removed & 0xffffffffu),
                static_cast<std::int32_t>(removed >> 32) };
            const MWWorld::Ptr ptr = worldModel.getPtr(refNum);
            if (!ptr.isEmpty() && ptr.isInCell() && !ptr.mRef->isDeleted())
            {
                MWBase::Environment::get().getWorld()->deleteObject(ptr);
                ++mSceneEvents.mDeleted;
            }
        }
    }

    bool ClientHook::interceptActivation(const MWWorld::Ptr& object)
    {
        const bool container = isLootable(object);
        // A content actor, not another player: talk, as vanilla activation does
        const ESM::RefNum objectRefNum = object.getCellRef().getRefNum();
        if (object.getClass().isActor() && !container
            && (objectRefNum.hasContentFile()
                || mLocalToServer.contains(key(Protocol::RefNum{ objectRefNum.mIndex, objectRefNum.mContentFile }))))
        {
            // The server decides whether it talks; creatures and fighters don't
            mDialogue->requestTalk(object);
            return true;
        }
        if (object.getType() != ESM::Door::sRecordId && object.getType() != ESM::Activator::sRecordId
            && !object.getClass().isItem(object) && !container)
        {
            MWBase::Environment::get().getWindowManager()->messageBox(
                "Only doors, activators, items, containers and people can be used in multiplayer so far.");
            return true;
        }
        const std::optional<Protocol::RefNum> target = serverRefOf(object);
        if (!target)
            return true;
        if (container)
            mRequestedContainer = key(*target);
        // Books open here as in vanilla; the server reads them too, for skill books and scripts
        if (object.getType() == ESM::Book::sRecordId)
            openBook(object);
        if (mEndpoint && !mDisconnected)
            mEndpoint->send(mConnection, Protocol::encode(Protocol::ClientMessage(Protocol::Activate{ *target })),
                Net::Delivery::Reliable);
        return true;
    }

    std::optional<Protocol::RefNum> ClientHook::serverRefOf(const MWWorld::Ptr& object) const
    {
        const ESM::RefNum refNum = object.getCellRef().getRefNum();
        const Protocol::RefNum local{ refNum.mIndex, refNum.mContentFile };
        if (refNum.hasContentFile())
            return local;
        // A dropped item has its own server RefNum
        const auto server = mLocalToServer.find(key(local));
        if (server == mLocalToServer.end())
            return std::nullopt;
        return Protocol::RefNum{ static_cast<std::uint32_t>(server->second & 0xffffffffu),
            static_cast<std::int32_t>(server->second >> 32) };
    }

    void ClientHook::openBook(const MWWorld::Ptr& book)
    {
        const bool scroll = book.get<ESM::Book>()->mBase->mData.mIsScroll;
        MWBase::Environment::get().getWindowManager()->pushGuiMode(scroll ? MWGui::GM_Scroll : MWGui::GM_Book, book);
    }

    void ClientHook::reportToolTarget(const MWWorld::Ptr& player)
    {
        // Tell the server what we face before the press arrives, so its swing picks or probes that
        if (!mEndpoint || mDisconnected
            || player.getClass().getCreatureStats(player).getDrawState() != MWMechanics::DrawState::Weapon)
            return;
        const MWWorld::InventoryStore& inventory = player.getClass().getInventoryStore(player);
        const MWWorld::ConstContainerStoreIterator held = inventory.getSlot(MWWorld::InventoryStore::Slot_CarriedRight);
        if (held == inventory.end()
            || (held->getType() != ESM::Lockpick::sRecordId && held->getType() != ESM::Probe::sRecordId))
            return;
        const MWWorld::Ptr target = MWBase::Environment::get().getWorld()->getFocusObject();
        if (target.isEmpty() || target.getClass().isActor())
            return;
        const ESM::RefNum refNum = target.getCellRef().getRefNum();
        Protocol::RefNum server{ refNum.mIndex, refNum.mContentFile };
        if (!refNum.hasContentFile())
        {
            const auto found = mLocalToServer.find(key(server));
            if (found == mLocalToServer.end())
                return;
            server = { static_cast<std::uint32_t>(found->second & 0xffffffffu),
                static_cast<std::int32_t>(found->second >> 32) };
        }
        mEndpoint->send(mConnection, Protocol::encode(Protocol::ClientMessage(Protocol::UseTool{ server })),
            Net::Delivery::Reliable);
    }

    void ClientHook::applyObjectMoves()
    {
        // Glide toward where the server's script put objects; it sends a few moves a second
        if (mObjectMoves.empty())
            return;
        const double time = now();
        const float frame = static_cast<float>(std::clamp(time - mObjectMovesApplied, 0.0, 0.25));
        mObjectMovesApplied = time;
        const float follow = std::min(1.f, frame / 0.1f);
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        MWWorld::Scene& scene = *MWBase::Environment::get().getWorldScene();
        for (auto it = mObjectMoves.begin(); it != mObjectMoves.end();)
        {
            const Protocol::ObjectMove& target = it->second.second;
            MWWorld::Ptr ptr = localObject(target.mRefNum);
            if (ptr.isEmpty() || !ptr.isInCell() || !scene.isCellActive(*ptr.getCell())
                || ptr.getRefData().getBaseNode() == nullptr)
            {
                // Cell still loading. It's resent when the cell shows again, so old ones can go
                if (time - it->second.first > 10.0)
                    it = mObjectMoves.erase(it);
                else
                    ++it;
                continue;
            }
            const osg::Vec3f to(target.mPosition.mX, target.mPosition.mY, target.mPosition.mZ);
            const osg::Quat toAttitude(target.mAttitude[0], target.mAttitude[1], target.mAttitude[2], target.mAttitude[3]);
            const osg::Vec3f from = ptr.getRefData().getPosition().asVec3();
            const osg::Quat fromAttitude = ptr.getRefData().getBaseNode()->getAttitude();
            // Far (cell coming into view, teleport): snap
            const bool snap = (to - from).length() > 512.f;
            const osg::Vec3f position = snap || (to - from).length() < 0.5f ? to : from + (to - from) * follow;
            osg::Quat attitude;
            attitude.slerp(snap ? 1.f : follow, fromAttitude, toAttitude);
            ESM::Position stated = ptr.getRefData().getPosition();
            stated.rot[0] = target.mRotation.mX;
            stated.rot[1] = target.mRotation.mY;
            stated.rot[2] = target.mRotation.mZ;
            ptr.getRefData().setPosition(stated);
            if (position != from)
                ptr = world.moveObject(ptr, position);
            world.rotateWorldObject(ptr, attitude);
            const bool arrived
                = position == to && std::abs(attitude.asVec4() * toAttitude.asVec4()) > 0.99999;
            if (arrived)
            {
                world.rotateWorldObject(ptr, toAttitude);
                it = mObjectMoves.erase(it);
            }
            else
                ++it;
        }
    }

    MWWorld::Ptr ClientHook::localObject(const Protocol::RefNum& server) const
    {
        std::uint64_t local = key(server);
        if (server.mContentFile < 0)
        {
            const auto found = mServerToLocal.find(local);
            if (found == mServerToLocal.end())
                return {};
            local = found->second;
        }
        return MWBase::Environment::get().getWorldModel()->getPtr(
            ESM::RefNum{ static_cast<std::uint32_t>(local & 0xffffffffu), static_cast<std::int32_t>(local >> 32) });
    }

    void ClientHook::applyContainer(const Protocol::ContainerContents& contents)
    {
        const bool alreadyOpen = mOpenContainer && key(mOpenContainer->mServer) == key(contents.mContainer);
        const bool requested = mRequestedContainer == key(contents.mContainer);
        // Already closed here: old news
        if (!alreadyOpen && !requested)
            return;
        mRequestedContainer.reset();
        MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
        if (contents.mLocked == 1)
        {
            windows.messageBox("It is locked.");
            return;
        }
        if (contents.mLocked == 2)
        {
            windows.messageBox("A trap went off.");
            return;
        }
        const MWWorld::Ptr container = localObject(contents.mContainer);
        if (container.isEmpty())
            return;

        // Sync by record so the window's stacks and a dragged one stay valid where unchanged
        MWWorld::ContainerStore& store = container.getClass().getContainerStore(container);
        store.resolve(); // the local levelled roll happens now, then gives way to the server's
        // Same record with different wear is its own stack
        std::map<std::string, std::pair<const Protocol::InventoryItem*, int>> wanted;
        for (const Protocol::InventoryItem& item : contents.mItems)
        {
            auto& entry = wanted[stackKeyOf(item)];
            entry.first = &item;
            entry.second += item.mCount;
        }
        std::map<std::string, std::pair<MWWorld::Ptr, int>> have;
        for (MWWorld::ContainerStoreIterator it = store.begin(); it != store.end(); ++it)
        {
            auto& entry = have[stackKeyOf(*it)];
            entry.first = *it;
            entry.second += it->getCellRef().getCount();
        }
        const MWWorld::ESMStore& records = *MWBase::Environment::get().getESMStore();
        for (const auto& [stack, held] : have)
        {
            const auto found = wanted.find(stack);
            const int target = found == wanted.end() ? 0 : found->second.second;
            if (held.second > target)
                store.remove(held.first, held.second - target);
        }
        for (const auto& [stack, item] : wanted)
        {
            const auto found = have.find(stack);
            const int current = found == have.end() ? 0 : found->second.second;
            if (item.second > current && records.find(ESM::RefId::deserializeText(item.first->mRecord)) != 0)
                addItem(store, *item.first, item.second - current);
        }
        windows.inventoryUpdated(container);

        if (!alreadyOpen)
        {
            mOpenContainer = OpenContainer{ contents.mContainer, {} };
            windows.pushGuiMode(MWGui::GM_Container, container);
        }
        mOpenContainer->mBaseline = countsOf(store);
    }

    void ClientHook::applyDeferredItems()
    {
        if (mDeferredInventory)
        {
            const Protocol::InventoryState inventory = std::move(*mDeferredInventory);
            mDeferredInventory.reset();
            applyInventory(inventory);
        }
        std::vector<Protocol::ContainerContents> containers = std::move(mDeferredContainers);
        mDeferredContainers.clear();
        for (const Protocol::ContainerContents& contents : containers)
            applyContainer(contents);
    }

    void ClientHook::reportContainerMoves()
    {
        if (!mOpenContainer)
            return;
        const MWWorld::Ptr container = localObject(mOpenContainer->mServer);
        auto send = [&](const Protocol::ClientMessage& message) {
            if (mEndpoint && !mDisconnected)
                mEndpoint->send(mConnection, Protocol::encode(message), Net::Delivery::Reliable);
        };
        if (!container.isEmpty())
        {
            // Less in the container since the last look is taken, more is put in
            const std::map<std::string, int> now = countsOf(container.getClass().getContainerStore(container));
            std::map<std::string, int> change;
            for (const auto& [record, count] : now)
                change[record] += count;
            for (const auto& [record, count] : mOpenContainer->mBaseline)
                change[record] -= count;
            for (const auto& [record, delta] : change)
            {
                if (delta == 0)
                    continue;
                Protocol::ContainerMove move;
                move.mContainer = mOpenContainer->mServer;
                move.mRecord = record;
                move.mCount = std::abs(delta);
                move.mTake = delta < 0 ? 1 : 0;
                send(move);
            }
            mOpenContainer->mBaseline = now;
        }
        if (container.isEmpty() || !MWBase::Environment::get().getWindowManager()->containsMode(MWGui::GM_Container))
        {
            send(Protocol::ContainerClose{ mOpenContainer->mServer });
            mOpenContainer.reset();
        }
    }

    bool ClientHook::followTeleport(const Protocol::Snapshot& snapshot)
    {
        if (!mTeleports)
        {
            mTeleports = snapshot.mTeleports;
            return false;
        }
        if (*mTeleports == snapshot.mTeleports)
            return false;
        mTeleports = snapshot.mTeleports;
        goTo(snapshot);
        return true;
    }

    void ClientHook::goTo(const Protocol::Snapshot& snapshot)
    {
        // The server moved the body (door, script)
        mFarSnapshots = 0;
        ESM::Position position;
        position.pos[0] = snapshot.mPosition.mX;
        position.pos[1] = snapshot.mPosition.mY;
        position.pos[2] = snapshot.mPosition.mZ;
        position.rot[0] = 0;
        position.rot[1] = 0;
        position.rot[2] = snapshot.mYaw;
        ESM::RefId cell;
        if (snapshot.mCell.empty())
        {
            const ESM::ExteriorCellLocation location = ESM::positionToExteriorCellLocation(
                position.pos[0], position.pos[1], ESM::Cell::sDefaultWorldspaceId);
            cell = ESM::RefId::esm3ExteriorCell(location.mX, location.mY);
        }
        else
            cell = ESM::RefId::deserializeText(snapshot.mCell);
        // Onto the ground facing the destination's way, as vanilla teleports do
        MWBase::Environment::get().getWorld()->changeToCell(cell, position, true, true);
        mPredicted.clear();
        mPendingCorrection = osg::Vec3f();
        mFirstSequenceAfterTeleport = mSequence + 1;
        Log(Debug::Info) << "Multiplayer: the server moved the player to " << cell;
    }

    void ClientHook::applyDoors(const Protocol::Snapshot& snapshot)
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        MWWorld::Scene& scene = *MWBase::Environment::get().getWorldScene();
        for (const Protocol::DoorState& state : snapshot.mDoors)
        {
            const MWWorld::Ptr door = worldModel.getPtr(ESM::RefNum{ state.mRefNum.mIndex, state.mRefNum.mContentFile });
            if (door.isEmpty() || !door.isInCell() || !scene.isCellActive(*door.getCell()))
                continue;
            const auto serverState = static_cast<MWWorld::DoorState>(state.mState);
            if (door.getClass().getDoorState(door) != serverState)
            {
                world.activateDoor(door, serverState); // plays the swing locally
                // Snap a resting door to the server's angle before this frame is drawn
                if (serverState == MWWorld::DoorState::Idle
                    && std::abs(door.getRefData().getPosition().rot[2] - state.mYaw) > 0.001f)
                {
                    const ESM::Position& rotation = door.getRefData().getPosition();
                    world.rotateObject(door, osg::Vec3f(rotation.rot[0], rotation.rot[1], state.mYaw),
                        MWBase::RotationFlag_none);
                    ++mSceneEvents.mDoorTurns;
                }
            }
            else if (serverState == MWWorld::DoorState::Idle
                && std::abs(door.getRefData().getPosition().rot[2] - state.mYaw) > 0.01f)
            {
                const ESM::Position& rotation = door.getRefData().getPosition();
                world.rotateObject(door, osg::Vec3f(rotation.rot[0], rotation.rot[1], state.mYaw),
                    MWBase::RotationFlag_none);
                ++mSceneEvents.mDoorTurns;
            }
        }
    }

    void ClientHook::correctSelf(const Protocol::Snapshot& snapshot)
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        const MWWorld::Ptr player = world.getPlayerPtr();
        const osg::Vec3f server = fromWire(snapshot.mPosition);
        const osg::Vec3f current = player.getRefData().getPosition().asVec3();

        // Still answering inputs from before the last teleport
        if (snapshot.mAckedInput < mFirstSequenceAfterTeleport)
            return;

        osg::Vec3f error;
        const auto predicted = mPredicted.find(snapshot.mAckedInput);
        if (predicted != mPredicted.end())
            error = server - predicted->second;
        else if ((server - current).length() > selfCorrectionSnap)
            error = server - current; // no matching prediction (just joined, or a long stall)
        mPredicted.erase(mPredicted.begin(), mPredicted.upper_bound(snapshot.mAckedInput));

        // Pending predictions already include the blend so far, so this is what remains
        if (error.length() <= selfCorrectionDeadZone)
        {
            mPendingCorrection = osg::Vec3f();
            mDisagreeingSince.reset();
            return;
        }
        if (error.length() < selfCorrectionSnap)
        {
            if (!mDisagreeingSince)
                mDisagreeingSince = now();
            if (now() - *mDisagreeingSince < correctionPatience)
                return;
            if (mPendingCorrection.length2() == 0.f)
                noteCorrection(false, error.length(), server);
            mPendingCorrection = error;
            return;
        }
        mPendingCorrection = osg::Vec3f();
        mDisagreeingSince.reset();
        if (error.length() > selfCorrectionTeleport)
        {
            // Somewhere else entirely, so a teleport should be on its way. If not, go there as one:
            // moving the player this far would leave it in the wrong cell.
            if (++mFarSnapshots < 30)
                return;
            mFarSnapshots = 0;
            goTo(snapshot);
            Log(Debug::Warning) << "Multiplayer: the server has the player elsewhere; moved there";
            return;
        }
        mFarSnapshots = 0;
        world.moveObjectBy(player, error, false);
        noteCorrection(true, error.length(), server);
        for (auto& [sequence, position] : mPredicted)
            position += error;
        Log(Debug::Info) << "Multiplayer: snapped the player " << error.length() << " units to the server";
    }

    void ClientHook::noteCorrection(bool snap, float size, const osg::Vec3f& server)
    {
        // Logged at most every few seconds
        ++(snap ? mSnaps : mBlends);
        mLargestSnap = std::max(mLargestSnap, size);
        const double at = now();
        if (at - mSnapsSince < 5.0)
            return;
        // The clock starts at 0, so the first line covers everything since joining
        const std::string since = mSnapsSince == 0.0 ? std::string("since joining")
                                                     : "in " + std::to_string(static_cast<int>(at - mSnapsSince)) + " s";
        Log(Debug::Info) << "Multiplayer: the server corrected the player " << mBlends << " times smoothly and "
                         << mSnaps << " at once " << since << ", at most by "
                         << static_cast<int>(mLargestSnap) << " units, last to (" << static_cast<int>(server.x())
                         << ", " << static_cast<int>(server.y()) << ")";
        mSnaps = mBlends = 0;
        mLargestSnap = 0.f;
        mSnapsSince = at;
    }

    void ClientHook::drawPuppet(Puppet& puppet, double renderTime)
    {
        const std::optional<Track::Sample> sample = puppet.mTrack.at(renderTime);
        if (!sample)
            return;
        MWBase::World& world = *MWBase::Environment::get().getWorld();

        MWWorld::Ptr body;
        if (puppet.mRefNum)
            body = MWBase::Environment::get().getWorldModel()->getPtr(*puppet.mRefNum);

        // Snapshots list every player in view, so one left out has gone
        if (!puppet.mInView)
        {
            if (!body.isEmpty() && body.isInCell())
            {
                world.removeRemotePlayer(body);
                world.deleteObject(body);
            }
            puppet.mRefNum.reset();
            return;
        }

        // In the player's interior, or the exterior cell they stand in
        const MWWorld::Ptr player = world.getPlayerPtr();
        MWWorld::CellStore* cell
            = player.getCell()->isExterior() ? activeExteriorCellAt(sample->mPosition) : player.getCell();
        if (!body.isEmpty() && body.isInCell() && body.getCell() != cell)
        {
            if (cell == nullptr)
            {
                // Outside the cells shown here
                world.removeRemotePlayer(body);
                world.deleteObject(body);
                puppet.mRefNum.reset();
                return;
            }
            // Made while this player was between places
            body = world.moveObject(body, cell, sample->mPosition);
            ++mSceneEvents.mPuppetsMoved;
        }

        if (body.isEmpty() || !body.isInCell())
        {
            if (cell == nullptr)
                return;
            MWWorld::ESMStore& store = world.getStore();
            ESM::NPC record = *store.get<ESM::NPC>().find(ESM::RefId::stringRefId("player"));
            record.mName = puppet.mName.empty() ? "Player" : puppet.mName;
            // Its looks, if the server told them
            if (!puppet.mLooks.mRace.empty())
            {
                record.mRace = ESM::RefId::deserializeText(puppet.mLooks.mRace);
                record.mHead = ESM::RefId::deserializeText(puppet.mLooks.mHead);
                record.mHair = ESM::RefId::deserializeText(puppet.mLooks.mHair);
                record.setIsMale(puppet.mLooks.mFemale == 0);
            }
            // Own id: the player's would overwrite our record and Lua would treat it as the player
            record.mId = ESM::RefId();
            const ESM::NPC* created = store.insert(record);
            MWWorld::ManualRef ref(store, created->mId);
            ESM::Position position;
            position.pos[0] = sample->mPosition.x();
            position.pos[1] = sample->mPosition.y();
            position.pos[2] = sample->mPosition.z();
            position.rot[0] = 0;
            position.rot[1] = 0;
            position.rot[2] = sample->mYaw;
            body = world.placeObject(ref.getPtr(), cell, position);
            ++mSceneEvents.mPuppetsMade;
            puppet.mRefNum = body.getCellRef().getRefNum();
            puppet.mPlacedAt.reset();
            world.addRemotePlayer(body); // players pass through players
            puppet.mEquipmentChanged = true; // dress the new body
        }

        if (puppet.mEquipmentChanged)
        {
            // The body's own inventory is only for show
            puppet.mEquipmentChanged = false;
            MWWorld::InventoryStore& inventory = body.getClass().getInventoryStore(body);
            const MWWorld::ESMStore& records = world.getStore();
            inventory.clear();
            for (const Protocol::InventoryItem& item : puppet.mEquipment)
            {
                const ESM::RefId id = ESM::RefId::deserializeText(item.mRecord);
                if (records.find(id) == 0 || item.mSlot < 0 || item.mSlot >= MWWorld::InventoryStore::Slots)
                    continue;
                const MWWorld::ContainerStoreIterator added
                    = static_cast<MWWorld::ContainerStore&>(inventory).add(id, 1, false);
                try
                {
                    inventory.equip(item.mSlot, added);
                }
                catch (const std::exception& e)
                {
                    Log(Debug::Warning) << "Multiplayer: " << puppet.mName << " could not wear " << item.mRecord << ": "
                                        << e.what();
                }
            }
        }

        // Only the server's track moves it: local physics would walk it on and snap it to the ground, and the
        // next frame put it back. Others still bump into it.
        world.setActorCollisionMode(body, false, true);
        if (puppet.mPlacedAt)
            noteDrift(body.getRefData().getPosition().asVec3() - *puppet.mPlacedAt);
        // Movement settings only pick the walk or run animation
        place(body, sample->mPosition, sample->mYaw, puppet.mLastState.mPitch);
        puppet.mPlacedAt = body.getRefData().getPosition().asVec3();
        mFollowing.push_back(body.getCellRef().getRefNum());
        const Protocol::PlayerState& state = puppet.mLastState;
        MWMechanics::Movement& movement = body.getClass().getMovementSettings(body);
        movement.mPosition[0] = state.mRight;
        movement.mPosition[1] = state.mForward;
        movement.mPosition[2] = (state.mFlags & Protocol::Input::sJump) ? 1.f : 0.f;
        MWMechanics::CreatureStats& stats = body.getClass().getCreatureStats(body);
        stats.setMovementFlag(MWMechanics::CreatureStats::Flag_Run, (state.mFlags & Protocol::Input::sRun) != 0);
        stats.setMovementFlag(MWMechanics::CreatureStats::Flag_Sneak, (state.mFlags & Protocol::Input::sSneak) != 0);
        // The swing hits nothing here
        const auto stance = static_cast<MWMechanics::DrawState>(state.mStance);
        if (stats.getDrawState() != stance)
            stats.setDrawState(stance);
        if (!state.mSpell.empty())
            stats.getSpells().setSelectedSpell(ESM::RefId::deserializeText(state.mSpell));
        // Hold an unseen press for a frame so quick clicks still swing, shoot or cast
        const bool pressed = puppet.mAppliedAttacks && *puppet.mAppliedAttacks != state.mAttacks;
        puppet.mAppliedAttacks = state.mAttacks;
        stats.setAttackingOrSpell((state.mFlags & Protocol::Input::sAttack) != 0 || pressed);
        mirrorHealth(body, state.mHealth, (state.mFlags & Protocol::Input::sDead) != 0);
        const std::uint8_t started = state.mFlags & ~puppet.mAppliedFlags;
        if (started & Protocol::Input::sHit)
            stats.setHitRecovery(true);
        if (started & Protocol::Input::sKnockdown)
            stats.setKnockedDown(true);
        puppet.mAppliedFlags = state.mFlags;
    }

    void ClientHook::animateActor(const MWWorld::Ptr& actor, const Track& track, double renderTime, ActorStatus& status)
    {
        using A = Protocol::ActorState;
        const bool dead = (status.mFlags & A::sDead) != 0;
        MWMechanics::CreatureStats& stats = actor.getClass().getCreatureStats(actor);
        const bool firstSight = !status.mAnimated;
        status.mAnimated = true;
        if (firstSight && dead && !stats.isDead())
        {
            // Already dead when first seen: a corpse, as vanilla places one, not a replayed death.
            // Re-adding the controller starts it at the end of the death animation.
            mirrorHealth(actor, status.mHealth, true);
            stats.setDeathAnimationFinished(true);
            MWBase::MechanicsManager& mechanics = *MWBase::Environment::get().getMechanicsManager();
            mechanics.remove(actor, true);
            mechanics.add(actor);
        }
        mirrorHealth(actor, status.mHealth, dead);
        MWMechanics::Movement& movement = actor.getClass().getMovementSettings(actor);
        if (dead)
        {
            movement.mPosition[0] = movement.mPosition[1] = 0;
            stats.setAttackingOrSpell(false);
            return;
        }

        // Match walk or run to the track so the animation fits the server's AI
        const std::optional<Track::Sample> now = track.at(renderTime);
        const std::optional<Track::Sample> before = track.at(renderTime - 0.1);
        movement.mPosition[0] = movement.mPosition[1] = 0;
        if (now && before)
        {
            osg::Vec2f velocity(now->mPosition.x() - before->mPosition.x(), now->mPosition.y() - before->mPosition.y());
            velocity /= 0.1f;
            const float speed = velocity.length();
            if (speed > 20.f)
            {
                const osg::Vec2f forward(std::sin(now->mYaw), std::cos(now->mYaw));
                const osg::Vec2f right(std::cos(now->mYaw), -std::sin(now->mYaw));
                movement.mPosition[1] = (velocity * forward) / speed;
                movement.mPosition[0] = (velocity * right) / speed;
            }
        }
        stats.setMovementFlag(MWMechanics::CreatureStats::Flag_Run, (status.mFlags & A::sRun) != 0);
        stats.setMovementFlag(MWMechanics::CreatureStats::Flag_Sneak, (status.mFlags & A::sSneak) != 0);

        // The swing hits nothing here
        const auto stance = static_cast<MWMechanics::DrawState>(status.mStance);
        if (stats.getDrawState() != stance)
            stats.setDrawState(stance);
        if (!status.mSpell.empty())
            stats.getSpells().setSelectedSpell(ESM::RefId::deserializeText(status.mSpell));
        // Start the server's cast once its hands are ready; only the caster's side shows
        if ((status.mFlags & A::sCasting) == 0)
            status.mCastPending = false;
        else if ((status.mAppliedFlags & A::sCasting) == 0)
            status.mCastPending = true;
        if (status.mCastPending && MWBase::Environment::get().getMechanicsManager()->isCastingSpell(actor))
            status.mCastPending = false;
        stats.setAttackingOrSpell((status.mFlags & A::sAttack) != 0
            || (status.mCastPending && stance == MWMechanics::DrawState::Spell));

        // Once per hit
        const std::uint8_t started = status.mFlags & ~status.mAppliedFlags;
        if (started & A::sHit)
            stats.setHitRecovery(true);
        if (started & A::sKnockdown)
            stats.setKnockedDown(true);
        status.mAppliedFlags = status.mFlags;

        // Play the server's idle as wander AI would, again while it goes on
        MWBase::MechanicsManager& mechanics = *MWBase::Environment::get().getMechanicsManager();
        if (status.mIdle >= 2)
        {
            const std::string group = "idle" + std::to_string(status.mIdle);
            if (status.mIdle != status.mAppliedIdle || !mechanics.checkAnimationPlaying(actor, group))
                mechanics.playAnimationGroup(actor, group, 0, 1);
        }
        else if (status.mAppliedIdle >= 2)
            mechanics.clearAnimationQueue(actor, false);
        status.mAppliedIdle = status.mIdle;
    }

    void ClientHook::removePuppet(std::uint32_t playerId)
    {
        const auto found = mPuppets.find(playerId);
        if (found == mPuppets.end())
            return;
        if (found->second.mRefNum)
        {
            const MWWorld::Ptr body = MWBase::Environment::get().getWorldModel()->getPtr(*found->second.mRefNum);
            if (!body.isEmpty())
                MWBase::Environment::get().getWorld()->deleteObject(body);
        }
        mPuppets.erase(found);
    }

    void ClientHook::applyPendingEquipment()
    {
        if (mPendingEquipment.empty())
            return;
        std::vector<Protocol::ActorEquipment> pending;
        for (const auto& [key, equipment] : mPendingEquipment)
        {
            const MWWorld::Ptr actor = localObject(equipment.mActor);
            if (!actor.isEmpty() && actor.isInCell()
                && MWBase::Environment::get().getWorldScene()->isCellActive(*actor.getCell()))
                pending.push_back(equipment);
        }
        for (const Protocol::ActorEquipment& equipment : pending)
            applyActorEquipment(equipment);
    }

    void ClientHook::logSceneEvents()
    {
        const double at = osg::Timer::instance()->time_s();
        if (at - mSceneEventsSince < 1.0)
            return;
        const SceneEvents& e = mSceneEvents;
        std::string messages;
        for (std::size_t i = 0; i < e.mMessages.size(); ++i)
            if (e.mMessages[i] > 0)
                messages += (messages.empty() ? "" : " ") + std::to_string(i) + "x" + std::to_string(e.mMessages[i]);
        if (!messages.empty() || e.mPlaced || e.mEnabled || e.mDisabled || e.mDeleted || e.mDoorTurns || e.mActorsBack
            || e.mPuppetsMade || e.mPuppetsMoved || e.mEquipment)
            Log(Debug::Info) << "Multiplayer: scene at t=" << static_cast<int>(mSceneEventsSince * 1000) << "-"
                             << static_cast<int>(at * 1000) << " ms: messages [" << messages << "], placed " << e.mPlaced
                             << ", enabled " << e.mEnabled << ", disabled " << e.mDisabled << ", deleted " << e.mDeleted
                             << ", door turns " << e.mDoorTurns << ", actors back in view " << e.mActorsBack
                             << ", puppets made " << e.mPuppetsMade << ", moved " << e.mPuppetsMoved
                             << ", equipment " << e.mEquipment;
        mSceneEvents = SceneEvents();
        mSceneEventsSince = at;
        if (mDrift.mMax > 1.f)
            Log(Debug::Info) << "Multiplayer: remote players moved between frames by something other than the "
                                "server, mean "
                             << mDrift.mSum / mDrift.mFrames << " (vertical " << mDrift.mVertical / mDrift.mFrames
                             << "), max " << mDrift.mMax << " units over " << mDrift.mFrames << " frames";
        mDrift = Drift();
    }

    void ClientHook::noteDrift(const osg::Vec3f& moved)
    {
        const float length = moved.length();
        ++mDrift.mFrames;
        mDrift.mSum += length;
        mDrift.mVertical += std::abs(moved.z());
        mDrift.mMax = std::max(mDrift.mMax, length);
    }

    void ClientHook::drawActors(double renderTime)
    {
        applyPendingEquipment();
        MWWorld::WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
        MWWorld::Scene& scene = *MWBase::Environment::get().getWorldScene();
        for (auto it = mActorTracks.begin(); it != mActorTracks.end();)
        {
            if (renderTime - it->second.latestTime() > trackTimeout)
            {
                mActorStatus.erase(it->first);
                it = mActorTracks.erase(it); // out of view
                continue;
            }
            MWWorld::Ptr actor = localObject(Protocol::RefNum{
                static_cast<std::uint32_t>(it->first & 0xffffffffu), static_cast<std::int32_t>(it->first >> 32) });
            const std::optional<Track::Sample> sample = it->second.at(renderTime);
            // Crossed into a cell not shown here, or left in an unloaded one: put it back where
            // the server has it, or it would fight unseen.
            if (sample && !actor.isEmpty() && actor.isInCell() && !scene.isCellActive(*actor.getCell())
                && actor.getCell()->isExterior())
            {
                if (MWWorld::CellStore* cell = activeExteriorCellAt(sample->mPosition))
                {
                    actor = MWBase::Environment::get().getWorld()->moveObject(actor, cell, sample->mPosition);
                    ++mSceneEvents.mActorsBack;
                }
            }
            if (sample && !actor.isEmpty() && actor.isInCell() && scene.isCellActive(*actor.getCell()))
            {
                const auto status = mActorStatus.find(it->first);
                const float pitch = status != mActorStatus.end() ? status->second.mPitch : 0.f;
                const osg::Vec3f here = actor.getRefData().getPosition().asVec3();
                MWBase::Environment::get().getWorld()->setActorCollisionMode(actor, false, true);
                mFollowing.push_back(actor.getCellRef().getRefNum());
                // Idling near the server's spot: its own idle moves it a little, as in vanilla,
                // so the shift matches the animation.
                if (status != mActorStatus.end() && status->second.mIdle >= 2
                    && (sample->mPosition - here).length() < idleSlack)
                    place(actor, here, sample->mYaw, pitch);
                else
                    place(actor, sample->mPosition, sample->mYaw, pitch);
                if (status != mActorStatus.end())
                    animateActor(actor, it->second, renderTime, status->second);
            }
            ++it;
        }
    }

    void ClientHook::afterMechanics(float /*dt*/)
    {
        // The animations ran; what they would move, the server moves
        for (const ESM::RefNum& refNum : mFollowing)
        {
            const MWWorld::Ptr ptr = MWBase::Environment::get().getWorldModel()->getPtr(refNum);
            if (!ptr.isEmpty() && ptr.isInCell())
                MWBase::Environment::get().getWorld()->queueMovement(ptr, osg::Vec3f());
        }
        mFollowing.clear();
        if (!mWelcomed || mDisconnected)
            return;
        const MWWorld::Ptr player = MWBase::Environment::get().getWorld()->getPlayerPtr();
        const ESM::Position& position = player.getRefData().getPosition();

        Protocol::Input input;
        input.mSequence = ++mSequence;
        input.mYaw = position.rot[2];
        input.mPitch = position.rot[0];
        if (const auto* controls = MWBase::Environment::get().getLuaManager()->getActorControls(player))
        {
            input.mForward = controls->mMovement;
            input.mRight = controls->mSideMovement;
            if (controls->mRun)
                input.mFlags |= Protocol::Input::sRun;
            if (controls->mSneak)
                input.mFlags |= Protocol::Input::sSneak;
            if (controls->mUse != MWMechanics::AttackType::NoAttack)
                input.mFlags |= Protocol::Input::sAttack;
        }
        input.mStance = static_cast<std::uint8_t>(player.getClass().getCreatureStats(player).getDrawState());
        updateMap();
        pumpMap();
        input.mJumps = mJumps;
        input.mAttacks = mAttacks;
        input.mTeleports = mTeleports.value_or(0);
        updateFades();
        updateLoops();
        if (mLevelUpAt && std::chrono::steady_clock::now() >= *mLevelUpAt)
        {
            mLevelUpAt.reset();
            MWBase::Environment::get().getWindowManager()->pushGuiMode(MWGui::GM_Levelup);
        }
        if (mChoiceOpen)
        {
            const int pressed = MWBase::Environment::get().getWindowManager()->readPressedButton();
            if (pressed != -1)
            {
                mChoiceOpen = false;
                mEndpoint->send(mConnection, Protocol::encode(Protocol::ClientMessage(Protocol::ChoiceAnswer{ pressed })),
                    Net::Delivery::Reliable);
                Log(Debug::Info) << "Multiplayer: chose button " << pressed;
            }
        }
        if (mJailMessage && now() >= mJailMessage->first)
        {
            MWBase::Environment::get().getInputManager()->toggleControlSwitch("playercontrols", true);
            MWBase::Environment::get().getWindowManager()->interactiveMessageBox(
                mJailMessage->second, { "#{Interface:OK}" });
            mJailMessage.reset();
        }
        // Physics hasn't run yet; the server takes this position so its body doesn't drift
        input.mPosition = toWire(position.asVec3());
        input.mFlags |= Protocol::Input::sReported;
        mEndpoint->send(mConnection, Protocol::encode(Protocol::ClientMessage(input)), Net::Delivery::Unreliable);
    }
}
