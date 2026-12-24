#pragma once

/* Mounts the memory card. A developer build also tests it, the microphone and the speaker,
 * with one short tone, and logs "SELFTEST" lines. The child's build does not, because the
 * microphone may only be on while the listening face shows. Call after audio_init(). */
void selftest_run(void);

/* Log free, largest and lowest-ever memory. */
void memory_log(const char *when);
