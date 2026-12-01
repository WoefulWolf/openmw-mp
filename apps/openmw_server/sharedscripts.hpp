#ifndef OPENMW_SERVER_SHAREDSCRIPTS_H
#define OPENMW_SERVER_SHAREDSCRIPTS_H

namespace Interpreter
{
    struct Program;
}

namespace OMWServer
{
    /// Whether a local script runs the same for every character: it uses only its object, its own locals, the
    /// calendar and the world around it (sounds, animation, turning, distance to the player), never a story's
    /// globals, journal, phase, messages or other objects. Such a script runs once for all characters in view.
    bool runsOnceForAll(const Interpreter::Program& program);
}

#endif
