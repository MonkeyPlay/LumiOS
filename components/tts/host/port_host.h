/* Test hooks of the Mac port. */
#pragma once

#include <stddef.h>

extern const char *host_partition_file; /* file that plays the flash partition */
extern int host_fail_alloc;             /* fail the nth allocation from now, 0 = never */
extern size_t host_live_bytes, host_peak_bytes;
extern int host_live_blocks;
