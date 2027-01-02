#pragma once

#include "src/Platform/VideoEncoder.h"

// Times of pictures and sound, in ticks of the system clock.
namespace Capture {
    using VideoEncoder::TicksPerSecond;

    long long Now();
    // When the last picture before that time was due. At a steady rate they are all the same distance apart.
    long long PictureTime(long long time, int framesPerSecond);
} // namespace Capture
