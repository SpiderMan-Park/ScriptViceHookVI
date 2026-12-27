// Compile with C++20. No game, loader, timers or native calls required.
#include "../../src/core/frame_admission.h"

using namespace shvi::frame_admission;

constexpr bool delivery() {
    Gate g;
    Stamp s{7, 44, 1};
    if (g.skip(s, 1000, false)) return false; // first observation
    g.complete(s, 1000);
    if (!g.skip(s, 17000, false)) return false; // same frame, any worker
    if (g.skip(s, 17000, true)) return false; // requested owner/story
    if (g.skip({7,45,1}, 17001, false)) return false; // new frame
    if (g.skip({8,44,1}, 17001, false)) return false; // recycled frame number
    if (g.skip({7,44,0}, 17001, false)) return false; // lose focus
    if (g.skip({7,44,2}, 17001, false)) return false; // refocus
    if (g.skip({0,44,1}, 17001, false)) return false; // unknown world
    if (!g.skip(s, 50999, false) || g.skip(s, 51000, false)) return false; // stopped clock
    g.complete(s, 51000);
    if (!g.skip(s, 51001, false)) return false;
    g.reset();
    if (g.skip(s, 53000, false)) return false;
    g.complete({7, 0xffffffffu, 2}, 60000);
    return !g.skip({7,0,2}, 64000, false);
}
constexpr bool schedule() {
    Probes p;
    if (p.due(0)) return false;
    p.advance(0);
    if (p.due(3999) || !p.due(8333)) return false; // 120 Hz before regular 15 ms
    p.repeat(31000,true);
    if (p.due(31499) || !p.due(31500)) return false;
    p.repeat(31500,false);
    if (p.due(32499) || !p.due(32500)) return false;
    p.repeat(32500,false);
    if (p.due(36499) || !p.due(36500)) return false;
    p.reset();
    return !p.due(100000);
}
static_assert(delivery());
static_assert(schedule());
int main() { return 0; }
