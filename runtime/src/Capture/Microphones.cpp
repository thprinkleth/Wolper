#include "Microphones.h"

#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
// Needs the two before it.
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <list>
#include <string_view>
#include <utility>

#include "src/Capture/BackgroundThread.h"
#include "src/Capture/SoundStream.h"

namespace {
    using namespace Capture;
    using namespace Capture::Microphones;
    using Microsoft::WRL::ComPtr;

    std::atomic<std::shared_ptr<const std::vector<Device>>> g_connected;
    std::atomic_bool g_looking{false};

    std::atomic<std::shared_ptr<const MicrophoneIds>> g_chosen;
    std::atomic<ULONGLONG> g_askedAt{0};
    std::atomic<float> g_level{0.0f};
    std::atomic_bool g_listening{false};

    std::string Utf8(const wchar_t* text) {
        const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
        std::string converted(static_cast<std::size_t>((std::max)(size, 1)), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text, -1, converted.data(), size, nullptr, nullptr);
        converted.pop_back();
        return converted;
    }

    std::string Property(IPropertyStore* properties, const PROPERTYKEY& key) {
        PROPVARIANT value{};
        std::string text;
        if (SUCCEEDED(properties->GetValue(key, &value)) && value.vt == VT_LPWSTR) text = Utf8(value.pwszVal);
        PropVariantClear(&value);
        return text;
    }

    // "Microphone (Realtek Audio)", but not "Sonar - Microphone (Sonar Virtual Audio Device)", whose bracket says nothing
    // new.
    std::string NameOf(IPropertyStore* properties) {
        const std::string name = Property(properties, PKEY_Device_DeviceDesc);
        const std::string maker = Property(properties, PKEY_DeviceInterface_FriendlyName);
        if (maker.empty() || maker.starts_with(std::string_view(name).substr(0, name.find(' ')))) return name;
        return name + " (" + maker + ")";
    }

    ComPtr<IMMDeviceEnumerator> AllDevices() {
        ComPtr<IMMDeviceEnumerator> devices;
        CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices));
        return devices;
    }

    std::vector<Device> Look() {
        std::vector<Device> found;
        const auto devices = AllDevices();
        ComPtr<IMMDeviceCollection> connected;
        UINT count = 0;
        if (!devices || FAILED(devices->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &connected)) || FAILED(connected->GetCount(&count))) return found;
        for (UINT index = 0; index < count; ++index) {
            ComPtr<IMMDevice> device;
            ComPtr<IPropertyStore> properties;
            PWSTR id = nullptr;
            if (FAILED(connected->Item(index, &device)) || FAILED(device->OpenPropertyStore(STGM_READ, &properties)) || FAILED(device->GetId(&id))) continue;
            found.push_back({Utf8(id), NameOf(properties.Get())});
            CoTaskMemFree(id);
        }
        std::ranges::sort(found, {}, &Device::name);
        return found;
    }

    void Listen() {
        // Much longer than a frame takes.
        constexpr ULONGLONG forgottenMs = 500;
        constexpr DWORD everyMs = 30;
        constexpr float fall = 0.85f;
        const auto devices = AllDevices();
        std::shared_ptr<const MicrophoneIds> chosen;
        std::list<SoundStream> streams;
        float level = 0.0f;
        while (devices && GetTickCount64() - g_askedAt < forgottenMs) {
            if (auto wanted = g_chosen.load(); wanted != chosen) {
                chosen = std::move(wanted);
                streams.clear();
                for (const std::string& id : *chosen)
                    streams.emplace_back(SoundDeviceWith(devices.Get(), id).Get());
            }
            Sleep(everyMs);
            float together = 0.0f;
            for (SoundStream& stream : streams) {
                int loudest = 0;
                stream.Fetch([&](const std::int16_t* samples, const long long count, long long) {
                    for (long long index = 0; samples && index < count * SoundChannels; ++index)
                        loudest = (std::max)(loudest, std::abs(static_cast<int>(samples[index])));
                });
                together += static_cast<float>(loudest) / 32768.0f;
            }
            level = (std::max)((std::min)(together, 1.0f), level * fall);
            g_level = level;
        }
        g_level = 0.0f;
    }

    // Runs work that needs COM on a thread of its own, unless it still does.
    void StartOnce(std::atomic_bool& running, void (*const work)()) {
        if (running.exchange(true)) return;
        const bool started = StartBackgroundThread([&running, work] {
            const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            work();
            if (SUCCEEDED(com)) CoUninitialize();
            running = false;
        });
        if (!started) running = false;
    }
} // namespace

namespace Capture::Microphones {
    std::shared_ptr<const std::vector<Device>> Connected() {
        constexpr ULONGLONG every = 2000;
        static ULONGLONG lookAt = 0;
        if (const ULONGLONG now = GetTickCount64(); now >= lookAt) {
            lookAt = now + every;
            StartOnce(g_looking, [] { g_connected = std::make_shared<const std::vector<Device>>(Look()); });
        }
        return g_connected;
    }

    float Level(const std::shared_ptr<const MicrophoneIds>& microphones) {
        if (microphones->empty()) return 0.0f;
        g_askedAt = GetTickCount64();
        g_chosen = microphones;
        StartOnce(g_listening, Listen);
        return g_level;
    }
} // namespace Capture::Microphones
