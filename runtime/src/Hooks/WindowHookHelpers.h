#pragma once

#include <windows.h>

namespace WindowHookHelpers {
    // Installs and maintains the shared WndProc hook.
    bool TryHookWndProc();

    // True for the hook's own chain probe, which must not reach the game.
    bool ConsumeChainProbe(UINT message);
} // namespace WindowHookHelpers
