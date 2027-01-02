#pragma once

#include <memory>
#include <string>
#include <vector>

namespace Capture {
    // Microphones by the ID Windows gives them, which stays the same when one is taken away and comes back.
    using MicrophoneIds = std::vector<std::string>;
} // namespace Capture

// What the settings show of the microphones. Each works in the background, and only as long as it is asked every frame.
namespace Capture::Microphones {
    struct Device {
        std::string id;
        std::string name;
    };

    // The connected ones by name, looked for every other second. Null before the first look.
    std::shared_ptr<const std::vector<Device>> Connected();
    // How loud these are together right now, up to 1. It falls slowly, as on a meter.
    float Level(const std::shared_ptr<const MicrophoneIds>& microphones);
} // namespace Capture::Microphones
