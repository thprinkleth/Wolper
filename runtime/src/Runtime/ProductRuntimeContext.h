#pragma once

#include <cstdint>

#include <windows.h>

struct ProductFrameUpdate;

namespace ProductRuntimeContext {
    struct Update {
        bool inGame = false;
        bool inDraft = false;
        bool matchStarted = false;
        bool menuOpen = false;
        bool menuClosed = false;
        bool matchEnded = false;
        bool sessionEnded = false;
        bool foreground = false;
    };

    bool IsReady();
    // Refreshes this module's game state for the host's frame, once per frame.
    bool BeginUpdate(const ProductFrameUpdate& frame, Update* result);
    bool ConsumeMenuClosed();
} // namespace ProductRuntimeContext
