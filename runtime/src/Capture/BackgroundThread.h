#pragma once

#include <functional>

namespace Capture {
    // A thread of this DLL that ends with its work. False when Windows gives none.
    bool StartBackgroundThread(std::function<void()> work);
    // Has the game go before the calling thread on a busy processor.
    void YieldToGame();
} // namespace Capture
