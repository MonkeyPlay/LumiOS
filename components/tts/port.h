/* What tts.c needs from the platform: port_esp.c or host/port_host.c. */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* Large blocks, 16-byte aligned. PSRAM on the device, never internal RAM. */
void *tts_port_alloc(size_t size);
void tts_port_free(void *ptr);

/* Small temporary buffer for file reads. May return NULL. */
void *tts_port_alloc_io(size_t size);
void tts_port_free_io(void *ptr);

/* Map a flash partition for reading. NULL if there is none. */
const void *tts_port_map(const char *label, size_t *size, uint32_t *handle);
void tts_port_unmap(uint32_t handle);

/* Standard CRC-32, as in zlib. */
uint32_t tts_port_crc32(const void *data, size_t size);
