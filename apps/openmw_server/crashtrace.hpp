#ifndef OPENMW_SERVER_CRASHTRACE_H
#define OPENMW_SERVER_CRASHTRACE_H

namespace OMWServer
{
    /// Prints a symbolized stack to stderr on a fault, before the crash dump. No-op where unsupported.
    void installCrashTrace();
}

#endif
