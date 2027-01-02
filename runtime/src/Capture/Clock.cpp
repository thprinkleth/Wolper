#include "Clock.h"

#include <windows.h>

namespace Capture {
    long long Now() {
        static const long long frequency = [] {
            LARGE_INTEGER value{};
            QueryPerformanceFrequency(&value);
            return value.QuadPart;
        }();
        LARGE_INTEGER count{};
        QueryPerformanceCounter(&count);
        return count.QuadPart / frequency * TicksPerSecond + count.QuadPart % frequency * TicksPerSecond / frequency;
    }

    long long PictureTime(const long long time, const int framesPerSecond) {
        const long long number = time / TicksPerSecond * framesPerSecond + time % TicksPerSecond * framesPerSecond / TicksPerSecond;
        return number / framesPerSecond * TicksPerSecond + number % framesPerSecond * TicksPerSecond / framesPerSecond;
    }
} // namespace Capture
