// Host version of the platform layer. A "partition" is a file whose path is the label.
#include "stt_port.h"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>

#include "stt_host_test.h"

namespace speech::port
{

    size_t g_allocated{0};
    int g_live_objects{0};
    int g_fail_alloc{-1};

    void *Alloc(Memory, const size_t size)
    {
        if (g_fail_alloc >= 0 && g_fail_alloc-- == 0)
        {
            return nullptr;
        }
        void *buffer{nullptr};
        if (posix_memalign(&buffer, 64, size) != 0)
        {
            return nullptr;
        }
        memset(buffer, 0xA5, size);
        g_live_objects++;
        return buffer;
    }

    void Free(void *buffer)
    {
        g_live_objects -= buffer != nullptr;
        free(buffer);
    }

    struct Semaphore
    {
        std::mutex mutex;
        std::condition_variable condition;
        bool given{false};
    };

    Semaphore *CreateSemaphore(void)
    {
        g_live_objects++;
        return new Semaphore;
    }
    void DeleteSemaphore(Semaphore *semaphore)
    {
        g_live_objects -= semaphore != nullptr;
        delete semaphore;
    }
    void Give(Semaphore *semaphore)
    {
        std::lock_guard lock(semaphore->mutex);
        semaphore->given = true;
        semaphore->condition.notify_one();
    }
    void Take(Semaphore *semaphore)
    {
        std::unique_lock lock(semaphore->mutex);
        semaphore->condition.wait(lock, [&]
                                  { return semaphore->given; });
        semaphore->given = false;
    }

    struct Task
    {
        std::thread thread;
    };

    Task *StartTask(void (*function)(void *), void *argument, const char *, size_t, int, int)
    {
        if (g_fail_alloc >= 0 && g_fail_alloc-- == 0)
        {
            return nullptr;
        }
        g_live_objects++;
        return new Task{std::thread(function, argument)};
    }
    void JoinTask(Task *task)
    {
        task->thread.join();
        g_live_objects--;
        delete task;
    }
    size_t TaskStackFree(const Task *) { return 0; }

    int64_t NowUs(void)
    {
        return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    void Yield(void) {}

    struct Mapping
    {
        uint8_t *data;
    };

    MapResult MapPartition(const char *label, const size_t size, Mapping **mapping, const uint8_t **data)
    {
        FILE *file{fopen(label, "rb")};
        if (file == nullptr)
        {
            return MapResult::NotFound;
        }
        void *buffer{nullptr};
        if (posix_memalign(&buffer, 65536, size) != 0)
        {
            fclose(file);
            return MapResult::Failed;
        }
        const size_t n{fread(buffer, 1, size, file)};
        fclose(file);
        if (n != size)
        {
            free(buffer);
            return MapResult::TooSmall;
        }
        g_live_objects++;
        *mapping = new Mapping{static_cast<uint8_t *>(buffer)};
        *data = static_cast<uint8_t *>(buffer);
        return MapResult::Ok;
    }
    void Unmap(Mapping *mapping)
    {
        g_live_objects--;
        free(mapping->data);
        delete mapping;
    }

} // namespace speech::port
