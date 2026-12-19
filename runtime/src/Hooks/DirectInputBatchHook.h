#pragma once

#include <windows.h>

namespace DirectInputBatchHook {
    // Serves the host's buffered DirectInput reads from batches. The host's
    // mouse loop reads one record at a time and polls after each, so at high
    // polling rates every frame makes dozens of locked DirectInput calls. A
    // batch is fetched only when the host asks for a record and none is
    // pending, and records are handed out unchanged and in order, so input is
    // never delayed, merged, or dropped. Only the overlay-runtime owner
    // installs it.
    bool Install();
} // namespace DirectInputBatchHook
