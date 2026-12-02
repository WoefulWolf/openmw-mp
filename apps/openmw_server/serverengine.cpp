#include "serverengine.hpp"

#include <atomic>
#include <chrono>
#include <thread>

#include <osgViewer/Viewer>

#include <components/detournavigator/navigator.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/compiler/extensions0.hpp>
#include <components/esm3/loadcrea.hpp>
#include <stdexcept>
#include <string_view>

#include <components/esm3/loadclas.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/debug/debuglog.hpp>
#include <components/files/configurationmanager.hpp>
#include <components/l10n/manager.hpp>
#include <components/misc/framestats.hpp>
#include <components/misc/rng.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/resource/scenemanager.hpp>
#include <components/sceneutil/unrefqueue.hpp>
#include <components/sceneutil/workqueue.hpp>
#include <components/settings/values.hpp>
#include <components/stereo/stereomanager.hpp>
#include <components/version/version.hpp>
#include <components/vfs/manager.hpp>
#include <components/vfs/registerarchives.hpp>

#include "../openmw/mwclass/classes.hpp"
#include "../openmw/mwdialogue/dialoguemanagerimp.hpp"
#include "../openmw/mwdialogue/journalimp.hpp"
#include "../openmw/mwlua/luamanagerimp.hpp"
#include "../openmw/mwlua/worker.hpp"
#include "../openmw/mwmechanics/actorutil.hpp"
#include "../openmw/mwmechanics/mechanicsmanagerimp.hpp"
#include "../openmw/mwmechanics/pathfinding.hpp"
#include "../openmw/mwscript/interpretercontext.hpp"
#include "../openmw/mwscript/scriptmanagerimp.hpp"
#include "../openmw/mwscript/soundextensions.hpp"
#include "../openmw/mwrender/animation.hpp"
#include "../openmw/mwrender/npcanimation.hpp"
#include "../openmw/mwworld/worldmodel.hpp"
#include "../openmw/mwsound/soundmanagerimp.hpp"
#include "../openmw/mwstate/statemanagerimp.hpp"
#include "../openmw/mwworld/cellstore.hpp"
#include "../openmw/mwworld/class.hpp"
#include "../openmw/mwworld/datetimemanager.hpp"
#include "../openmw/mwworld/globals.hpp"
#include "../openmw/mwworld/scene.hpp"
#include "../openmw/mwworld/worldimp.hpp"

#include "headless/headlesscontext.hpp"
#include "headless/nullinputmanager.hpp"
#include "headless/nullwindowmanager.hpp"

namespace OMWServer
{
    namespace
    {
        std::atomic<bool> sStopRequested{ false };

        // Nothing reads viewer frame stats here; TickStats measures the tick
        class NoFrameStats final : public Misc::FrameStats
        {
        public:
            bool collectStats(const std::string&) const override { return false; }
            void setAttribute(unsigned int, const std::string&, double) override {}
        };
    }

    void ServerEngine::requestStop()
    {
        sStopRequested = true;
    }

    ServerEngine::ServerEngine(Files::ConfigurationManager& configurationManager)
        : mCfgMgr(configurationManager)
        , mEncoding(ToUTF8::WINDOWS_1252)
        , mCellOwnership("world-0")
    {
    }

    ServerEngine::~ServerEngine()
    {
        MWScript::Sound::setSayHook({});
        if (mLuaWorker)
            mLuaWorker->join();
        mLuaWorker = nullptr;
        mMechanicsManager = nullptr;
        mDialogueManager = nullptr;
        mJournal = nullptr;
        mScriptManager = nullptr;
        mWorld = nullptr;
        mStereoManager = nullptr;
        mSoundManager = nullptr;
        mInputManager = nullptr;
        mWindowManager = nullptr;
        mLuaManager = nullptr;
        mL10nManager = nullptr;
        mStateManager = nullptr;
        mUnrefQueue = nullptr;
        mWorkQueue = nullptr;
        mResourceSystem = nullptr;
        mViewer = nullptr;
        mHeadlessContext = nullptr;
    }

    void ServerEngine::setDataDirs(const Files::PathContainer& dataDirs)
    {
        mDataDirs = dataDirs;
        mDataDirs.insert(mDataDirs.begin(), mResDir / "vfs");
        mFileCollections = Files::Collections(mDataDirs);
    }

    void ServerEngine::addArchive(const std::string& archive)
    {
        mArchives.push_back(archive);
    }

    void ServerEngine::setResourceDir(const std::filesystem::path& parResDir)
    {
        mResDir = parResDir;
        if (!Version::checkResourcesVersion(mResDir))
            Log(Debug::Error) << "Resources dir " << mResDir << " doesn't match the server binary";
    }

    void ServerEngine::addContentFile(const std::string& file)
    {
        mContentFiles.push_back(file);
    }

    void ServerEngine::addGroundcoverFile(const std::string& file)
    {
        mGroundcoverFiles.push_back(file);
    }

    void ServerEngine::setCell(const std::string& cellName)
    {
        mCellName = cellName;
    }

    void ServerEngine::setEncoding(const ToUTF8::FromType& encoding)
    {
        mEncoding = encoding;
    }

    void ServerEngine::setWarningsMode(int mode)
    {
        mWarningsMode = mode;
    }

    void ServerEngine::setRandomSeed(unsigned int seed)
    {
        mRandomSeed = seed;
    }

    void ServerEngine::setOptions(ServerOptions options)
    {
        mOptions = std::move(options);
    }

    void ServerEngine::prepare()
    {
        mStateManager = std::make_unique<MWState::StateManager>(mCfgMgr.getUserDataPath() / "saves", mContentFiles);
        mEnvironment.setStateManager(*mStateManager);

        // The scene graph is kept for animation, bounds and rays; nothing is ever rendered
        mViewer = new osgViewer::Viewer;
        mViewer->setReleaseContextAtEndOfFrameHint(false);
        mViewer->setUseConfigureAffinity(false);
        mHeadlessContext = std::make_unique<HeadlessContext>();
        mHeadlessContext->attach(*mViewer);

        Log(Debug::Info) << "startup: viewer ready";
        // Plants open a container window as in vanilla. Graphic herbalism would make the server
        // harvest them into the body while the client loots them.
        Settings::game().mGraphicHerbalism.set(false);
        // Nothing is drawn, so NPCs skip the models of parts that are only seen
        MWRender::NpcAnimation::setSeenPartsEnabled(false);
        // Each character runs the start scripts, which look up over a hundred objects by id; a lookup that
        // misses the cache goes through every listed cell, and a server lists many
        Settings::cells().mPointersCacheSize.set(1000);
        mStereoManager = std::make_unique<Stereo::Manager>(
            mViewer, false, Settings::camera().mNearClip, Settings::camera().mViewingDistance);

        osg::ref_ptr<osg::Group> rootNode(new osg::Group);
        mViewer->setSceneData(rootNode);

        Log(Debug::Info) << "startup: stereo ready";
        mVFS = std::make_unique<VFS::Manager>();
        VFS::registerArchives(mVFS.get(), mFileCollections, mArchives, true, &mEncoder->getStatelessEncoder());

        Log(Debug::Info) << "startup: vfs ready";
        mResourceSystem = std::make_unique<Resource::ResourceSystem>(
            mVFS.get(), Settings::cells().mCacheExpiryDelay, &mEncoder->getStatelessEncoder());
        mResourceSystem->getSceneManager()->getShaderManager().setMaxTextureUnits(8);
        mResourceSystem->getSceneManager()->setUnRefImageDataAfterApply(false);
        mEnvironment.setResourceSystem(*mResourceSystem);

        mWorkQueue = std::make_shared<SceneUtil::WorkQueue>(Settings::cells().mPreloadNumThreads);
        mUnrefQueue = std::make_unique<SceneUtil::UnrefQueue>();

        mL10nManager = std::make_unique<L10n::Manager>(mVFS.get());
        mL10nManager->setPreferredLocales(Settings::general().mPreferredLocales, Settings::general().mGmstOverridesL10n);
        mEnvironment.setL10nManager(*mL10nManager);

        mLuaManager = std::make_unique<MWLua::LuaManager>(mVFS.get(), mResDir / "lua_libs");
        mLuaManager->setClientScriptsEnabled(false);
        // A city cell brings hundreds of objects with scripts (40 to 60 ms to start); spread them over ticks
        mLuaManager->setAutoStartBudget(0.005);
        mEnvironment.setLuaManager(*mLuaManager);

        mResourceSystem->getSceneManager()->setShaderPath(mResDir / "shaders");

        Log(Debug::Info) << "startup: lua ready";
        mWindowManager = std::make_unique<NullWindowManager>(
            mTranslationDataStorage, Version::getOpenmwVersionDescription());
        mEnvironment.setWindowManager(*mWindowManager);

        mInputManager = std::make_unique<NullInputManager>();
        mEnvironment.setInputManager(*mInputManager);

        auto sounds = std::make_unique<ServerSoundManager>(mVFS.get(), mPresentation);
        // A script's Say goes to the players who hear it, with its subtitle
        MWScript::Sound::setSayHook(
            [manager = sounds.get()](const MWWorld::Ptr& actor, std::string_view file, std::string_view text) {
                manager->addSay(actor, file, text);
                return true;
            });
        mSoundManager = std::move(sounds);
        mEnvironment.setSoundManager(*mSoundManager);

        Log(Debug::Info) << "startup: sound ready";
        mWorld = std::make_unique<MWWorld::World>(mResourceSystem.get(), -1, mCellName, mCfgMgr.getUserDataPath());
        mEnvironment.setWorld(*mWorld);
        MWRender::Animation::setEffectListener([this](const MWWorld::Ptr& ptr, bool removed, std::string_view model,
                                                   std::string_view effectId, bool loop, std::string_view bone,
                                                   std::string_view texture, bool ambientLight) {
            if (ptr.isEmpty() || !ptr.isInCell() || !ptr.getCellRef().getRefNum().isSet())
                return;
            mPresentation.add(Presentation::ObjectEffect{ ptr.getCellRef().getRefNum(),
                ptr.getRefData().getPosition().asVec3(), ptr.getCell()->getCell()->getWorldSpace(), removed,
                std::string(model), std::string(effectId), std::string(bone), std::string(texture), loop,
                ambientLight });
        });
        mWorld->setEffectListener([this](VFS::Path::NormalizedView model, const std::string& texture,
                                      const osg::Vec3f& position, float scale, bool magic, bool ambientLight) {
            mPresentation.add(Presentation::Effect{
                std::string(model.value()), texture, position, scale, magic, ambientLight });
        });
        mEnvironment.setWorldModel(mWorld->getWorldModel());
        mEnvironment.setESMStore(mWorld->getStore());

        const MWWorld::Store<ESM::GameSetting>* gmst = &mWorld->getStore().get<ESM::GameSetting>();
        mL10nManager->setGmstLoader([gmst](std::string_view gmstName) -> const std::string* {
            const ESM::GameSetting* res = gmst->search(gmstName);
            if (res && res->mValue.getType() == ESM::VT_String)
                return &res->mValue.getString();
            return nullptr;
        });
        mWindowManager->setStore(mWorld->getStore());

        mTranslationDataStorage.setEncoder(mEncoder.get());
        for (const std::string& contentFile : mContentFiles)
            mTranslationDataStorage.loadTranslationData(mFileCollections, contentFile);

        Compiler::registerExtensions(mExtensions);
        mScriptContext = std::make_unique<MWScript::CompilerContext>(MWScript::CompilerContext::Type_Full);
        mScriptContext->setExtensions(&mExtensions);
        mScriptManager = std::make_unique<MWScript::ScriptManager>(mWorld->getStore(), *mScriptContext, mWarningsMode);
        mEnvironment.setScriptManager(*mScriptManager);

        mMechanicsManager = std::make_unique<MWMechanics::MechanicsManager>();
        mMechanicsManager->setHeadTracking(false);
        mEnvironment.setMechanicsManager(*mMechanicsManager);

        mJournal = std::make_unique<MWDialogue::Journal>();
        mEnvironment.setJournal(*mJournal);

        mDialogueManager = std::make_unique<MWDialogue::DialogueManager>(mExtensions, mTranslationDataStorage);
        mEnvironment.setDialogueManager(*mDialogueManager);

        Log(Debug::Info) << "startup: scripts ready";
        mLuaManager->loadPermanentStorage(mCfgMgr.getUserConfigPath());
        mLuaManager->initPreLoad();

        const auto loadStart = std::chrono::steady_clock::now();
        Loading::Listener listener;
        mWorld->loadData(mFileCollections, mContentFiles, mGroundcoverFiles, mEncoder.get(), &listener);
        Log(Debug::Info) << "Content loaded in "
                         << std::chrono::duration<double>(std::chrono::steady_clock::now() - loadStart).count()
                         << " s";

        Log(Debug::Info) << "startup: content ready";
        mWorld->init(Debug::Error, mViewer, std::move(rootNode), mWorkQueue, *mUnrefQueue);
        mEnvironment.setWorldScene(mWorld->getWorldScene());
        // Outside navmesh around each player, not the server's own; interiors use pathgrids
        mWorld->getNavigator()->setCentres(ESM::Cell::sDefaultWorldspaceId, {}, nullptr);
        // One preloaded cell per tick so grid changes don't stall
        mWorld->getWorldScene().setIncrementalCellLoading(true, 5.0);
        mWorld->setupPlayer();
        mWorld->setRandomSeed(mRandomSeed);
        mLuaManager->initPostLoad();

        Log(Debug::Info) << "startup: world ready";
        static_cast<ServerSoundManager&>(*mSoundManager).skipNameQuestions(mWorld->getStore());
        mFrameStats = std::make_unique<NoFrameStats>();
        mLuaWorker = std::make_unique<MWLua::Worker>(*mLuaManager);
    }

    void ServerEngine::spawnTestPlayers()
    {
        // Far-apart towns so each player has its own grid
        static const std::vector<std::string> towns = { "Balmora", "Caldera", "Ald-ruhn", "Pelagiad", "Suran",
            "Maar Gan", "Gnisis", "Vivec", "Molag Mar", "Tel Mora", "Sadrith Mora", "Khuul", "Dagon Fel",
            "Gnaar Mok", "Hla Oad", "Ebonheart" };
        constexpr float loopSide = 12000.f; // about 1.5 cells, so every loop changes the grid

        const int remote = std::min<int>(mOptions.mTestPlayers - 1, static_cast<int>(towns.size()));
        for (int i = 0; i < remote; ++i)
        {
            const std::string name = "Test Player " + std::to_string(i + 2);
            ESM::Position start;
            mWorld->findExteriorPosition(towns[i], start);
            const RemotePlayers::Id id = mRemotePlayers.requestSpawn(name, towns[i]);
            // The walker waits until the body is placed
            mRemoteWalkers.emplace_back("player " + std::to_string(i + 2),
                TestWalker::makeLoop("loop-" + towns[i], osg::Vec2f(start.pos[0], start.pos[1]), loopSide),
                [this, id] { return mRemotePlayers.find(id); });
        }
        if (remote > 0)
            Log(Debug::Info) << "Spawned " << remote << " remote test players";
    }

    void ServerEngine::executeLocalScripts()
    {
        MWWorld::LocalScripts& localScripts = mWorld->getLocalScripts();
        localScripts.startIteration();
        std::pair<ESM::RefId, MWWorld::Ptr> script;
        while (localScripts.getNext(script))
        {
            MWScript::InterpreterContext interpreterContext(&script.second.getRefData().getLocals(), script.second);
            mScriptManager->run(script.first, interpreterContext);
        }
    }

    std::vector<ESM::RefId> ServerEngine::activeCellIds() const
    {
        std::vector<ESM::RefId> ids;
        for (const MWWorld::CellStore* cell : mWorld->getWorldScene().getActiveCells())
            ids.push_back(cell->getCell()->getId());
        return ids;
    }

    std::size_t ServerEngine::activeActorCount() const
    {
        std::size_t count = 0;
        for (MWWorld::CellStore* cell : mWorld->getWorldScene().getActiveCells())
        {
            cell->forEachType<ESM::NPC>([&](const MWWorld::Ptr& ptr) {
                if (ptr.getRefData().isEnabled())
                    ++count;
                return true;
            });
            cell->forEachType<ESM::Creature>([&](const MWWorld::Ptr& ptr) {
                if (ptr.getRefData().isEnabled())
                    ++count;
                return true;
            });
        }
        return count;
    }

    // Mirrors OMW::Engine::frame without input, sound, GUI and drawing.
    void ServerEngine::tick(float dt, unsigned tickNumber)
    {
        TickStats& stats = *mTickStats;
        const Misc::FrameClock::time_point statsEpoch = Misc::FrameClock::now();
        Misc::FrameStats& frameStats = *mFrameStats;
        mEnvironment.setFrameDuration(dt);

        try
        {
            {
                TickStats::ScopedPhase phase(stats, TickPhase::Lua);
                mLuaWorker->finishGc();
            }

            {
                TickStats::ScopedPhase phase(stats, TickPhase::Lua);
                // Keep what scripts play and spawn so players see it
                mPresentation.setCapturing(true);
                if (mNetServer)
                    mNetServer->beginActivationLocks();
                mLuaManager->synchronizedUpdate();
                if (mNetServer)
                    mNetServer->endActivationLocks();
                mPresentation.setCapturing(false);
            }
            {
                TickStats::ScopedPhase phase(stats, TickPhase::State);
                mStateManager->update(dt);
            }

            const bool paused = mWorld->getTimeManager()->isPaused();
            const bool running = mStateManager->getState() != MWBase::StateManager::State_NoGame;

            {
                TickStats::ScopedPhase phase(stats, TickPhase::Server);
                if (mNetServer)
                    mNetServer->receive();
                if (running)
                {
                    if (mNetServer)
                    {
                        mNetServer->noticeTeleports();
                        mNetServer->noticeRemovals();
                        mNetServer->noticeRespawns();
                        mNetServer->applyInputs();
                mNetServer->respawnDead();
                        mNetServer->updateSneaking(dt);
                        mNetServer->limitChases();
                        mNetServer->expireLingering();
                    }
                    if (mWalker)
                        mWalker->update(dt);
                    for (TestWalker& walker : mRemoteWalkers)
                        walker.update(dt);
                    mRemotePlayers.update();
                    if (mNetServer)
                        mNetServer->welcomeArrivals();
                    if (mDoorTest)
                        mDoorTest->update(dt);
                    if (mItemTest)
                        mItemTest->update(dt);
                    if (mContainerTest)
                        mContainerTest->update(dt);
                }
            }

            {
                TickStats::ScopedPhase phase(stats, TickPhase::Scripts);
                if (running)
                {
                    if (mWorld->getScriptsEnabled())
                    {
                        // Clients run no Morrowind scripts: what they play and say is told
                        const Presentation::Capture capture(mPresentation);
                        if (mNetServer)
                            mNetServer->runLocalScripts(); // per character
                        else
                            executeLocalScripts();
                        mScriptManager->getGlobalScripts().run();
                        if (mNetServer)
                            mNetServer->runStories();
                    }
                    mWorld->getWorldScene().markCellAsUnchanged();
                    if (!paused)
                    {
                        const double hours = (dt * mWorld->getTimeManager()->getGameTimeScale()) / 3600.0;
                        mWorld->advanceTime(hours, true);
                        mWorld->rechargeItems(dt, true);
                    }
                }
            }
            {
                TickStats::ScopedPhase phase(stats, TickPhase::Mechanics);
                if (running)
                    mMechanicsManager->update(dt, paused);
            }
            {
                TickStats::ScopedPhase phase(stats, TickPhase::Physics);
                if (running)
                {
                    mWorld->updatePhysics(dt, paused, statsEpoch, tickNumber, frameStats);
                    if (mNetServer)
                        mNetServer->settleReportedMoves();
                }
            }
            {
                TickStats::ScopedPhase phase(stats, TickPhase::World);
                if (running)
                    mWorld->update(dt, paused);
            }
        }
        catch (const std::exception& e)
        {
            Log(Debug::Error) << "Error in tick: " << e.what();
        }

        {
            // Update callbacks still drive gameplay; cull and draw never run
            TickStats::ScopedPhase phase(stats, TickPhase::SceneGraph);
            mUnrefQueue->flush(*mWorkQueue);
            mViewer->advance(mWorld->getTimeManager()->getRenderingSimulationTime());
            mViewer->updateTraversal();
        }

        {
            TickStats::ScopedPhase phase(stats, TickPhase::Lua);
            mPresentation.setCapturing(true);
            if (mNetServer)
                mNetServer->beginActivationStates();
            mLuaWorker->allowUpdate(statsEpoch, tickNumber, frameStats);
            mLuaWorker->finishUpdate(statsEpoch, tickNumber, frameStats);
            if (mNetServer)
                mNetServer->endActivationStates();
            mPresentation.setCapturing(false);
            mLuaWorker->gc();
        }
    }

    void ServerEngine::run()
    {
        Misc::Rng::init(mRandomSeed);
        MWClass::registerClasses();
        mEncoder = std::make_unique<ToUTF8::Utf8Encoder>(mEncoding);

        if (!mOptions.mWalkRoute.empty())
        {
            TestWalker::Route route;
            if (!TestWalker::findRoute(mOptions.mWalkRoute, route))
                throw std::runtime_error("Unknown walk route: " + mOptions.mWalkRoute);
            if (mCellName.empty())
                mCellName = route.mStartCell;
            mWalker.emplace("player 1", std::move(route), [] {
                return MWBase::Environment::get().getWorld()->getPlayerPtr();
            });
        }

        prepare();

        mTickStats.emplace(mOptions.mTickRate); // replaced after the startup tick

        // No character generation on a server
        mStateManager->newGame(true);
        if (mWalker && !mWorld->getGodModeState())
        {
            // The walk measures streaming, and a level-1 character on the Bitter Coast won't last
            mWorld->toggleGodMode();
        }
        spawnTestPlayers();
        if (!mOptions.mDoorTest.empty())
            mDoorTest.emplace(mRemotePlayers, mOptions.mDoorTest);
        if (!mOptions.mItemTest.empty())
            mItemTest.emplace(mRemotePlayers, mOptions.mItemTest);
        if (!mOptions.mContainerTest.empty())
            mContainerTest.emplace(mRemotePlayers, mOptions.mContainerTest);

        if (mOptions.mPort > 0)
        {
            NetServer::Settings settings;
            settings.mPort = static_cast<std::uint16_t>(mOptions.mPort);
            settings.mSpawnLocation = mOptions.mSpawnLocation;
        settings.mStartItems = mOptions.mStartItems;
        settings.mLingerSeconds = mOptions.mLingerSeconds;
        settings.mSpawnTowns = mOptions.mSpawnTowns;
        if (!mOptions.mStartClass.empty())
        {
            const ESM::RefId classId = ESM::RefId::stringRefId(mOptions.mStartClass);
            if (mWorld->getStore().get<ESM::Class>().search(classId) == nullptr)
                throw std::runtime_error("No class " + mOptions.mStartClass);
            mRemotePlayers.setStartClass(classId);
        }
            settings.mContentFiles = mContentFiles;
            settings.mTickRate = static_cast<float>(mOptions.mTickRate);
            const std::filesystem::path database = mOptions.mDatabase.empty()
                ? mCfgMgr.getUserDataPath() / "multiplayer.sqlite3"
                : mOptions.mDatabase;
            mStorage = openSqliteStorage(database);
            Log(Debug::Info) << "Storage: characters are saved in " << database;
            settings.mStoryTest = mOptions.mStoryTest;
            settings.mCharacterCreation = mOptions.mStartClass.empty() && !mOptions.mSkipChargen;
            settings.mTestConsole = mOptions.mTestConsole;
            settings.mChaseEvade = mOptions.mChaseEvade;
            settings.mRespawnMinuteSeconds = mOptions.mRespawnMinuteSeconds;
            mNetServer = std::make_unique<NetServer>(std::move(settings), mRemotePlayers, *mStorage,
                NetServer::StoryServices{ mEnvironment, mExtensions, mTranslationDataStorage });
            // Startup scripts run in each character's story instead, never once for the world
            mScriptManager->getGlobalScripts().clear();
            // Navmesh is only around players outside and takes a while to build, so actors go
            // straight where nothing paths, as the engine does without a navmesh.
            MWMechanics::PathFinder::setStraightWhenUnpathed(true);
            // The client fills in the player's own key binding
            MWScript::setActionBindingHook([](std::string_view action) {
                return std::string(1, Multiplayer::Protocol::actionKeyMarker) + std::string(action)
                    + std::string(1, Multiplayer::Protocol::actionKeyMarker);
            });
            if (!mNetServer->start())
                throw std::runtime_error("Could not start networking");

            // The respawn temple search reads every exterior cell's references once, 90 ms in a
            // tick. Do it now.
            const auto markersStart = std::chrono::steady_clock::now();
            std::vector<MWWorld::Ptr> markers;
            for (const std::string_view id : { "templemarker", "divinemarker" })
                MWBase::Environment::get().getWorldModel()->getExteriorPtrs(ESM::RefId::stringRefId(id), markers);
            Log(Debug::Info) << "startup: " << markers.size() << " temple and shrine markers found in "
                             << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - markersStart)
                                    .count()
                             << " ms";
        }

        // A script compiles on its first run; a city's cells start dozens at once. Quietly: one that fails
        // reports it when it runs, as before
        {
            const auto compileStart = std::chrono::steady_clock::now();
            const Debug::Level level = Log::sMinDebugLevel;
            Log::sMinDebugLevel = static_cast<Debug::Level>(0);
            const auto [count, compiled] = mScriptManager->compileAll();
            Log::sMinDebugLevel = level;
            Log(Debug::Info) << "startup: " << compiled << " of " << count << " scripts compiled in "
                             << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - compileStart)
                                    .count()
                             << " ms";
        }

        // The first tick sets up weather, time and scripts (50 to 90 ms); run it before
        // reporting ready and before ticks are measured.
        {
            const auto warmStart = std::chrono::steady_clock::now();
            tick(static_cast<float>(1.0 / mOptions.mTickRate), 0);
            Log(Debug::Info) << "First tick (startup) took "
                             << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - warmStart)
                                    .count()
                             << " ms";
            mTickStats.emplace(mOptions.mTickRate);
            if (!mOptions.mTickLog.empty())
                mTickStats->openCsv(mOptions.mTickLog);
        }
        const MWWorld::Cell& startCell = *mWorld->getPlayerPtr().getCell()->getCell();
        Log(Debug::Info) << "World running at " << mOptions.mTickRate << " Hz in " << startCell.getDisplayName()
                         << " (" << startCell.getGridX() << ", " << startCell.getGridY() << ")";

        using Clock = std::chrono::steady_clock;
        const Clock::duration tickLength = std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double>(1.0 / mOptions.mTickRate));
        const float dt = static_cast<float>(1.0 / mOptions.mTickRate);
        const Clock::time_point start = Clock::now();
        Clock::time_point deadline = start;
        Clock::time_point nextReport = start + std::chrono::duration_cast<Clock::duration>(
                                                   std::chrono::duration<double>(mOptions.mReportIntervalSeconds));
        MWWorld::DateTimeManager& timeManager = *mWorld->getTimeManager();
        unsigned tickNumber = 1;

        while (!mStateManager->hasQuitRequest())
        {
            const Clock::duration lateness = Clock::now() - deadline;
            mTickStats->beginTick();
            {
                TickStats::ScopedPhase phase(*mTickStats, TickPhase::Server);
                if (mHeadlessContext->pumpEvents())
                    requestStop();
            }
            const std::vector<ESM::RefId> before = activeCellIds();

            tick(dt, tickNumber);

            timeManager.updateIsPaused();
            if (!timeManager.isPaused())
            {
                timeManager.setSimulationTime(timeManager.getSimulationTime() + dt);
                timeManager.setRenderingSimulationTime(timeManager.getRenderingSimulationTime() + dt);
            }

            std::vector<ESM::RefId> active;
            {
                TickStats::ScopedPhase phase(*mTickStats, TickPhase::Server);
                active = activeCellIds();
                const CellOwnership::Changes changes = mCellOwnership.update(active);
                if ((changes.mClaimed != 0 || changes.mReleased != 0))
                    Log(Debug::Info) << "cells: claimed " << changes.mClaimed << ", released " << changes.mReleased
                                     << ", owned " << mCellOwnership.ownedCount() << " by "
                                     << mCellOwnership.processId();
                if (!mCellOwnership.verify(active))
                    Log(Debug::Error) << "Cell ownership does not match the active cells";
            }
            if (mNetServer)
            {
                TickStats::ScopedPhase phase(*mTickStats, TickPhase::Server);
                // Saving reads Lua script state, so pause the background Lua GC until the tick ends
                mLuaWorker->finishGc();
                mNetServer->sendSnapshots(tickNumber);
                {
                    std::vector<Presentation::Sound> sounds;
                    std::vector<Presentation::Effect> effects;
                    std::vector<Presentation::ObjectEffect> objectEffects;
                    mPresentation.take(sounds, effects, objectEffects);
                    mNetServer->sendPresentation(sounds, effects, objectEffects);
                    mNetServer->syncLoops(mPresentation);
                }
                mNetServer->syncInventories();
                mNetServer->syncClock();
                mNetServer->endTick();
                mLuaWorker->gc();
            }
            mTickStats->endTick(active.size(), activeActorCount(), active != before, std::max(lateness, Clock::duration::zero()));
            ++tickNumber;

            const Clock::time_point now = Clock::now();
            if (now >= nextReport)
            {
                mTickStats->reportWindow();
                if (mNetServer)
                    mNetServer->reportStorage();
                if (mWalker)
                    mWalker->reportStatus();
                for (const TestWalker& walker : mRemoteWalkers)
                    walker.reportStatus();
                nextReport = now
                    + std::chrono::duration_cast<Clock::duration>(
                        std::chrono::duration<double>(mOptions.mReportIntervalSeconds));
            }

            if (mWalker && mWalker->finished() && mRemoteWalkers.empty())
                break;
            if ((mDoorTest || mItemTest || mContainerTest) && (!mDoorTest || mDoorTest->finished())
                && (!mItemTest || mItemTest->finished()) && (!mContainerTest || mContainerTest->finished()))
                break;
            if (sStopRequested)
            {
                Log(Debug::Info) << "Stopping: requested from the console";
                break;
            }
            if (mOptions.mDurationSeconds > 0
                && now - start >= std::chrono::duration<double>(mOptions.mDurationSeconds))
                break;

            // Fixed rate, no catch-up: a late tick starts the next at once and the schedule restarts
            deadline += tickLength;
            if (deadline > now)
                std::this_thread::sleep_until(deadline);
            else
                deadline = now;
        }

        mTickStats->reportWindow();
        mTickStats->reportSummary();
        if (mNetServer)
        {
            mLuaWorker->finishGc();
            mNetServer->saveAll();
            mNetServer->reportStorage();
        }
        if (mWalker)
            Log(Debug::Info) << "walker " << (mWalker->finished() ? "finished" : "did not finish") << " "
                             << mWalker->route().mName << ", unstick teleports " << mWalker->teleports();
    }
}
