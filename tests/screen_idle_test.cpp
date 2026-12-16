#include "screen_idle.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
int main() {
    ScreenIdle s; s.reset(1000); assert(!s.due(1200999)); assert(s.due(1201000));
    s.sleep(); assert(s.sleeping()); assert(!s.due(3000000));
    assert(s.activity(3000001)); assert(!s.sleeping()); assert(!s.due(3000002));
    s.reset(UINT32_MAX - 500); assert(!s.due(100)); assert(s.due(1200000));
    SyncedClock c; assert(!c.valid()); assert(!c.set(0,0,0));
    assert(c.set(1760000000LL,28800,UINT32_MAX-999));
    assert(c.local_epoch(2000)==1760000000LL+28800+3);
    assert(!c.set(1760000000LL,100000,0));
    std::puts("20-minute idle threshold, wake, timer wrap and clock sync validated");
}
