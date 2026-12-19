#pragma once

#include <windows.h>

namespace MessagePumpHook {
    // Limits how often the host message pump retrieves legacy mouse moves. At
    // high mouse polling rates each drain otherwise keeps finding new moves, and
    // each one costs hit-test, set-cursor, and queueing work under the win32k
    // lock. Keyboard, button, raw, posted, and sent messages are never deferred.
    // Only the overlay-runtime owner installs it.
    bool Install();
} // namespace MessagePumpHook
