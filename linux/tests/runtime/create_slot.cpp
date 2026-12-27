// SPDX-License-Identifier: GPL-3.0-or-later
#include "create_slot.hpp"
#include <cassert>
int main() {
    using Slot = vimp_linux::CreateSlot;
    Slot s;
    s.state = Slot::Queued; s.timeout(); assert(s.state == Slot::Free);
    s = {}; s.state = Slot::Queued;
    assert(!s.queuedOrPollable(0)); assert(s.queuedOrPollable(7));
    s.started(7);
    for (int frame=0; frame<300; ++frame) assert(!s.queuedOrPollable(8));
    s.timeout(); assert(s.state == Slot::Running); assert(s.abandoned);
    int disposals = 0;
    for (int attempt=0; attempt<20; ++attempt) assert(s.state != Slot::Free);
    assert(s.queuedOrPollable(7));
    s.finished([&]{ ++disposals; });
    assert(s.state == Slot::Free && disposals == 1 && !s.queuedOrPollable(7));
    s = {}; s.started(7); s.finished([&]{ ++disposals; });
    assert(s.state == Slot::Done && disposals == 1);
}
