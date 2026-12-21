// gait_test: the gait from the buttons and the speed, and a running copy's order horizon (gait.h), no game.
#include "gait.h"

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
    using namespace gait;
    check(standingJumpGain(0) == 10 && standingJumpGain(3) * 3 == 1.5f, "bounded horizontal jump correction");
    check(standingJumpVz(0.25f, -0.4f) > 0, "late takeoff can still rise as sender starts descending");
    check(standingJumpVz(0.0f, 0.0f) == 0, "no lift at a matched apex");
    check(standingJumpVz(-0.2f, -1.0f) < -1.0f, "high copy catches up on descent");
    check(standingJumpVz(10, 10) == 5 && standingJumpVz(-10, -10) == -8, "bounded vertical corrections");
    check(fromInput(RUN, 5.4f, false, true) == SPRINT, "5.4 m/s said run (the staging log): a sprint");
    check(fromInput(RUN, 3.9f, true, true) == SPRINT, "sprint held at 3.9 m/s: a sprint");
    check(fromInput(RUN, 3.9f, false, true) == RUN, "3.9 m/s without the button: a run");
    check(fromInput(WALK, 1.5f, true, true) == WALK, "sprint held but walking pace: a walk");
    check(fromInput(WALK, 3.0f, false, true) == RUN, "said walk at 3 m/s: a run");
    check(fromInput(SPRINT, 2.0f, false, true) == SPRINT, "never lowered");
    check(fromInput(STILL, 0.2f, true, true) == STILL, "standing: as said");
    check(fromInput(RUN, 5.4f, true, false) == RUN, "input_gait=0: as the game said");
    check(horizon(5.5f, true) > 16.0f && horizon(5.5f, true) < 17.0f, "a sprint looks 16.5 m ahead");
    check(horizon(1.4f, true) == kMinHorizonM, "a walk still looks 8 m ahead");
    check(horizon(5.5f, false) == 11.0f, "run_horizon=0: 2 s ahead, as before");
    check(renewWhenLeft(16.5f, true) > 6.5f && renewWhenLeft(16.5f, true) < 6.7f, "renewed with 40 % left");
    check(renewWhenLeft(16.5f, false) == 4.0f, "run_horizon=0: 4 m left, as before");
    {
        // A sprint at 5.5 m/s: how often a new order goes (along the way, from one renewal to the next).
        float h = horizon(5.5f, true), used = h - renewWhenLeft(h, true);
        float s = used / 5.5f;
        check(s > 1.7f, "a sprint renews its order every ~1.8 s, not every ~1.3 s");
        float h0 = horizon(5.5f, false), s0 = (h0 - renewWhenLeft(h0, false)) / 5.5f;
        check(s > s0, "less often than before");
    }
    check(pace(2.5f, SPRINT) == 3.0f, "a sprint's copy gets a sprint's pace");
    check(pace(2.5f, RUN) == 2.5f, "a run's pace as read from the speed");
    check(orderPace(0.5f, RUN) > 1.5f, "start a run without a walk order");
    check(strideTrim(0.1f, 0.05f) == 0 && strideTrim(1, 0.03f) == 0, "do not trim small gaps or every frame");
    check(strideTrim(-2, 0.2f) > -0.2f && strideTrim(-2, 0.2f) < 0, "bounded correction while ahead");
    check(strideTrim(2, 0.05f) > 0 && strideTrim(2, 0.05f) < 0.20f, "bounded correction while behind");
    check(braking(1100, 1000, STILL, 0, 1), "brake a recent run");
    check(!braking(1100, 0, STILL, 0, 1) && !braking(2400, 1000, STILL, 0, 1), "ordinary stops unchanged");
    check(!braking(1100, 1000, WALK, 0.3f, 1) && !braking(1100, 1000, STILL, 0, 5), "no braking during a walk or across a large gap");
    check(orderPace(2.9f, RUN) == 2.0f, "catch-up does not restart the stride");
    check(orderPace(0.5f, SPRINT) == 3.0f, "start a sprint without a walk order");
    check(orderPace(0.8f, WALK) == 0.8f, "walking keeps its pace");
    check(orderSpeed(0.8f, RUN) == 4.0f && orderSpeed(0.8f, SPRINT) == 6.5f, "look past acceleration");
    check(orderSpeed(7.0f, SPRINT) == 7.0f, "do not shorten a faster sprint");
    std::printf("gait_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
