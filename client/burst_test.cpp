// burst_test: automatic fire at its real rate (burst.h), no game.
#include "burst.h"

#include <cstdio>

static int g_checks = 0, g_failed = 0;
static void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("FAIL: %s\n", what);
    }
}

int main() {
    using namespace burst;
    {
        Count c;
        check(c.take() == 1, "a SHOOT stands for its own shot at least");
        c.fired();
        c.fired();
        c.fired();
        check(c.take() == 3 && c.pending == 0, "three fired since the last SHOOT: 3");
        c.fired();
        check(!c.flushDue(true, 500), "still shooting: no flush");
        check(!c.flushDue(false, 50), "stopped, but under 120 ms since the last SHOOT: wait");
        check(c.flushDue(false, 120), "stopped, 120 ms on: the last shots go");
        check(c.take() == 1 && !c.flushDue(false, 500), "flushed once");
        for (int i = 0; i < 400; ++i) c.fired();
        check(c.take() == 255, "kept to a byte");
    }
    {
        // An automatic weapon at ~12 a second: a SHOOT every 120 ms that stands for 3 shots (0.3.5-beta.2: 144 for 43).
        Spread s;
        float at[3] = {1, 2, 3};
        s.start(3, 240, at, 1000);
        check(s.left == 2 && s.every == 80, "3 shots over 240 ms: 2 more, 80 ms apart");
        check(!s.due(1079), "not before its time");
        check(s.due(1080), "the second at 80 ms");
        check(!s.due(1100), "one at a time");
        check(s.due(1160), "the third at 160 ms");
        check(!s.due(5000), "no more");
        check(s.at[0] == 1 && s.at[2] == 3, "at its player's target");
    }
    {
        Spread s;
        float at[3] = {0, 0, 0};
        s.start(1, 120, at, 0);
        check(s.left == 0 && !s.due(1000), "one shot: nothing extra");
        s.start(0, 120, at, 0);
        check(s.left == 0, "no count byte (an older game): nothing extra");
        s.start(5, 0, at, 0);
        check(s.left == 4 && s.every == 60, "after a pause: spread over 300 ms");
        s.start(100, 120, at, 0);
        check(s.left == kMaxCount - 1 && s.every == kEveryMinMs, "a bad count: kept to 30, never faster than 30 ms");
        s.start(2, 290, at, 0);
        check(s.every == 145, "slow fire: 145 ms");
        s.start(2, 1000, at, 0);
        check(s.every == kEveryMaxMs, "never slower than 150 ms");
    }
    {
        Spread s;
        float at[3] = {0, 0, 0};
        s.start(4, 120, at, 1000);  // every 30 ms
        int fired = 0;
        for (int k = 0; k < 3; ++k) fired += s.due(1200) ? 1 : 0;  // a slow frame: one a frame
        check(fired == 3, "a slow frame catches up one a frame");
    }
    {
        float shoot[3] = {10, 0, 1}, live[3] = {0, 10, 1}, out[3];
        shotTarget(shoot, true, live, out);
        check(out[0] == 0 && out[1] == 10, "an extra shot goes where its player aims now");
        shotTarget(shoot, false, live, out);
        check(out[0] == 10 && out[1] == 0, "no aim now: the SHOOT's point");
        float bad[3] = {NAN, 0, 0};
        shotTarget(shoot, true, bad, out);
        check(out[0] == 10, "a bad aim point: the SHOOT's point");
    }
    std::printf("burst_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
