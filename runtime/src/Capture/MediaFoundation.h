#pragma once

#include <windows.h>
#include <mfapi.h>

namespace Capture {
    // COM and Media Foundation for a thread, as long as it exists.
    class MediaFoundation {
    public:
        ~MediaFoundation() {
            if (ready_) MFShutdown();
            if (SUCCEEDED(com_)) CoUninitialize();
        }

        bool Ready() const {
            return ready_;
        }

    private:
        // Some editions of Windows come without it. Both are loaded late, which would crash if they weren't there.
        static bool Installed() {
            static const bool installed = LoadLibraryW(L"mfplat.dll") && LoadLibraryW(L"mfreadwrite.dll");
            return installed;
        }

        const HRESULT com_ = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool ready_ = Installed() && SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    };
} // namespace Capture
