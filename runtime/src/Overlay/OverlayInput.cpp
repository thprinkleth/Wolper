#include "OverlayInput.h"

#include <array>

#include "src/Input/InputBinding.h"
#include "src/State/OverlayState.h"

namespace {
    std::array<bool, InputBinding::BindingCount> g_previousDown{};

    bool IsBound(const int key) {
        return InputBinding::IsValidCode(key) && key != InputBinding::Unbound;
    }

    bool IsDown(const int key) {
        return IsBound(key) && InputBinding::IsDown(key);
    }

    bool IsJustPressed(const int key) {
        if (!IsBound(key)) return false;
        const bool down = IsDown(key);
        const bool pressed = down && !g_previousDown[InputBinding::Index(key)];
        g_previousDown[InputBinding::Index(key)] = down;
        return pressed;
    }
} // namespace

void ResetFeatureKeybindState() {
    g_previousDown.fill(false);
}

void HandleFeatureKeybinds(const bool handleMenuToggle) {
    if (!handleMenuToggle || !InputBinding::IsGamepadCode(overlayKeybinds.menuToggle)) {
        return;
    }

    const bool menuToggle = IsJustPressed(overlayKeybinds.menuToggle);
    const bool suppress = overlayState.menuRebinding.load(std::memory_order_acquire) && overlayState.menuOpen.load(std::memory_order_acquire);
    if (menuToggle && !suppress) {
        const bool open = overlayState.menuOpen.load(std::memory_order_acquire);
        overlayState.menuOpen.store(!open, std::memory_order_release);
    }
}
