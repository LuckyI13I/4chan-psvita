// Helper for worker threads with an explicit stack size.
// Vita's default pthread stack is small for TLS + JSON work.
#pragma once

#include <pthread.h>

#include <cstddef>

inline bool vita_thread_start(pthread_t *thread, void *(*entry)(void *), void *argument,
                              std::size_t stack_bytes = 1024 * 1024)
{
    pthread_attr_t attr;
    if (pthread_attr_init(&attr) != 0) {
        return false;
    }
    pthread_attr_setstacksize(&attr, stack_bytes);
    const int result = pthread_create(thread, &attr, entry, argument);
    pthread_attr_destroy(&attr);
    return result == 0;
}
