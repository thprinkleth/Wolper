#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>
#include <vector>

#include "src/Capture/Microphones.h"

namespace Capture {
    constexpr int SoundRate = 48000;
    constexpr int SoundChannels = 2;

    namespace SoundSource {
        enum : std::size_t {
            // Everything the PC plays, where the other programs aren't apart.
            Game,
            OtherPrograms,
            Microphone,
            Count,
        };
    } // namespace SoundSource

    // A stretch of sound, left and right in turn. There is always a game; the others are as long, or empty.
    using SoundParts = std::array<std::vector<std::int16_t>, SoundSource::Count>;

    void ChangeVolume(std::vector<std::int16_t>& samples, float gain);
    // All together, as it is heard.
    std::vector<std::int16_t> Mix(const SoundParts& sound);

    // The last seconds of what the player hears from any program, and of what the chosen microphones hear. It listens on
    // threads of its own. Times are in ticks of the system clock.
    class Sound {
    public:
        Sound(int seconds, std::shared_ptr<const MicrophoneIds> microphones);

        // Silence where nothing is known.
        SoundParts Between(long long from, long long to) const;
        // For stretches that go on from each other, which need the same delay throughout.
        SoundParts Between(long long from, long long to, long long late) const;
        // How much later than it is played a sound mixer passes the sound before `to` on. 0 without one.
        long long Late(long long to) const;

    private:
        // A ring that streams are added up in. A sample's place follows from its number, which counts from the start of the
        // system clock.
        class Track {
        public:
            explicit Track(int seconds);

            // `next` is the number of the sample that the stream brings next, 0 at first.
            void Add(long long& next, const std::int16_t* samples, long long count, long long time);
            std::vector<std::int16_t> Between(long long from, long long to) const;
            // When its last sample was heard.
            long long End() const;

        private:
            mutable std::mutex mutex_;
            // Empty until something is added.
            std::vector<std::int16_t> history_;
            const long long capacity_;
            // Behind the last number any stream came to.
            long long end_ = 0;
        };

        void Listen(const std::stop_token& stop);

        const std::shared_ptr<const MicrophoneIds> microphones_;
        // False where the other programs can't be told from the game.
        std::atomic_bool apart_ = true;
        // The game, or everything when it isn't apart.
        Track played_;
        Track others_;
        // What the usual device plays before a sound mixer passes it on. Only needed when nothing is apart.
        Track direct_;
        Track spoken_;
        std::jthread thread_;
    };
} // namespace Capture
