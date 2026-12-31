#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>

// The flash events the server puts on a pawn, which tell every client what its player did. A pawn keeps the newest 32.
namespace FlashEvents {
    constexpr int RingSize = 32;

    enum class EventCode : unsigned {
        Targeting = 0x01, // The same as a player takes aim with an ability and as they stop.
        BuildUp = 0x02,
        Fire = 0x03,
        Hit = 0x04,
        Cooldown = 0x05,
        CooldownComplete = 0x06,
        Interrupt = 0x07,
        Stop = 0x08,
        FireNoSim = 0x11,
        Start = 0x12,
        FireMulti = 0x14,
        InterruptAlternate = 0x18,
        KillOrAssist = 0x19,
        Teleport = 0x30,      // TgPawn.PlayTeleportFx, its type in the slot: odd as the player leaves a place, even as they come out.
        SpecialEffect = 0x32, // One of the player's own, its number in the slot: 6 a jump, 7 a jump in the air, 8 a landing, 9 out of a portal.
        Healed = 0x35,
        Generic1 = 0x50, // What the device's own class makes of it (TgDeviceForm.Generic1).
        DamageReceived = 0x55,
        Reload = 0x58,
        PawnGeneric1 = 0x59, // What the champion's own pawn script makes of it (TgPawn.PawnGeneric1Flashed).
        PawnGeneric2 = 0x5a
    };

    // Counts a weapon's shots that hit, a volley of pellets once. The server names no shot with a hit, so a hit goes to
    // the volley that is landing, or else to the oldest one that has not hit yet.
    class VolleyHits {
    public:
        // What a hit added to the volleys that hit, and to those that hit a head.
        struct Counted {
            bool hit = false;
            bool headshot = false;
        };

        void Shot(double at, unsigned projectiles, bool instant) {
            if (count_ == volleys_.size()) {
                std::move(volleys_.begin() + 1, volleys_.end(), volleys_.begin());
                --count_;
            }
            volleys_[count_++] = {at, 0.0, (std::max)(projectiles, 1u), 0, instant, false};
        }

        Counted Hit(double at, bool headshot = false) {
            constexpr double LandingSeconds = 0.15;
            const auto begin = volleys_.begin();
            const auto end = std::remove_if(begin, begin + static_cast<std::ptrdiff_t>(count_), [at](const Volley& v) { return at - v.firedAt > (v.instant ? 1.0 : 10.0); });
            count_ = static_cast<std::size_t>(end - begin);

            auto volley = end;
            for (auto v = begin; v != end; ++v) {
                if (v->hits && at - v->firstHitAt <= LandingSeconds) volley = v;
            }

            if (volley == end || volley->hits >= volley->projectiles) {
                volley = std::find_if(volley == end ? begin : std::next(volley), end, [](const Volley& v) { return !v.hits; });
                if (volley == end) return {};
                volley->firstHitAt = at;
            }

            const Counted counted{!volley->hits, headshot && !volley->headshot};
            ++volley->hits;
            volley->headshot = volley->headshot || headshot;
            return counted;
        }

    private:
        struct Volley {
            double firedAt = 0;
            double firstHitAt = 0;
            unsigned projectiles = 1;
            unsigned hits = 0;
            bool instant = false;
            bool headshot = false;
        };

        std::array<Volley, 32> volleys_{};
        std::size_t count_ = 0;
    };
} // namespace FlashEvents
