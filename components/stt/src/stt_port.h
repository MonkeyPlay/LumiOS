// What the recogniser needs from the platform. stt_port_esp.cpp is for the toy,
// host/stt_port_host.cpp for tests on a computer.
#pragma once

#include <cstddef>
#include <cstdint>

namespace speech::port
{

    enum class Memory
    {
        Sram,
        Dma, // internal and usable by the SD card driver
        Psram,
    };

    // 64 byte aligned, nullptr if there is no such block
    void *Alloc(Memory memory, size_t size);
    void Free(void *buffer);

    // Binary semaphore
    struct Semaphore;
    Semaphore *CreateSemaphore(void);
    void DeleteSemaphore(Semaphore *semaphore);
    void Give(Semaphore *semaphore);
    void Take(Semaphore *semaphore);

    struct Task;
    // core -1: the core the caller is not running on
    Task *StartTask(void (*function)(void *), void *argument, const char *name, size_t stack_bytes, int priority, int core);
    // Waits until the function has returned, then releases the task including its stack
    void JoinTask(Task *task);
    size_t TaskStackFree(const Task *task);

    int64_t NowUs(void);
    // Lets lower-priority tasks on this core run, so that long work does not starve them
    void Yield(void);

    struct Mapping;
    enum class MapResult
    {
        Ok,
        NotFound,
        TooSmall,
        Failed,
    };
    // Maps the first size bytes of a data partition
    MapResult MapPartition(const char *label, size_t size, Mapping **mapping, const uint8_t **data);
    void Unmap(Mapping *mapping);

} // namespace speech::port
