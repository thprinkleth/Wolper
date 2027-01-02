#pragma once

#include <windows.h>
#include <audioclient.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "src/Capture/Sound.h"

namespace Capture {
    // Null when it isn't connected.
    Microsoft::WRL::ComPtr<IMMDevice> SoundDeviceWith(IMMDeviceEnumerator* devices, const std::string& id);

    // What a playback device or programs play, or what a microphone hears. Belongs to one thread, which has started COM.
    class SoundStream {
    public:
        enum class Programs {
            ThisOne,
            AllOthers,
        };

        // Nothing for a null device.
        explicit SoundStream(IMMDevice* device);
        // What they play on any device, which Windows tells since Windows 10 2004. Sets `arrived` when there is more.
        SoundStream(Programs programs, HANDLE arrived);
        ~SoundStream();
        SoundStream(const SoundStream&) = delete;
        SoundStream& operator=(const SoundStream&) = delete;

        // False once its device is gone.
        bool Opened() const;

        // The samples, left and right in turn, null for silence; how many of each; and when the first was heard, in ticks of
        // the system clock.
        using Take = std::function<void(const std::int16_t* samples, long long count, long long time)>;
        // Gives all that came since. Windows keeps a second of a device's, but only a hundredth of what programs play.
        void Fetch(const Take& take);

    private:
        bool Open(IMMDevice* device);
        bool Start(DWORD flags, HANDLE arrived = nullptr);
        void Close();
        float Gain() const;

        Microsoft::WRL::ComPtr<IAudioClient> client_;
        Microsoft::WRL::ComPtr<IAudioCaptureClient> packets_;
        // Only of a playback device that Windows turns down itself.
        Microsoft::WRL::ComPtr<IAudioEndpointVolume> volume_;
        std::vector<std::int16_t> stereo_;
    };
} // namespace Capture
