#include "port_host.h"

#include <stdio.h>
#include <stdlib.h>
#include "port.h"

const char *host_partition_file;
int host_fail_alloc;
size_t host_live_bytes, host_peak_bytes;
int host_live_blocks;

void *tts_port_alloc(size_t size)
{
    if (host_fail_alloc && --host_fail_alloc == 0) {
        return NULL;
    }
    size_t *p = aligned_alloc(16, (size + 16 + 15) & ~(size_t)15);
    *p = size;
    host_live_blocks++;
    host_live_bytes += size;
    if (host_live_bytes > host_peak_bytes) {
        host_peak_bytes = host_live_bytes;
    }
    return p + 2;
}

void tts_port_free(void *ptr)
{
    if (ptr) {
        size_t *p = (size_t *)ptr - 2;
        host_live_blocks--;
        host_live_bytes -= *p;
        free(p);
    }
}

void *tts_port_alloc_io(size_t size)
{
    return tts_port_alloc(size);
}

void tts_port_free_io(void *ptr)
{
    tts_port_free(ptr);
}

static void *s_map;

const void *tts_port_map(const char *label, size_t *size, uint32_t *handle)
{
    FILE *f = host_partition_file ? fopen(host_partition_file, "rb") : NULL;
    if (!f) {
        return NULL;
    }
    *size = 0x15D000; /* the size of the partition on the board */
    s_map = aligned_alloc(16, *size);
    for (size_t i = fread(s_map, 1, *size, f); i < *size; i++) {
        ((uint8_t *)s_map)[i] = 0xFF;
    }
    fclose(f);
    *handle = 1;
    host_live_blocks++;
    return s_map;
}

void tts_port_unmap(uint32_t handle)
{
    free(s_map);
    host_live_blocks--;
}

uint32_t tts_port_crc32(const void *data, size_t size)
{
    uint32_t crc = ~0u;
    for (const uint8_t *p = data; size--; p++) {
        crc ^= *p;
        for (int i = 0; i < 8; i++) {
            crc = crc >> 1 ^ (0xEDB88320u & -(crc & 1));
        }
    }
    return ~crc;
}
