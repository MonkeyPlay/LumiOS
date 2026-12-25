#pragma once

#include <stdbool.h>
#include <stddef.h>

/* Play a film with its sound from the memory card: AVI with MJPEG pictures, both sides a
 * multiple of 16 and at most 464, and 16 kHz mono 16-bit sound. tools/make_video.sh makes one.
 * Returns when it is over or *stop is true: "ok" or what went wrong.
 * `fast` (internal RAM) and `big` (PSRAM) are used meanwhile, both aligned to 64 bytes. */
const char *video_play(const char *path, void *fast, size_t fast_size, void *big, size_t big_size,
                       volatile bool *stop);

/* Test build: wait a few seconds for tools/send_video.py and store what it sends at `path`. */
void video_receive(const char *path, void *fast, size_t fast_size);
