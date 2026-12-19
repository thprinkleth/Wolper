#pragma once

#include <cstdint>

// DualShock 4 and DualSense controllers read over HID. The game reads them
// natively, so they need no XInput driver and XInput never sees them.
namespace PlayStationGamepad {
    struct State {
        bool connected = false;
        // Bits are InputBinding::GamepadButton offsets from GamepadFirst.
        std::uint32_t buttons = 0;
    };

    // Starts the background reader on the first call in the process.
    State Read();
} // namespace PlayStationGamepad
