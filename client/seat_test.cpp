// seat_test: a copy stays in its seat for as long as its player does (seatkeep.h, K1 and D14), and what it does until its car is
// here (nocar.h, V1), no game.
#include <cstdio>
#include "nocar.h"
#include "seatkeep.h"

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                               \
    do {                                                       \
        ++g_checks;                                            \
        if (!(c)) {                                            \
            ++g_failed;                                        \
            std::printf("FAILED line %d: %s\n", __LINE__, #c); \
        }                                                      \
    } while (0)

using namespace seatkeep;

// A rider whose copy comes off `holdMs` after it is put, `times` times, then holds; `ms` at 60 frames a second. How long it was off its
// seat in all. `quick`: with these rules; without them only the once a second there was before.
static uint64_t offFor(uint64_t holdMs, uint64_t ms, bool quick, int times, int* puts = nullptr) {
    const Params k;
    Keep keep;
    keep.at(7, -1);
    uint64_t tried = 1000, off = 0, putAt = 1000;
    bool in = true;
    for (uint64_t now = 1000; now < 1000 + ms; now += 16) {
        if (in && times > 0 && now - putAt >= holdMs) in = false, --times;
        if (in) {
            keep.sits(k, now, false);
            continue;
        }
        off += 16;
        const bool soon = keep.off(k, now, tried);
        if (now - tried > 1000 || (quick && soon)) {
            tried = putAt = now;
            in = true;
            if (puts) ++*puts;
        }
    }
    return off;
}

int main() {
    const Params k;
    {  // Comes off a bike 300 ms after it is put, three times, then holds.
        Keep s;
        s.at(5, -1);
        CHECK(!s.sits(k, 10000, false));
        CHECK(s.off(k, 10300, 10000) && !s.hard());  // the first time as before, at once
        CHECK(!s.off(k, 10316, 10300));              // not each frame
        CHECK(s.off(k, 10500, 10300) && s.hard());   // it did not take: harder
        CHECK(!s.sits(k, 10516, false));
        CHECK(s.off(k, 10800, 10500) && s.cameOff == 2);
        for (uint64_t t = 10816; t < 15000; t += 16) CHECK(!s.sits(k, t, false));
        CHECK(s.off(k, 15000, 10800) && !s.hard());  // it held: the count began again
    }
    {  // One that never holds is not put back five times a second for good.
        int puts = 0;
        offFor(16, 20000, true, 1000, &puts);
        CHECK(puts >= 20 && puts <= 27);
    }
    {  // Knocked off, put back and off again twice: most of a second behind its bike each time before, a tenth now.
        const uint64_t before = offFor(100, 6000, false, 3), now = offFor(100, 6000, true, 3);
        CHECK(before > 2500 && now < 400);
        CHECK(offFor(100, 6000, true, 0) == 0);
    }
    {  // Never seen in that seat: only the old rule puts it there.
        Keep s;
        s.at(5, 0);
        CHECK(!s.off(k, 5000, 0));
        s.sits(k, 6000, false);
        CHECK(s.off(k, 6300, 6000));
        s.at(5, 1);  // its player moved over
        CHECK(!s.off(k, 6600, 6300) && !s.sat);
        s.at(6, 1);  // or to another car
        CHECK(!s.off(k, 6900, 6300) && s.cameOff == 0);
    }
    {  // Gets out of a burning car by itself: put back before it is out, and again if it starts again.
        Keep s;
        s.at(5, -1);
        CHECK(!s.sits(k, 1000, false));
        CHECK(!s.sits(k, 2000, true));
        CHECK(!s.sits(k, 2050, true));
        CHECK(s.sits(k, 2100, true));
        CHECK(!s.sits(k, 2116, true));   // the order takes a moment
        CHECK(!s.sits(k, 2700, true));
        CHECK(s.sits(k, 2800, true));    // it did not take it
        CHECK(!s.sits(k, 2816, false));
        CHECK(!s.sits(k, 3600, true) && s.sits(k, 3700, true));
    }
    {
        nocar::Wait w;  // on foot, takes a car from a menu: stands there until it is made
        CHECK(w.step(43, 0, 1.4f, 0.6f, 5000) == nocar::STANDS);  // its last step is still being drawn
        CHECK(w.step(43, 0, 0.0f, 0.9f, 5016) == nocar::STANDS);
        CHECK(w.step(44, 0, 0.0f, 0.9f, 7000) == nocar::STANDS);  // another car meanwhile
        CHECK(w.step(44, 0, 6.0f, 1.5f, 7100) == nocar::HIDDEN);  // drives off
        CHECK(w.step(44, 0, 0.0f, 1.5f, 7200) == nocar::HIDDEN);  // and does not blink
        w.over();
        CHECK(w.how == nocar::NONE);
        CHECK(w.step(45, 9000, 0.0f, 0.0f, 9400) == nocar::HIDDEN);  // was in a car until now
        w.over();
        CHECK(w.step(45, 9000, 0.0f, 0.0f, 12000) == nocar::STANDS);  // got out a while ago
        CHECK(w.step(45, 9000, 0.0f, 80.0f, 12016) == nocar::HIDDEN);  // is in one far away
        w.over();
        CHECK(w.step(46, 0, 25.0f, 1.0f, 20000) == nocar::HIDDEN);  // comes near in a car that moves
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
