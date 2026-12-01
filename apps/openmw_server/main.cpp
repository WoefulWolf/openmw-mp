#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <boost/program_options/options_description.hpp>
#include <boost/program_options/variables_map.hpp>

#include <osg/Notify>

#include <components/debug/debugging.hpp>
#include <components/fallback/fallback.hpp>
#include <components/fallback/validate.hpp>
#include <components/files/configurationmanager.hpp>
#include <components/files/conversion.hpp>
#include <components/misc/osgpluginchecker.hpp>
#include <components/platform/platform.hpp>
#include <components/settings/settings.hpp>
#include <components/version/version.hpp>

#ifdef _WIN32
#include <components/misc/windows.hpp>
#endif

#include "../openmw/options.hpp"

#include "asynclog.hpp"
#include "crashtrace.hpp"
#include "serverengine.hpp"

namespace
{
    namespace bpo = boost::program_options;

    void addServerOptions(bpo::options_description& desc)
    {
        bpo::options_description server("Server");
        server.add_options()("tick-rate", bpo::value<double>()->default_value(30.0), "simulation ticks per second")(
            "duration", bpo::value<double>()->default_value(0.0), "seconds to run, 0 for no limit")("walk",
            bpo::value<std::string>()->default_value(""), "drive the player along a test route (seyda-neen-balmora)")(
            "tick-log", bpo::value<std::string>()->default_value(""), "write one CSV row per tick to this file")(
            "report-interval", bpo::value<double>()->default_value(10.0), "seconds between tick timing log lines")(
            "port", bpo::value<int>()->default_value(Multiplayer::Net::defaultPort), "UDP port players connect to, 0 for no networking")(
            "spawn", bpo::value<std::string>()->default_value("Seyda Neen"),
            "exterior location where joining players appear: a town, a cell \"x,y\", or a position \"x,y,z\"")(
            "door-test", bpo::value<std::string>()->default_value(""),
            "headless check: a test body at this town goes through the nearest load door and back")(
            "item-test", bpo::value<std::string>()->default_value(""),
            "headless check: a test body at this town takes the nearest item")(
            "spawn-towns", bpo::value<std::string>()->default_value(""),
            "comma-separated towns: new characters start in each in turn instead of at --spawn")(
            "chase-evade", bpo::value<bool>()->implicit_value(true)->default_value(true),
            "an actor that gives up a chase heals and cannot be hurt until it is back; a fleeing one is not limited "
            "(0 to turn off)")(
            "test-console", bpo::value<bool>()->implicit_value(true)->default_value(false),
            "headless tests: test clients may run console lines as their own characters (never on a public server)")(
            "respawn-minute", bpo::value<double>()->default_value(60.0),
            "seconds a minute of the respawn timers lasts (tests: 1 makes a 15-minute respawn take 15 s)")(
            "story-test", bpo::value<std::vector<std::string>>()->default_value({}, "")->multitoken()->composing(),
            "headless check: NAME:LINE runs the console line as character NAME when it first joins (repeat for more)")(
            "database", bpo::value<std::string>()->default_value(""),
            "the SQLite file characters are saved in (default: multiplayer.sqlite3 in the user data folder)")(
            "linger", bpo::value<float>()->default_value(10.f),
            "seconds a disconnected player's body stays in the world before the character is kept for later")(
            "start-class", bpo::value<std::string>()->default_value(""),
            "class of each joining player's character (level 1, stats as the engine calculates them); "
            "empty for the default player record")(
            "skip-chargen", bpo::value<bool>()->implicit_value(true)->default_value(false),
            "new characters start in the spawn town instead of on the prison ship (as with --start-class)")(
            "start-item", bpo::value<std::vector<std::string>>()->default_value({}, "")->multitoken()->composing(),
            "record id of an item each joining player is given (repeat for more); RECORD:COUNT for more of it, "
            "RECORD%PERCENT for it that worn and charged")(
            "container-test", bpo::value<std::string>()->default_value(""),
            "headless check: a test body at this town loots the nearest container")(
            "test-players", bpo::value<int>()->default_value(1),
            "players in the headless load test; each one after the first is a body walking a loop in another town");
        desc.add(server);
    }

    bool parseOptions(int argc, char** argv, OMWServer::ServerEngine& engine, Files::ConfigurationManager& cfgMgr)
    {
        bpo::options_description desc = OpenMW::makeOptionsDescription();
        addServerOptions(desc);
        bpo::variables_map variables;
        Files::parseArgs(argc, argv, variables, desc);
        bpo::notify(variables);

        if (variables.count("help"))
        {
            Debug::getRawStdout() << desc << std::endl;
            return false;
        }
        if (variables.count("version"))
        {
            Debug::getRawStdout() << Version::getOpenmwVersionDescription() << std::endl;
            return false;
        }

        // A server config folder stands alone, so the client's user config isn't read as well
        if (!variables["config"].empty() && !variables["config"].as<Files::MaybeQuotedPathContainer>().empty())
        {
            std::vector<std::string> replace;
            if (!variables["replace"].empty())
                replace = variables["replace"].as<std::vector<std::string>>();
            replace.push_back("config");
            variables.erase("replace");
            variables.emplace("replace", bpo::variable_value(replace, false));
        }

        cfgMgr.processPaths(variables, std::filesystem::current_path());
        cfgMgr.readConfiguration(variables, desc);
        Debug::setupLogging(cfgMgr.getLogPath(), "OpenMW-Server");
        Log(Debug::Info) << Version::getOpenmwVersionDescription() << " (headless server)";
        Settings::Manager::load(cfgMgr);

        const std::string encoding(variables["encoding"].as<std::string>());
        engine.setEncoding(ToUTF8::calculateEncoding(encoding));

        // Before data dirs, which include its vfs folder
        engine.setResourceDir(variables["resources"].as<Files::MaybeQuotedPath>().u8string());

        Files::PathContainer dataDirs(asPathContainer(variables["data"].as<Files::MaybeQuotedPathContainer>()));
        Files::PathContainer::value_type local(
            variables["data-local"].as<Files::MaybeQuotedPathContainer::value_type>().u8string());
        if (!local.empty())
            dataDirs.push_back(std::move(local));
        cfgMgr.filterOutNonExistingPaths(dataDirs);
        engine.setDataDirs(dataDirs);

        for (const std::string& archive : variables["fallback-archive"].as<std::vector<std::string>>())
            engine.addArchive(archive);

        const auto content = variables["content"].as<std::vector<std::string>>();
        if (content.empty())
        {
            Log(Debug::Error) << "No content file given (esm/esp, nor omwgame/omwaddon). Aborting...";
            return false;
        }
        engine.addContentFile("builtin.omwscripts");
        std::set<std::string> contentDedupe{ "builtin.omwscripts" };
        for (const std::string& file : content)
        {
            if (!contentDedupe.insert(file).second)
            {
                Log(Debug::Error) << "Content file specified more than once: " << file << ". Aborting...";
                return false;
            }
            engine.addContentFile(file);
        }
        for (const std::string& file : variables["groundcover"].as<std::vector<std::string>>())
            engine.addGroundcoverFile(file);

        engine.setCell(variables["start"].as<std::string>());
        engine.setWarningsMode(variables["script-warn"].as<int>());
        engine.setRandomSeed(variables["random-seed"].as<unsigned int>());
        Fallback::Map::init(variables["fallback"].as<Fallback::FallbackMap>().mMap);

        OMWServer::ServerOptions options;
        options.mTickRate = variables["tick-rate"].as<double>();
        options.mDurationSeconds = variables["duration"].as<double>();
        options.mWalkRoute = variables["walk"].as<std::string>();
        options.mTestPlayers = variables["test-players"].as<int>();
        options.mPort = variables["port"].as<int>();
        options.mSpawnLocation = variables["spawn"].as<std::string>();
        options.mDoorTest = variables["door-test"].as<std::string>();
        options.mItemTest = variables["item-test"].as<std::string>();
        options.mContainerTest = variables["container-test"].as<std::string>();
        options.mStartItems = variables["start-item"].as<std::vector<std::string>>();
        options.mStartClass = variables["start-class"].as<std::string>();
        options.mSkipChargen = variables["skip-chargen"].as<bool>();
        options.mLingerSeconds = variables["linger"].as<float>();
        options.mDatabase = Files::pathFromUnicodeString(variables["database"].as<std::string>());
        options.mTestConsole = variables["test-console"].as<bool>();
        options.mChaseEvade = variables["chase-evade"].as<bool>();
        options.mRespawnMinuteSeconds = variables["respawn-minute"].as<double>();
        for (const std::string& test : variables["story-test"].as<std::vector<std::string>>())
        {
            const std::size_t colon = test.find(':');
            if (colon != std::string::npos)
                options.mStoryTest.emplace_back(test.substr(0, colon), test.substr(colon + 1));
        }
        {
            std::stringstream towns(variables["spawn-towns"].as<std::string>());
            std::string town;
            while (std::getline(towns, town, ','))
            {
                if (!town.empty())
                    options.mSpawnTowns.push_back(town);
            }
        }
        if (options.mPort < 0 || options.mPort > 65535)
        {
            Log(Debug::Error) << "port must be between 0 and 65535";
            return false;
        }
        options.mTickLog = variables["tick-log"].as<std::string>();
        options.mReportIntervalSeconds = variables["report-interval"].as<double>();
        if (options.mTickRate <= 0)
        {
            Log(Debug::Error) << "tick-rate must be positive";
            return false;
        }
        engine.setOptions(std::move(options));
        return true;
    }

    class OSGLogHandler : public osg::NotifyHandler
    {
        void notify(osg::NotifySeverity severity, const char* msg) override
        {
            std::string message(msg);
            while (!message.empty() && message.back() == '\n')
                message.pop_back();
            if (message.empty())
                return;
            Debug::Level level = Debug::Debug;
            if (severity <= osg::FATAL)
                level = Debug::Error;
            else if (severity <= osg::NOTICE)
                level = Debug::Warning;
            else if (severity == osg::INFO)
                level = Debug::Info;
            Log(level) << message;
        }
    };

#ifdef _WIN32
    // Ctrl+C or Ctrl+Break: finish the tick, tell players, print the summary
    BOOL WINAPI onConsoleControl(DWORD type)
    {
        if (type != CTRL_C_EVENT && type != CTRL_BREAK_EVENT)
            return FALSE;
        OMWServer::ServerEngine::requestStop();
        return TRUE;
    }
#else
    void onSignal(int)
    {
        OMWServer::ServerEngine::requestStop();
    }
#endif

    int runApplication(int argc, char* argv[])
    {
#ifdef _WIN32
        SetConsoleCtrlHandler(onConsoleControl, TRUE);
#else
        std::signal(SIGINT, onSignal);
        std::signal(SIGTERM, onSignal);
#endif
        OMWServer::installCrashTrace();
        Platform::init();
        osg::setNotifyHandler(new OSGLogHandler());
        Files::ConfigurationManager cfgMgr;
        auto engine = std::make_unique<OMWServer::ServerEngine>(cfgMgr);
        if (parseOptions(argc, argv, *engine, cfgMgr))
        {
            if (!Misc::checkRequiredOSGPluginsArePresent())
                return 1;
            // From here on no log write blocks the tick.
            OMWServer::AsyncLog asyncLog;
            engine->run();
        }
        return 0;
    }
}

int main(int argc, char** argv)
{
    // Info unless told otherwise; Verbose, the client default, floods the log
    if (std::getenv("OPENMW_DEBUG_LEVEL") == nullptr)
    {
#ifdef _WIN32
        _putenv_s("OPENMW_DEBUG_LEVEL", "INFO");
#else
        setenv("OPENMW_DEBUG_LEVEL", "INFO", 0);
#endif
    }
    return Debug::wrapApplication(&runApplication, argc, argv, "OpenMW-Server");
}
