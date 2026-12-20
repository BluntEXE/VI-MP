// How fast a player goes, told from its buttons and its speed, and how a running copy is kept going; no game
// (gait_test.exe checks it). The game side is vimp.cpp (stateFlags, keepStraight, drive).
//
// Why (staging, 2026-12-16, 0.3.3-beta.7): a player sprinting at 5.2-5.6 m/s was sent as "run" (IS_PED_SPRINTING
// never said it), so its copy was given a run's pace (blend 2.5) and went 2-3.6 m/s, fell 2-4 m behind and was placed
// ahead every few seconds: "it stops, then a cut, then it is somewhere else". And at that speed the copy's go-straight
// order (8 m ahead, renewed past half way) was renewed every 1-1.5 s, each one restarting its stride.
// - input_gait (1): the sprint button held (INPUT_SPRINT, the joaat of V's name, as INPUT_VEH_EXIT already is) while
//   going over kSprintHeldMps, or going over kSprintMps whatever the buttons say, is a sprint.
// - run_horizon (1): a running copy's go-straight order looks kHorizonS of its speed ahead (at least 8 m) and is
//   renewed once less than kRenewPart of that is left, not at a fixed 4 m: a sprint gets a new order every ~2 s.
// - A sprint's copy is given the sprint pace (blend 3), not one read from the speed.
#pragma once
#include <cmath>
#include <cstdint>

namespace gait {

constexpr uint8_t STILL = 0, WALK = 1, RUN = 2, SPRINT = 3;
constexpr float kSprintMps = 4.8f;      // faster than this on foot is a sprint, whatever the game says
constexpr float kSprintHeldMps = 3.0f;  // with the sprint button held, faster than this is a sprint
constexpr float kRunMps = 2.4f;         // the game said walk but it goes faster than this: a run
constexpr float kHorizonS = 3.0f;
constexpr float kMinHorizonM = 8.0f;
constexpr float kRenewPart = 0.4f;

// The gait to send: what the game said (0-3), raised by the speed and the sprint button (input_gait). Never lowered.
inline uint8_t fromInput(uint8_t said, float speedMps, bool sprintHeld, bool inputGait) {
    if (!inputGait || speedMps < 0.5f) return said;
    uint8_t g = said;
    if (speedMps > kSprintMps || (sprintHeld && speedMps > kSprintHeldMps)) g = SPRINT;
    else if (speedMps > kRunMps && g < RUN) g = RUN;
    return g > said ? g : said;
}

// run_horizon: how far ahead a go-straight order looks at this speed, and how much of it may be left before a new one.
inline float horizon(float speedMps, bool runHorizon) {
    return runHorizon ? std::fmax(kMinHorizonM, kHorizonS * speedMps) : std::fmax(kMinHorizonM, 2.0f * speedMps);
}
inline float renewWhenLeft(float horizonM, bool runHorizon) { return runHorizon ? kRenewPart * horizonM : 4.0f; }

// The pace (move blend ratio) for a sprint's copy: at least a sprint's.
inline float pace(float fromSpeed, uint8_t g) { return g == SPRINT && fromSpeed < 3.0f ? 3.0f : fromSpeed; }

// Keep the first task in the running range while the player accelerates. Its
// whole range is narrower than the 0.5 change that restarts a straight task.
inline float orderPace(float blend, uint8_t gait) {
    return gait == RUN ? std::fmax(1.55f, std::fmin(2.0f, blend)) : gait == SPRINT ? 3.0f : blend;
}
inline float orderSpeed(float speed, uint8_t gait) {
    return gait == RUN ? std::fmax(speed, 4.0f) : gait == SPRINT ? std::fmax(speed, 6.5f) : speed;
}

// Trim along the path only, leaving vertical motion and lateral obstacle avoidance to the task.
inline float strideTrim(float behind, float dt) {
    float gap = std::fabs(behind) - 0.25f;
    if (!std::isfinite(gap) || gap <= 0 || dt < 0.045f) return 0;
    return std::copysign(std::fmin(gap * 4.0f, 3.5f) * std::fmin(dt, 0.055f), behind);
}

inline bool braking(uint64_t now, uint64_t runningAt, uint8_t gait, float speed, float gap) {
    return runningAt && now - runningAt < 1400 && gait == STILL && speed < 0.5f && gap < 4.0f;
}

// Close a standing jump's height error over about 100 ms. Limit the correction
// after missed poses and don't keep injecting upward speed at the apex.
inline float standingJumpVz(float heightError, float senderVz) {
    if (!std::isfinite(heightError) || !std::isfinite(senderVz)) return 0;
    const float correction = std::fmax(-3.5f, std::fmin(3.5f, heightError * 10.0f));
    return std::fmax(-8.0f, std::fmin(5.0f, senderVz + correction));
}

inline float standingJumpGain(float distance) {
    return distance > 0.15f ? 1.5f / distance : 10.0f;
}

}  // namespace gait
