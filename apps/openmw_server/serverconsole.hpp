#ifndef OPENMW_SERVER_SERVERCONSOLE_H
#define OPENMW_SERVER_SERVERCONSOLE_H

#include <string>

namespace Compiler
{
    class Extensions;
}

namespace OMWServer
{
    /// Compiles and runs a script line like the console, with no reference. Inside a StoryScope
    /// it acts for that character. Logs and returns false on failure.
    bool runConsoleLine(const Compiler::Extensions& extensions, const std::string& line);
}

#endif
