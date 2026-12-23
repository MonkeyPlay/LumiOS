#include "stt_port.h"

#include <new>

#include <esp_heap_caps.h>
#include <esp_partition.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

namespace speech::port
{

    void *Alloc(const Memory memory, const size_t size)
    {
        const uint32_t caps = memory == Memory::Psram ? MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
                              : memory == Memory::Dma ? MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA
                                                      : MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
        return heap_caps_aligned_alloc(64, size, caps);
    }

    void Free(void *buffer) { heap_caps_free(buffer); }

    static SemaphoreHandle_t Handle(Semaphore *semaphore) { return reinterpret_cast<SemaphoreHandle_t>(semaphore); }

    Semaphore *CreateSemaphore(void) { return reinterpret_cast<Semaphore *>(xSemaphoreCreateBinary()); }

    void DeleteSemaphore(Semaphore *semaphore)
    {
        if (semaphore != nullptr)
        {
            vSemaphoreDelete(Handle(semaphore));
        }
    }

    void Give(Semaphore *semaphore) { xSemaphoreGive(Handle(semaphore)); }
    void Take(Semaphore *semaphore) { xSemaphoreTake(Handle(semaphore), portMAX_DELAY); }

    struct Task
    {
        void (*function)(void *);
        void *argument;
        TaskHandle_t handle;
    };

    static void Entry(void *argument)
    {
        auto *task = static_cast<Task *>(argument);
        task->function(task->argument);
        // JoinTask() deletes this task. Deleting itself would leave the stack allocated
        // until the idle task gets to run.
        vTaskSuspend(nullptr);
    }

    Task *StartTask(void (*function)(void *), void *argument, const char *name, const size_t stack_bytes, const int priority, int core)
    {
        if (core < 0)
        {
            core = xPortGetCoreID() == 0 ? 1 : 0;
        }
        auto *task = new (std::nothrow) Task{function, argument, nullptr};
        if (task != nullptr && xTaskCreatePinnedToCore(Entry, name, stack_bytes, task, priority, &task->handle, core) != pdPASS)
        {
            delete task;
            task = nullptr;
        }
        return task;
    }

    void JoinTask(Task *task)
    {
        while (eTaskGetState(task->handle) != eSuspended)
        {
            vTaskDelay(1);
        }
        vTaskDelete(task->handle);
        delete task;
    }

    size_t TaskStackFree(const Task *task) { return uxTaskGetStackHighWaterMark(task->handle); }

    int64_t NowUs(void) { return esp_timer_get_time(); }
    void Yield(void) { vTaskDelay(1); }

    struct Mapping
    {
        esp_partition_mmap_handle_t handle;
    };

    MapResult MapPartition(const char *label, const size_t size, Mapping **mapping, const uint8_t **data)
    {
        const esp_partition_t *partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, label);
        if (partition == nullptr)
        {
            return MapResult::NotFound;
        }
        if (partition->size < size)
        {
            return MapResult::TooSmall;
        }
        auto *result = new (std::nothrow) Mapping{};
        const void *pointer = nullptr;
        if (result == nullptr || esp_partition_mmap(partition, 0, size, ESP_PARTITION_MMAP_DATA, &pointer, &result->handle) != ESP_OK)
        {
            delete result;
            return MapResult::Failed;
        }
        *mapping = result;
        *data = static_cast<const uint8_t *>(pointer);
        return MapResult::Ok;
    }

    void Unmap(Mapping *mapping)
    {
        esp_partition_munmap(mapping->handle);
        delete mapping;
    }

} // namespace speech::port
