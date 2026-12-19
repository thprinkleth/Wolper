#pragma once

#include <windows.h>

namespace CursorClipHook {
    // Overrides host clipping for gameplay confinement and overlay interaction.
    // Only the overlay-runtime owner installs it.
    bool Install();
    // Releases the host's cursor clip while the overlay cursor is shown and
    // reapplies the host's latest requested clip once it is hidden again.
    void SetOverlayCursorActive(bool active);
    // Called on the game thread after checking native character/UI input state.
    // Maintains the client-area boundary even when the host releases its clip.
    void SetGameplayCursorActive(bool active);
    void HandleWindowMessage(UINT message, WPARAM wParam);
} // namespace CursorClipHook
