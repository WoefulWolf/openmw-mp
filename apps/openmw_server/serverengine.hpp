#ifndef OPENMW_SERVER_SERVERENGINE_H
#define OPENMW_SERVER_SERVERENGINE_H

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <osg/ref_ptr>

#include <components/compiler/extensions.hpp>
#include <components/files/collections.hpp>
#include <components/toutf8/toutf8.hpp>
#include <components/translation/translation.hpp>

#include "../openmw/mwbase/environment.hpp"

#include "cellownership.hpp"
#include "doortest.hpp"
#include "netserver.hpp"
#include "presentation.hpp"
#include "remoteplayers.hpp"
#include "testwalker.hpp"
#include "tickstats.hpp"

namespace osgViewer
{
    class Viewer;
}

namespace Files
{
    class ConfigurationManager;
}

namespace VFS
{
    class Manager;
}

namespace Resource
{
    class ResourceSystem;
}

namespace SceneUtil
{
    class WorkQueue;
    class UnrefQueue;
}

namespace L10n
{
    class Manager;
}

namespace Stereo
{
    class Manager;
}

namespace Misc
{
    class FrameStats;
}

namespace MWLua
{
    class LuaManager;
    class Worker;
}

namespace MWScript
{
    class ScriptManager;
    class CompilerContext;
}

namespace MWSound
{
    class SoundManager;
}

namespace MWWorld
{
    class World;
}

namespace MWMechanics
{
    class MechanicsManager;
}

namespace MWDialogue
{
    class DialogueManager;
    class Journal;
}

namespace MWState
{
    class StateManager;
}

namespace OMWServer
{
    class HeadlessContext;
    class NullInputManager;
    class NullWindowManager;

    struct ServerOptions
    {
        double mTickRate = 30.0;
        double mDurationSeconds = 0; // 0: until stopped or the walk finishes
        std::string mWalkRoute;
        int mTestPlayers = 1; // headless load test, the engine's player included
        int mPort = Multiplayer::Net::defaultPort; // 0: no networking
        std::string mSpawnLocation = "Seyda Neen";
        std::string mDoorTest; // town, empty for none
        std::string mItemTest; // town, empty for none
        std::string mContainerTest; // town, empty for none
        std::vector<std::string> mStartItems; // given to each joining player
        std::string mStartClass; // empty keeps the player record's stats
        bool mSkipChargen = false; // new characters start in the spawn town (always with a start class)
        float mLingerSeconds = 10; // how long a disconnected player's body stays
        std::filesystem::path mDatabase; // empty for multiplayer.sqlite3 in the user data
        std::vector<std::pair<std::string, std::string>> mStoryTest; // character name, console line
        bool mTestConsole = false;
        bool mChaseEvade = true; // chase-limit evade: heals, unhurt while returning, fleeing not limited
        double mRespawnMinuteSeconds = 60; // less for tests
        std::vector<std::string> mSpawnTowns; // new characters start in each in turn
        std::filesystem::path mTickLog;
        double mReportIntervalSeconds = 10.0;
    };

    /// Headless OpenMW: the engine's world, scripts, mechanics, physics and Lua at a fixed tick rate.
    /// Mirrors OMW::Engine::prepareEngine and frame; keep in step when rebasing.
    class ServerEngine
    {
    public:
        explicit ServerEngine(Files::ConfigurationManager& configurationManager);
        ~ServerEngine();

        void setDataDirs(const Files::PathContainer& dataDirs);
        void addArchive(const std::string& archive);
        void setResourceDir(const std::filesystem::path& parResDir);
        void addContentFile(const std::string& file);
        void addGroundcoverFile(const std::string& file);
        void setCell(const std::string& cellName);
        void setEncoding(const ToUTF8::FromType& encoding);
        void setWarningsMode(int mode);
        void setRandomSeed(unsigned int seed);
        void setOptions(ServerOptions options);

        /// Loads content, starts a new game and ticks until the run ends
        void run();

        /// Stops after the current tick. Safe from any thread, e.g. a Ctrl+C handler.
        static void requestStop();

    private:
        void prepare();
        void tick(float dt, unsigned tickNumber);
        void executeLocalScripts();
        std::vector<ESM::RefId> activeCellIds() const;
        std::size_t activeActorCount() const;
        void spawnTestPlayers();

        Files::ConfigurationManager& mCfgMgr;
        MWBase::Environment mEnvironment;
        ServerOptions mOptions;

        ToUTF8::FromType mEncoding;
        std::unique_ptr<ToUTF8::Utf8Encoder> mEncoder;
        Files::PathContainer mDataDirs;
        std::vector<std::string> mArchives;
        std::filesystem::path mResDir;
        std::vector<std::string> mContentFiles;
        std::vector<std::string> mGroundcoverFiles;
        std::string mCellName;
        int mWarningsMode = 1;
        unsigned int mRandomSeed = 0;
        Files::Collections mFileCollections;
        Translation::Storage mTranslationDataStorage;
        Compiler::Extensions mExtensions;

        osg::ref_ptr<osgViewer::Viewer> mViewer;
        std::unique_ptr<HeadlessContext> mHeadlessContext;
        std::unique_ptr<Stereo::Manager> mStereoManager;
        std::unique_ptr<VFS::Manager> mVFS;
        std::unique_ptr<Resource::ResourceSystem> mResourceSystem;
        std::shared_ptr<SceneUtil::WorkQueue> mWorkQueue;
        std::unique_ptr<SceneUtil::UnrefQueue> mUnrefQueue;
        std::unique_ptr<L10n::Manager> mL10nManager;
        std::unique_ptr<MWLua::LuaManager> mLuaManager;
        std::unique_ptr<NullWindowManager> mWindowManager;
        std::unique_ptr<NullInputManager> mInputManager;
        Presentation mPresentation; // sounds and effects for nearby players
        std::unique_ptr<MWSound::SoundManager> mSoundManager;
        std::unique_ptr<MWWorld::World> mWorld;
        std::unique_ptr<MWScript::CompilerContext> mScriptContext;
        std::unique_ptr<MWScript::ScriptManager> mScriptManager;
        std::unique_ptr<MWMechanics::MechanicsManager> mMechanicsManager;
        std::unique_ptr<MWDialogue::Journal> mJournal;
        std::unique_ptr<MWDialogue::DialogueManager> mDialogueManager;
        std::unique_ptr<MWState::StateManager> mStateManager;
        std::unique_ptr<Misc::FrameStats> mFrameStats;
        std::unique_ptr<MWLua::Worker> mLuaWorker;

        CellOwnership mCellOwnership;
        std::optional<TestWalker> mWalker;
        RemotePlayers mRemotePlayers;
        std::vector<TestWalker> mRemoteWalkers;
        std::unique_ptr<Storage> mStorage; // outlives the server, which saves into it
        std::unique_ptr<NetServer> mNetServer;
        std::optional<DoorTest> mDoorTest;
        std::optional<ItemTest> mItemTest;
        std::optional<ContainerTest> mContainerTest;
        std::optional<TickStats> mTickStats;
    };
}

#endif
