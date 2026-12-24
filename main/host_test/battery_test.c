/* cc -Wall -I.. battery_test.c ../battery.c -o /tmp/battery_test && /tmp/battery_test */
#include <assert.h>
#include <stdio.h>

#include "battery.h"

int main(void)
{
    battery_t b = {0};
    int said = 0;
    for (int p = 100; p >= 0; p--) {
        for (int i = 0; i < 3; i++) { /* asked several times at each level */
            if (battery_warn(&b, false, p, 3800)) {
                said++;
                assert(p == 15 || p == 10 || p == 5);
            }
        }
    }
    assert(said == 3);
    assert(!battery_warn(&b, true, 3, 3800)); /* plugged in: quiet, and starts over */
    assert(battery_warn(&b, false, 12, 3800));
    assert(!battery_warn(&b, false, 14, 3800)); /* the estimate wobbles */
    b.warned = 0;
    assert(battery_warn(&b, false, 60, 3400)); /* the percentage is wrong */
    assert(!battery_warn(&b, false, 60, 3400));
    assert(battery_warn(&b, false, 60, 3300));
    b.warned = 0;
    assert(!battery_warn(&b, false, 60, 3700));
    assert(battery_warn(&b, false, 2, 3300)); /* straight to empty: once */
    assert(!battery_warn(&b, false, 2, 3300));
    puts("battery: all passed");
    return 0;
}
