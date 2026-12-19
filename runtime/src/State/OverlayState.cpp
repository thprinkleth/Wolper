#include "OverlayState.h"

OverlayState overlayState;
OverlayKeybindState overlayKeybinds;

void ResetOverlaySessionState() {
    overlayState.menuOpen.store(false, std::memory_order_release);
    overlayState.menuRebinding.store(false, std::memory_order_release);
}
