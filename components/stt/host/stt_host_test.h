// Hooks for the host tests
#pragma once

#include <cstring>

namespace speech::port
{
    extern int g_live_objects; // allocations, semaphores, tasks and mappings not yet released
    extern int g_fail_alloc;   // let the n-th allocation from now fail, -1 = never
}
