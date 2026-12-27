#pragma once

#if defined(__APPLE__)
#include <dispatch/dispatch.h>
#elif defined(_WIN32)
#include <climits>
#include <windows.h>
#else
#include <errno.h>
#include <semaphore.h>
#endif

namespace batteur::plugin {

/// Lightweight real-time-safe counting semaphore (no mutex in post()).
class RtSemaphore {
public:
#if defined(__APPLE__)
    RtSemaphore()
        : sem_(dispatch_semaphore_create(0))
    {
    }
    ~RtSemaphore()
    {
        // ARC is off in C++17; dispatch_release balances dispatch_semaphore_create.
        if (sem_)
            dispatch_release(sem_);
    }
    void post() noexcept { dispatch_semaphore_signal(sem_); }
    void wait() noexcept { dispatch_semaphore_wait(sem_, DISPATCH_TIME_FOREVER); }
#elif defined(_WIN32)
    RtSemaphore()
        : sem_(CreateSemaphoreW(nullptr, 0, LONG_MAX, nullptr))
    {
    }
    ~RtSemaphore()
    {
        if (sem_)
            CloseHandle(sem_);
    }
    void post() noexcept { ReleaseSemaphore(sem_, 1, nullptr); }
    void wait() noexcept { WaitForSingleObject(sem_, INFINITE); }
#else
    RtSemaphore()
    {
        sem_init(&sem_, 0, 0);
    }
    ~RtSemaphore()
    {
        sem_destroy(&sem_);
    }
    void post() noexcept { sem_post(&sem_); }
    void wait() noexcept
    {
        while (sem_wait(&sem_) == -1 && errno == EINTR) {
        }
    }
#endif

    RtSemaphore(const RtSemaphore&) = delete;
    RtSemaphore& operator=(const RtSemaphore&) = delete;

private:
#if defined(__APPLE__)
    dispatch_semaphore_t sem_ = nullptr;
#elif defined(_WIN32)
    HANDLE sem_ = nullptr;
#else
    sem_t sem_ {};
#endif
};

} // namespace batteur::plugin
