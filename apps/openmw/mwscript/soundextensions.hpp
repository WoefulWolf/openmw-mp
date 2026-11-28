#ifndef GAME_SCRIPT_SOUNDEXTENSIONS_H
#define GAME_SCRIPT_SOUNDEXTENSIONS_H

namespace Compiler
{
    class Extensions;
}

namespace Interpreter
{
    class Interpreter;
}

#include <functional>
#include <string_view>

#include "../mwworld/ptr.hpp"

namespace MWScript
{
    namespace Sound
    {
        // Script-extensions related to sound
        void installOpcodes(Interpreter::Interpreter& interpreter);

        /// Multiplayer: replaces Say (voice file and subtitle); true if it took it over
        void setSayHook(std::function<bool(const MWWorld::Ptr& actor, std::string_view file, std::string_view text)> hook);
    }
}

#endif
