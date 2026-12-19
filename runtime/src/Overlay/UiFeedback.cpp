#include "UiFeedback.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

#ifdef _WIN32
#include <mmsystem.h>
#else
#include <emscripten/emscripten.h>
#endif

#include "ext/imgui/imgui.h"
#include "ext/imgui/imgui_internal.h"
#include "src/Platform/Ticks.h"

namespace {
    constexpr std::uint32_t kSampleRate = 22050;
    constexpr float kPi = 3.14159265358979323846f;
    constexpr std::size_t kMaximumSamples = 1985;
    using WaveBuffer = std::array<unsigned char, 44 + kMaximumSamples * sizeof(std::int16_t)>;

#ifdef _WIN32
    constexpr wchar_t kEnabledProperty[] = L"Wolper.UiFeedback.Enabled";
    constexpr wchar_t kVolumeProperty[] = L"Wolper.UiFeedback.Volume";
    constexpr wchar_t kPitchProperty[] = L"Wolper.UiFeedback.Pitch";
    constexpr wchar_t kHandledFrameProperty[] = L"Wolper.UiFeedback.HandledFrame";

    HWND HostWindow() {
        if (!ImGui::GetCurrentContext()) return nullptr;
        ImGuiViewport* viewport = ImGui::GetMainViewport();
        if (!viewport) return nullptr;
        void* handle = viewport->PlatformHandleRaw ? viewport->PlatformHandleRaw : viewport->PlatformHandle;
        return static_cast<HWND>(handle);
    }
#endif

    void Write16(unsigned char* output, const std::size_t offset, const std::uint16_t value) {
        output[offset] = static_cast<unsigned char>(value & 0xFFu);
        output[offset + 1] = static_cast<unsigned char>((value >> 8u) & 0xFFu);
    }

    void Write32(unsigned char* output, const std::size_t offset, const std::uint32_t value) {
        output[offset] = static_cast<unsigned char>(value & 0xFFu);
        output[offset + 1] = static_cast<unsigned char>((value >> 8u) & 0xFFu);
        output[offset + 2] = static_cast<unsigned char>((value >> 16u) & 0xFFu);
        output[offset + 3] = static_cast<unsigned char>((value >> 24u) & 0xFFu);
    }

    void BuildTone(WaveBuffer& wave, const std::size_t sampleCount, const float startFrequency, const float endFrequency, const float gain, const float pitch) {
        unsigned char* bytes = wave.data();
        bytes[0] = 'R';
        bytes[1] = 'I';
        bytes[2] = 'F';
        bytes[3] = 'F';
        Write32(bytes, 4, static_cast<std::uint32_t>(36 + sampleCount * sizeof(std::int16_t)));
        bytes[8] = 'W';
        bytes[9] = 'A';
        bytes[10] = 'V';
        bytes[11] = 'E';
        bytes[12] = 'f';
        bytes[13] = 'm';
        bytes[14] = 't';
        bytes[15] = ' ';
        Write32(bytes, 16, 16);
        Write16(bytes, 20, 1);
        Write16(bytes, 22, 1);
        Write32(bytes, 24, kSampleRate);
        Write32(bytes, 28, kSampleRate * sizeof(std::int16_t));
        Write16(bytes, 32, sizeof(std::int16_t));
        Write16(bytes, 34, 16);
        bytes[36] = 'd';
        bytes[37] = 'a';
        bytes[38] = 't';
        bytes[39] = 'a';
        Write32(bytes, 40, static_cast<std::uint32_t>(sampleCount * sizeof(std::int16_t)));

        float phase = 0.0f;
        for (std::size_t i = 0; i < sampleCount; ++i) {
            const float progress = static_cast<float>(i) / static_cast<float>(sampleCount - 1);
            const float frequency = (startFrequency + (endFrequency - startFrequency) * progress) * pitch;
            phase += 2.0f * kPi * frequency / static_cast<float>(kSampleRate);
            const float attack = std::min(1.0f, progress * 18.0f);
            const float release = (1.0f - progress) * (1.0f - progress);
            const float sample = (std::sin(phase) + std::sin(phase * 2.0f) * 0.12f) * attack * release * gain;
            const auto pcm = static_cast<std::int16_t>(std::clamp(sample, -1.0f, 1.0f) * 32767.0f);
            Write16(bytes, 44 + i * sizeof(std::int16_t), static_cast<std::uint16_t>(pcm));
        }
    }

    struct ToneSpec {
        std::size_t samples;
        float startFrequency;
        float endFrequency;
        float gain;
    };

    ToneSpec ToneFor(const UiFeedback::Sound sound) {
        switch (sound) {
            case UiFeedback::Sound::ToggleOn:
                return {1654, 260.0f, 480.0f, 0.100f};
            case UiFeedback::Sound::ToggleOff:
                return {1654, 440.0f, 230.0f, 0.090f};
            case UiFeedback::Sound::Slider:
                return {441, 520.0f, 390.0f, 0.045f};
            case UiFeedback::Sound::Confirm:
                return {1985, 300.0f, 520.0f, 0.090f};
            case UiFeedback::Sound::Click:
            default:
                return {1103, 320.0f, 220.0f, 0.090f};
        }
    }

    const unsigned char* SoundData(const UiFeedback::Sound sound, const float volume, const float pitch) {
        // Rotates buffers because PlaySound reads SND_MEMORY asynchronously.
        static std::array<WaveBuffer, 3> buffers{};
        static std::size_t nextBuffer = 0;
        WaveBuffer& buffer = buffers[nextBuffer];
        nextBuffer = (nextBuffer + 1) % buffers.size();

        const ToneSpec tone = ToneFor(sound);
        BuildTone(buffer, tone.samples, tone.startFrequency, tone.endFrequency, tone.gain * volume, pitch);
        return buffer.data();
    }

#ifdef _WIN32
    float ReadScalarProperty(const wchar_t* name, const float fallback, const float minimum, const float maximum) {
        const HWND hostWindow = HostWindow();
        if (!hostWindow) return fallback;
        const UINT_PTR stored = reinterpret_cast<UINT_PTR>(GetPropW(hostWindow, name));
        if (stored == 0) return fallback;
        return std::clamp(static_cast<float>(stored - 1u) / 1000.0f, minimum, maximum);
    }

    void WriteScalarProperty(const HWND hostWindow, const wchar_t* name, const float value) {
        const auto encoded = static_cast<UINT_PTR>(std::lround(value * 1000.0f)) + 1u;
        SetPropW(hostWindow, name, reinterpret_cast<HANDLE>(encoded));
    }

    bool IsEnabled() {
        const HWND hostWindow = HostWindow();
        if (!hostWindow) return true;
        const UINT_PTR stored = reinterpret_cast<UINT_PTR>(GetPropW(hostWindow, kEnabledProperty));
        return stored != 1;
    }

    void MarkHandled() {
        const HWND hostWindow = HostWindow();
        if (!hostWindow || !ImGui::GetCurrentContext()) return;
        const UINT_PTR frame = static_cast<UINT_PTR>(ImGui::GetFrameCount()) + 1u;
        SetPropW(hostWindow, kHandledFrameProperty, reinterpret_cast<HANDLE>(frame));
    }

    bool WasHandledThisFrame() {
        const HWND hostWindow = HostWindow();
        if (!hostWindow || !ImGui::GetCurrentContext()) return false;
        const UINT_PTR handledFrame = reinterpret_cast<UINT_PTR>(GetPropW(hostWindow, kHandledFrameProperty));
        return handledFrame == static_cast<UINT_PTR>(ImGui::GetFrameCount()) + 1u;
    }

    void Store(const bool enabled, const float volume, const float pitch) {
        const HWND hostWindow = HostWindow();
        if (!hostWindow) return;
        SetPropW(hostWindow, kEnabledProperty, reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(enabled ? 2u : 1u)));
        WriteScalarProperty(hostWindow, kVolumeProperty, volume);
        WriteScalarProperty(hostWindow, kPitchProperty, pitch);
        RemovePropW(hostWindow, kHandledFrameProperty);
    }

    float StoredVolume() {
        return ReadScalarProperty(kVolumeProperty, 0.35f, 0.0f, 1.0f);
    }

    float StoredPitch() {
        return ReadScalarProperty(kPitchProperty, 1.0f, 0.6f, 1.4f);
    }

    void PlayWave(const unsigned char* wave) {
        PlaySoundA(reinterpret_cast<LPCSTR>(wave), nullptr, SND_ASYNC | SND_MEMORY | SND_NODEFAULT);
    }
#else
    // One module owns the page, so plain variables stand in for the window properties modules share in game.
    bool g_enabled = true;
    float g_volume = 0.35f;
    float g_pitch = 1.0f;
    int g_handledFrame = -1;

    bool IsEnabled() {
        return g_enabled;
    }

    void MarkHandled() {
        if (ImGui::GetCurrentContext()) g_handledFrame = ImGui::GetFrameCount();
    }

    bool WasHandledThisFrame() {
        return ImGui::GetCurrentContext() && g_handledFrame == ImGui::GetFrameCount();
    }

    void Store(const bool enabled, const float volume, const float pitch) {
        g_enabled = enabled;
        g_volume = volume;
        g_pitch = pitch;
        g_handledFrame = -1;
    }

    float StoredVolume() {
        return g_volume;
    }

    float StoredPitch() {
        return g_pitch;
    }

    // The WAV's 16-bit samples through Web Audio; the page's first click has unlocked its audio by then.
    EM_JS(void, PlayPcm, (const std::int16_t* samples, int count, int rate), {
        const audio = Module['uiAudio'] || (Module['uiAudio'] = new AudioContext());
        const buffer = audio.createBuffer(1, count, rate);
        const channel = buffer.getChannelData(0);
        for (let i = 0; i < count; ++i)
            channel[i] = HEAP16[(samples >> 1) + i] / 32768;
        const source = audio.createBufferSource();
        source.buffer = buffer;
        source.connect(audio.destination);
        source.start();
    });

    void PlayWave(const unsigned char* wave) {
        const auto bytes = static_cast<std::uint32_t>(wave[40] | wave[41] << 8 | wave[42] << 16 | wave[43] << 24);
        PlayPcm(reinterpret_cast<const std::int16_t*>(wave + 44), static_cast<int>(bytes / sizeof(std::int16_t)), static_cast<int>(kSampleRate));
    }
#endif
} // namespace

namespace UiFeedback {
    void BeginFrame(const bool enabled, const float volume, const float pitch) {
        Store(enabled, std::clamp(volume, 0.0f, 1.0f), std::clamp(pitch, 0.6f, 1.4f));
    }

    void EndFrame() {
        if (!ImGui::GetCurrentContext() || WasHandledThisFrame()) return;
        ImGuiContext& context = *GImGui;
        if (context.ActiveId != 0 && context.ActiveIdIsJustActivated) {
            Play(Sound::Click);
        }
    }

    void Play(const Sound sound, const bool force) {
        MarkHandled();
        if (!force && !IsEnabled()) return;
        const float volume = StoredVolume();
        if (volume <= 0.001f) return;
        const float pitch = StoredPitch();

        static std::array<std::uint64_t, 5> lastPlayed{};
        const std::size_t index = static_cast<std::size_t>(sound);
        const std::uint64_t now = Platform::TickMs();
        const std::uint64_t minimumInterval = sound == Sound::Slider ? 42u : 24u;
        if (lastPlayed[index] != 0 && now - lastPlayed[index] < minimumInterval) return;
        lastPlayed[index] = now;

        PlayWave(SoundData(sound, volume, pitch));
    }
} // namespace UiFeedback
