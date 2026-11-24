#ifndef OPENMW_SERVER_STORY_H
#define OPENMW_SERVER_STORY_H

#include <cstdint>

#include "../openmw/mwdialogue/dialoguemanagerimp.hpp"
#include "../openmw/mwdialogue/journalimp.hpp"
#include "../openmw/mwscript/globalscripts.hpp"
#include "../openmw/mwworld/globals.hpp"
#include "../openmw/mwworld/ptr.hpp"

namespace MWBase
{
    class Environment;
}

namespace ESM
{
    class ESMReader;
    class ESMWriter;
}

namespace OMWServer
{
    /// One character's journal, dialogue, globals and global scripts, using the engine's own classes.
    /// The calendar stays the world's.
    class Story
    {
    public:
        /// Read a saved story into it, or begin()
        Story(const Compiler::Extensions& extensions, Translation::Storage& translations);

        /// Runs the startup scripts for a new character
        void begin();

        bool wasRead() const { return mRead; }

        void write(ESM::ESMWriter& writer) const;

        /// False if the record isn't a story record
        bool readRecord(ESM::ESMReader& reader, std::uint32_t type);

        MWDialogue::Journal& journal() { return mJournal; }
        MWDialogue::DialogueManager& dialogue() { return mDialogue; }
        MWWorld::Globals& globals() { return mGlobals; }
        MWScript::GlobalScripts& scripts() { return mScripts; }

    private:
        MWDialogue::Journal mJournal;
        MWDialogue::DialogueManager mDialogue;
        MWWorld::Globals mGlobals;
        MWScript::GlobalScripts mScripts;
        bool mRead = false;
    };

    /// While alive, scripts and dialogue act for this character
    class StoryScope
    {
    public:
        StoryScope(MWBase::Environment& environment, Story& story, const MWWorld::Ptr& body);
        ~StoryScope();

        StoryScope(const StoryScope&) = delete;
        StoryScope& operator=(const StoryScope&) = delete;

    private:
        MWBase::Environment& mEnvironment;
        MWBase::Journal* mJournal;
        MWBase::DialogueManager* mDialogue;
    };
}

#endif
