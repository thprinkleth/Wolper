#include "Sound.h"

#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
// Needs the two before it.
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "src/Capture/SoundStream.h"

namespace {
    using namespace Capture;
    using Microsoft::WRL::ComPtr;

    // In ticks of the system clock.
    constexpr long long kSecond = 10'000'000;
    // How much of the sound tells how late it is.
    constexpr int kComparedSeconds = 8;

    std::int16_t Limited(const int value) {
        return static_cast<std::int16_t>(std::clamp(value, -32768, 32767));
    }

    long long SampleNumber(const long long ticks) {
        // Split, since the product of an uptime in ticks and the rate has no room in 64 bits.
        return ticks / kSecond * SoundRate + ticks % kSecond * SoundRate / kSecond;
    }

    // From one sample's number to another's in a ring with room for `capacity`: tells `each` where an unbroken stretch is,
    // the number it starts with and how long it is, both channels counted.
    void ForEachStretch(long long number, const long long last, const long long capacity, const auto& each) {
        while (number < last) {
            const long long place = number % capacity;
            const long long count = (std::min)(last - number, capacity - place);
            each(place * SoundChannels, number, count * SoundChannels);
            number += count;
        }
    }

    struct Source {
        explicit Source(IMMDevice* device) : stream(device) {}

        SoundStream stream;
        long long next = 0;
    };
    using Sources = std::map<std::wstring, Source>;

    // Empty for no device.
    std::wstring IdOf(IMMDevice* device) {
        PWSTR text = nullptr;
        if (!device || FAILED(device->GetId(&text))) return {};
        std::wstring id(text);
        CoTaskMemFree(text);
        return id;
    }

    void KeepOpen(Sources& sources, IMMDevice* device) {
        const std::wstring id = IdOf(device);
        if (id.empty()) return;
        if (const auto known = sources.find(id); known != sources.end()) {
            if (known->second.stream.Opened()) return;
            sources.erase(known);
        }
        sources.try_emplace(id, device);
    }

    // Devices that a program such as a sound mixer adds to Windows pass their sound on to a real one, where it is heard with
    // everything else. Listening to both would make an echo.
    bool IsReal(IMMDevice* device) {
        ComPtr<IPropertyStore> properties;
        PROPVARIANT value{};
        if (FAILED(device->OpenPropertyStore(STGM_READ, &properties)) || FAILED(properties->GetValue(PKEY_Device_EnumeratorName, &value))) return false;
        const std::wstring_view connectedTo = value.vt == VT_LPWSTR ? value.pwszVal : L"";
        const bool real = !connectedTo.empty() && connectedTo != L"ROOT" && connectedTo != L"SWD";
        PropVariantClear(&value);
        return real;
    }

    // How many samples later a sound brings what another one has. 0 when they have nothing in common.
    long long Delay(const std::vector<std::int16_t>& direct, const std::vector<std::int16_t>& passedOn) {
        // Compared in blocks, less than a millisecond long.
        constexpr std::size_t block = 32;
        constexpr std::size_t longest = SoundRate / 4 / block;
        constexpr double alike = 0.2;
        const auto blocks = [](const std::vector<std::int16_t>& sound) {
            std::vector<float> sums(sound.size() / SoundChannels / block);
            for (std::size_t index = 0; index < sums.size() * block * SoundChannels; ++index)
                sums[index / (block * SoundChannels)] += sound[index];
            return sums;
        };
        const std::vector<float> first = blocks(direct);
        const std::vector<float> second = blocks(passedOn);
        const auto strength = [](const float* from, const std::size_t count) { return std::sqrt(std::inner_product(from, from + count, from, 0.0)); };
        const std::size_t compared = first.size() - longest;
        const double firstStrength = strength(first.data(), compared);
        std::size_t delay = 0;
        double best = alike;
        for (std::size_t shift = 0; firstStrength > 0.0 && shift < longest; ++shift) {
            const float* const shifted = second.data() + shift;
            const double secondStrength = strength(shifted, compared);
            const double fit = secondStrength > 0.0 ? std::inner_product(shifted, shifted + compared, first.data(), 0.0) / (firstStrength * secondStrength) : 0.0;
            if (fit > best) {
                best = fit;
                delay = shift;
            }
        }
        return static_cast<long long>(delay * block);
    }

    bool Audible(const std::int16_t* samples, const long long count) {
        constexpr int noise = 3;
        return samples && std::any_of(samples, samples + count * SoundChannels, [](const int sample) { return sample > noise || sample < -noise; });
    }

    // The devices that together play everything once.
    class Playback {
    public:
        explicit Playback(IMMDeviceEnumerator* devices) : devices_(devices) {}

        // Devices come and go.
        void Look() {
            ComPtr<IMMDeviceCollection> connected;
            UINT count = 0;
            if (SUCCEEDED(devices_->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &connected))) connected->GetCount(&count);
            std::erase_if(real_, [](const auto& source) { return !source.second.stream.Opened(); });
            for (UINT index = 0; index < count; ++index) {
                ComPtr<IMMDevice> device;
                if (SUCCEEDED(connected->Item(index, &device)) && IsReal(device.Get())) KeepOpen(real_, device.Get());
            }

            ComPtr<IMMDevice> usual;
            if (SUCCEEDED(devices_->GetDefaultAudioEndpoint(eRender, eConsole, &usual)) && IsReal(usual.Get())) usual.Reset();
            std::erase_if(usual_, [id = IdOf(usual.Get())](const auto& source) { return source.first != id; });
            KeepOpen(usual_, usual.Get());
        }

        // Adds everything to `played`. What the usual device plays and a real one repeats goes to `direct`.
        void Fetch(auto& played, auto& direct) {
            for (auto& [id, source] : real_) {
                source.stream.Fetch([&](const std::int16_t* samples, const long long count, const long long time) {
                    if (Audible(samples, count)) unrepeated_ = 0;
                    played.Add(source.next, samples, count, time);
                });
            }
            for (auto& [id, source] : usual_) {
                source.stream.Fetch([&](const std::int16_t* samples, const long long count, const long long time) {
                    constexpr long long longest = 4 * SoundRate;
                    if (Audible(samples, count)) unrepeated_ += count;
                    (real_.empty() || unrepeated_ > longest ? played : direct).Add(source.next, samples, count, time);
                });
            }
        }

    private:
        IMMDeviceEnumerator* const devices_;
        Sources real_;
        // At most one: the usual device when it isn't real.
        Sources usual_;
        // How much the usual device has played since a real one was last heard.
        long long unrepeated_ = 0;
    };

    // What the game plays and what all other programs play, each alone. A thread of its own hands it over, since Windows
    // keeps too little of it for one that does anything else.
    class ProgramsApart {
    public:
        ProgramsApart(SoundStream::Take game, SoundStream::Take others) : game_(std::move(game)), others_(std::move(others)), thread_([this](const std::stop_token& stop) { Listen(stop); }) {}

        // False once Windows doesn't tell them apart.
        bool Working() const {
            return working_;
        }

    private:
        void Listen(const std::stop_token& stop) {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
            const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            const std::unique_ptr<void, decltype(&CloseHandle)> arrived(CreateEventW(nullptr, FALSE, FALSE, nullptr), &CloseHandle);
            while (!stop.stop_requested()) {
                SoundStream game(SoundStream::Programs::ThisOne, arrived.get());
                SoundStream others(SoundStream::Programs::AllOthers, arrived.get());
                if (!game.Opened() || !others.Opened()) break;
                while (!stop.stop_requested() && game.Opened() && others.Opened()) {
                    constexpr DWORD longestMs = 100;
                    WaitForSingleObject(arrived.get(), longestMs);
                    game.Fetch(game_);
                    others.Fetch(others_);
                }
            }
            working_ = false;
            if (SUCCEEDED(com)) CoUninitialize();
        }

        const SoundStream::Take game_;
        const SoundStream::Take others_;
        std::atomic_bool working_ = true;
        std::jthread thread_;
    };
} // namespace

namespace Capture {
    void ChangeVolume(std::vector<std::int16_t>& samples, const float gain) {
        if (gain == 1.0f) return;
        for (std::int16_t& sample : samples)
            sample = Limited(static_cast<int>(std::lround(static_cast<float>(sample) * gain)));
    }

    std::vector<std::int16_t> Mix(const SoundParts& sound) {
        std::vector<std::int16_t> mixed = sound[SoundSource::Game];
        for (const std::size_t source : {SoundSource::OtherPrograms, SoundSource::Microphone})
            for (std::size_t index = 0; index < (std::min)(mixed.size(), sound[source].size()); ++index)
                mixed[index] = Limited(mixed[index] + sound[source][index]);
        return mixed;
    }

    Sound::Sound(const int seconds, std::shared_ptr<const MicrophoneIds> microphones) : microphones_(std::move(microphones)), played_(seconds), others_(seconds), direct_(kComparedSeconds + 2), spoken_(seconds), thread_([this](const std::stop_token& stop) { Listen(stop); }) {}

    SoundParts Sound::Between(const long long from, const long long to) const {
        return Between(from, to, Late(to));
    }

    SoundParts Sound::Between(const long long from, const long long to, const long long late) const {
        auto spoken = microphones_->empty() ? std::vector<std::int16_t>() : spoken_.Between(from, to);
        if (apart_) return {played_.Between(from, to), others_.Between(from, to), std::move(spoken)};
        // What a sound mixer passes on comes late, and would trail the picture.
        return {played_.Between(from + late, to + late), {}, std::move(spoken)};
    }

    long long Sound::Late(const long long to) const {
        if (apart_) return 0;
        const long long from = to - kComparedSeconds * kSecond;
        return Delay(direct_.Between(from, to), played_.Between(from, to)) * kSecond / SoundRate;
    }

    void Sound::Listen(const std::stop_token& stop) {
        // Windows keeps a second of what it listens to, so the game goes first.
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ComPtr<IMMDeviceEnumerator> devices;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices)))) {
            constexpr ULONGLONG lookEveryMs = 2000;
            constexpr ULONGLONG compareEveryMs = 15'000;
            constexpr DWORD fetchEveryMs = 100;
            const auto into = [](Track& track) { return [&track, next = 0ll](const std::int16_t* samples, const long long count, const long long time) mutable { track.Add(next, samples, count, time); }; };
            std::optional<ProgramsApart> programs(std::in_place, into(played_), into(others_));
            Playback playback(devices.Get());
            Sources microphones;
            ULONGLONG lookAt = 0;
            ULONGLONG compareAt = GetTickCount64() + compareEveryMs;
            long long passedOnAfter = 0;
            while (!stop.stop_requested()) {
                const ULONGLONG now = GetTickCount64();
                // Some sound mixers pass everything on as a program of their own. The other programs then have the game's
                // sound in them, a little later, and only the real devices play everything once. Two sounds can be alike by
                // accident, but not twice with the same delay.
                if (programs && now >= compareAt) {
                    compareAt = now + compareEveryMs;
                    constexpr long long same = SoundRate / 500;
                    const long long to = played_.End();
                    const long long from = to - kComparedSeconds * kSecond;
                    const long long after = Delay(played_.Between(from, to), others_.Between(from, to));
                    const long long before = std::exchange(passedOnAfter, after);
                    if (before && after && std::abs(after - before) <= same) programs.reset();
                }
                if (programs && !programs->Working()) programs.reset();
                apart_ = programs.has_value();
                if (now >= lookAt) {
                    lookAt = now + lookEveryMs;
                    if (!programs) playback.Look();
                    for (const std::string& id : *microphones_)
                        KeepOpen(microphones, SoundDeviceWith(devices.Get(), id).Get());
                }
                Sleep(fetchEveryMs);
                if (!programs) playback.Fetch(played_, direct_);
                for (auto& [id, source] : microphones)
                    source.stream.Fetch([&](const std::int16_t* samples, const long long count, const long long time) { spoken_.Add(source.next, samples, count, time); });
            }
        }
        devices.Reset();
        if (SUCCEEDED(com)) CoUninitialize();
    }

    Sound::Track::Track(const int seconds) : capacity_(static_cast<long long>(seconds) * SoundRate) {}

    void Sound::Track::Add(long long& next, const std::int16_t* samples, long long count, const long long time) {
        // Packets follow on each other; their times shake a little. Only a real gap moves what comes after it, and what would
        // overlap is left out.
        constexpr long long largestShake = SoundRate / 50;
        const std::lock_guard lock(mutex_);
        history_.resize(static_cast<std::size_t>(capacity_) * SoundChannels);
        const long long ahead = SampleNumber(time) - next;
        if (ahead > largestShake) next += ahead;
        if (ahead < -largestShake) {
            const long long overlap = (std::min)(-ahead, count);
            if (samples) samples += overlap * SoundChannels;
            count -= overlap;
        }

        const long long first = next;
        next += count;
        ForEachStretch((std::max)(end_, next - capacity_), next, capacity_, [&](const long long place, long long, const long long length) { std::fill_n(history_.begin() + place, length, std::int16_t{0}); });
        end_ = (std::max)(end_, next);
        if (!samples) return;
        ForEachStretch((std::max)(first, end_ - capacity_), next, capacity_, [&](const long long place, const long long number, const long long length) {
            const std::int16_t* const added = samples + (number - first) * SoundChannels;
            std::transform(added, added + length, history_.begin() + place, history_.begin() + place, [](const int one, const int other) { return Limited(one + other); });
        });
    }

    std::vector<std::int16_t> Sound::Track::Between(const long long from, const long long to) const {
        const long long first = SampleNumber(from);
        const long long last = SampleNumber(to);
        std::vector<std::int16_t> heard(static_cast<std::size_t>(last - first) * SoundChannels);
        const std::lock_guard lock(mutex_);
        ForEachStretch((std::max)({first, end_ - capacity_, 0ll}), (std::min)(last, end_), capacity_, [&](const long long place, const long long number, const long long length) { std::copy_n(history_.begin() + place, length, heard.begin() + (number - first) * SoundChannels); });
        return heard;
    }

    long long Sound::Track::End() const {
        const std::lock_guard lock(mutex_);
        return end_ / SoundRate * kSecond + end_ % SoundRate * kSecond / SoundRate;
    }
} // namespace Capture
