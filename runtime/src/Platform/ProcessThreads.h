#pragma once

#include <vector>
#include <windows.h>

namespace ProcessThreads {
    // Opens every thread of this process with `access`; the caller closes the
    // handles. Threads that cannot be opened are left out.
    std::vector<HANDLE> Open(DWORD access);
} // namespace ProcessThreads
