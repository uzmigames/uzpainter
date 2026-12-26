#pragma once

/// Xlib — Linux
///
/// Xlib's macros named as common words break the engine's enums (`RHIFormat::None`), so every file
/// that needs its types includes this header, before `volk.h`.

#include <X11/Xlib.h>
#include <X11/XKBlib.h>
#include <X11/Xutil.h>

#undef Always
#undef Bool
#undef False
#undef None
#undef Status
#undef Success
#undef True
