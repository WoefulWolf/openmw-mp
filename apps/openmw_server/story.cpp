#include "story.hpp"

#include <array>

#include <components/esm/defs.hpp>
#include <components/esm3/esmreader.hpp>
#include <components/esm3/esmwriter.hpp>
#include <components/loadinglistener/loadinglistener.hpp>

#include "../openmw/mwbase/environment.hpp"
#include "../openmw/mwbase/scriptmanager.hpp"
#include "../openmw/mwbase/world.hpp"
#include "../openmw/mwmechanics/actorutil.hpp"
#include "../openmw/mwworld/esmstore.hpp"

namespace OMWServer
{
    namespace
    {
        // Shared by every story, never one character's
        constexpr std::array<MWWorld::GlobalVariableName, 6> calendar{ MWWorld::Globals::sGameHour,
            MWWorld::Globals::sDaysPassed, MWWorld::Globals::sDay, MWWorld::Globals::sMonth, MWWorld::Globals::sYear,
            MWWorld::Globals::sTimeScale };

        // A nested scope would restore the wrong state
        bool sInScope = false;
    }

    Story::Story(const Compiler::Extensions& extensions, Translation::Storage& translations)
        : mDialogue(extensions, translations)
        , mScripts(*MWBase::Environment::get().getESMStore())
    {
        mGlobals.fill(*MWBase::Environment::get().getESMStore());
    }

    void Story::begin()
    {
        // No chargen on the server, as a vanilla new game with it skipped
        mGlobals[MWWorld::Globals::sCharGenState].setInteger(-1);
        mScripts.addStartup();
    }

    void Story::write(ESM::ESMWriter& writer) const
    {
        Loading::Listener progress;
        mJournal.write(writer, progress);
        mDialogue.write(writer, progress);
        mGlobals.write(writer, progress);
        mScripts.write(writer, progress);
    }

    bool Story::readRecord(ESM::ESMReader& reader, std::uint32_t type)
    {
        switch (type)
        {
            case ESM::REC_JOUR:
            case ESM::REC_QUES:
                mJournal.readRecord(reader, type);
                break;
            case ESM::REC_DIAS:
                mDialogue.readRecord(reader, type);
                break;
            default:
                if (!mGlobals.readRecord(reader, type) && !mScripts.readRecord(reader, type))
                    return false;
        }
        mRead = true;
        return true;
    }

    StoryScope::StoryScope(MWBase::Environment& environment, Story& story, const MWWorld::Ptr& body)
        : mEnvironment(environment)
        , mJournal(environment.getJournal())
        , mDialogue(environment.getDialogueManager())
    {
        if (sInScope)
            throw std::logic_error("one story at a time");
        sInScope = true;
        MWBase::World& world = *mEnvironment.getWorld();
        for (const MWWorld::GlobalVariableName name : calendar)
        {
            if (world.getGlobalVariableType(name) == 'f')
                story.globals()[name].setFloat(world.getGlobalFloat(name));
            else
                story.globals()[name].setInteger(world.getGlobalInt(name));
        }
        world.setGlobalVariablesOverride(&story.globals());
        mEnvironment.getScriptManager()->setGlobalScriptsOverride(&story.scripts());
        mEnvironment.setJournal(story.journal());
        mEnvironment.setDialogueManager(story.dialogue());
        MWMechanics::setPlayerContext(body);
    }

    StoryScope::~StoryScope()
    {
        MWMechanics::setPlayerContext(MWWorld::Ptr());
        mEnvironment.setDialogueManager(*mDialogue);
        mEnvironment.setJournal(*mJournal);
        mEnvironment.getScriptManager()->setGlobalScriptsOverride(nullptr);
        mEnvironment.getWorld()->setGlobalVariablesOverride(nullptr);
        sInScope = false;
    }
}
