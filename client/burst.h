// C3: automatic fire at its real rate. The decisions only, no game (burst_test.exe checks them); the game side is the
// shot block of vimp.cpp (ours) and combatsync.h (a copy's).
//
// A player's game sends a SHOOT event at most every 120 ms (8 a second; the server relays 20 a second, burst 30), but
// an automatic weapon fires faster: in a game on 0.3.5-beta.2 (17-12), 43 SHOOT events went out for 144 shots, the
// other 101 "fired under 120 ms after one and not sent". The copy fired 43 times.
//
// So each SHOOT now says how many shots it stands for: a u8 after its f32 x, y, z (older games read the 12 bytes and
// play one). The count is the shots fired since the last SHOOT sent, this one included; shots still uncounted when the
// weapon stops are sent once 120 ms have passed. The copy fires the first as before, and the rest as bullets of 0
// damage from its muzzle (combatsync.h's way), evenly over the time its player took for them: the gap since that
// player's previous SHOOT, at most kGapMaxMs, kept between kEveryMinMs and kEveryMaxMs a shot.
#pragma once
#include <cmath>
#include <cstdint>

namespace burst {

constexpr uint64_t kSendEveryMs = 120;  // a SHOOT at most this often (as before)
constexpr int kMaxCount = 30;           // more in one SHOOT is a bad count: kept to this
constexpr uint32_t kGapMaxMs = 300;     // a first shot after a pause spreads its rest over this at most
constexpr uint32_t kEveryMinMs = 30;    // ~2000 rounds a minute
constexpr uint32_t kEveryMaxMs = 150;

// Ours: shots fired (the game's shooting flag coming on) and how many the next SHOOT says.
struct Count {
    int pending = 0;  // fired and not yet in a SHOOT sent

    void fired() {
        if (pending < 255) ++pending;
    }
    // A SHOOT goes now: how many shots it stands for (at least 1: the one it is sent for).
    uint8_t take() {
        int n = pending < 1 ? 1 : pending;
        pending = 0;
        return static_cast<uint8_t>(n > 255 ? 255 : n);
    }
    // Shots left after the weapon stopped: a last SHOOT for them, once sendEvery has passed.
    bool flushDue(bool shooting, uint64_t sinceSentMs) const { return !shooting && pending > 0 && sinceSentMs >= kSendEveryMs; }
};

// Theirs: the extra shots of one SHOOT, spread over the time its player took for them.
struct Spread {
    int left = 0;
    uint64_t next = 0;
    uint32_t every = 0;
    float at[3] = {0, 0, 0};

    // count: what the SHOOT says (1 or a missing byte: nothing extra); gapMs: since its player's previous SHOOT
    // (its own clock; 0 or more than kGapMaxMs after a pause).
    void start(int count, uint32_t gapMs, const float target[3], uint64_t now) {
        if (count > kMaxCount) count = kMaxCount;
        left = count > 1 ? count - 1 : 0;
        if (!left) return;
        uint32_t gap = gapMs == 0 || gapMs > kGapMaxMs ? kGapMaxMs : gapMs;
        every = gap / static_cast<uint32_t>(count);
        if (every < kEveryMinMs) every = kEveryMinMs;
        if (every > kEveryMaxMs) every = kEveryMaxMs;
        next = now + every;
        for (int i = 0; i < 3; ++i) at[i] = target[i];
    }
    // One extra shot due now (at most one a frame; a slow frame fires the rest in the next frames).
    bool due(uint64_t now) {
        if (left <= 0 || now < next) return false;
        --left;
        next += every;  // a slow frame: the next one is due already, and fires in the next frame
        return true;
    }
};

// Where one extra shot goes: its player's aim as the copy has it now (aim.h resolvedAt: the newest aim point, 10 a
// second, drawn ahead along the sweep) while it has one, so a spray follows its player's sweep; else the SHOOT's point,
// which all the extra shots went to before (a sweep while firing was a line of shots at one spot).
inline void shotTarget(const float shootAt[3], bool haveLive, const float live[3], float out[3]) {
    const bool ok = haveLive && std::isfinite(live[0]) && std::isfinite(live[1]) && std::isfinite(live[2]);
    for (int i = 0; i < 3; ++i) out[i] = ok ? live[i] : shootAt[i];
}

}  // namespace burst
