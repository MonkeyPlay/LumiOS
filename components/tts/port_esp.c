#include "port.h"

#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"

void *tts_port_alloc(size_t size)
{
    return heap_caps_aligned_alloc(16, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void tts_port_free(void *ptr)
{
    heap_caps_free(ptr);
}

void *tts_port_alloc_io(size_t size)
{
    return heap_caps_malloc(size, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
}

void tts_port_free_io(void *ptr)
{
    heap_caps_free(ptr);
}

const void *tts_port_map(const char *label, size_t *size, uint32_t *handle)
{
    const esp_partition_t *part =
        esp_partition_find_first(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, label);
    const void *ptr = NULL;
    esp_partition_mmap_handle_t map = 0;
    if (!part || esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &ptr, &map) != ESP_OK) {
        return NULL;
    }
    *size = part->size;
    *handle = map;
    return ptr;
}

void tts_port_unmap(uint32_t handle)
{
    esp_partition_munmap(handle);
}

uint32_t tts_port_crc32(const void *data, size_t size)
{
    return esp_rom_crc32_le(0, data, size);
}
