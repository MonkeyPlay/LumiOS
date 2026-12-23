#pragma once

/* Tests PSRAM, microSD, microphone and speaker once and logs "SELFTEST" lines.
 * Plays one short tone. Call after audio_init(). */
void selftest_run(void);

/* Log free, largest and lowest-ever memory. */
void memory_log(const char *when);
