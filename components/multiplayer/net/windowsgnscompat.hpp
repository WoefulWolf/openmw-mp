#ifndef OPENMW_COMPONENTS_MULTIPLAYER_NET_WINDOWS_GNS_COMPAT_H
#define OPENMW_COMPONENTS_MULTIPLAYER_NET_WINDOWS_GNS_COMPAT_H

// Force-included into GameNetworkingSockets on MSVC: lean Windows headers drop the timer API
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <timeapi.h>

#endif
