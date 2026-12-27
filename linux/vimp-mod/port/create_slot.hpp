// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
namespace vimp_linux {
struct CreateSlot {
    enum State { Free, Queued, Running, Done, Quarantined } state = Free;
    bool abandoned = false;
    uintptr_t program = 0;
    bool queuedOrPollable(uintptr_t turn) const {
        return turn && (state == Queued || (state == Running && program == turn));
    }
    void started(uintptr_t turn) { program = turn; state = Running; }
    void timeout() {
        if (state == Queued) state = Free; // no async call was made
        else if (state == Running) abandoned = true; // still holds the live task
    }
    // Successful readback *and* unpin have happened in the owning program.
    template<class Dispose> void finished(Dispose dispose) {
        if (abandoned) {
            state = Quarantined; // do not retry a disposal that faults halfway through
            dispose();
            state = Free;
        } else state = Done;
    }
};
}
