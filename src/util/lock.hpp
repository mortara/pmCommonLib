#include <Arduino.h>

#ifndef PMLOCK_H
#define PMLOCK_H

// Small recursive mutex. On the ESP32 several tasks use the library at the
// same time (the Arduino loop, the async TCP task that serves web requests
// and whatever tasks the application starts). The ESP8266 has a single
// thread, there the lock does nothing.
#if defined(ESP32)

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

class pmMutex
{
    private:
        SemaphoreHandle_t _handle = nullptr;

    public:
        pmMutex() { _handle = xSemaphoreCreateRecursiveMutex(); }
        ~pmMutex() { if(_handle != nullptr) vSemaphoreDelete(_handle); }

        pmMutex(const pmMutex &) = delete;
        pmMutex &operator=(const pmMutex &) = delete;

        void lock() { if(_handle != nullptr) xSemaphoreTakeRecursive(_handle, portMAX_DELAY); }
        void unlock() { if(_handle != nullptr) xSemaphoreGiveRecursive(_handle); }
};

#else

class pmMutex
{
    public:
        void lock() {}
        void unlock() {}
};

#endif

class pmLockGuard
{
    private:
        pmMutex &_mutex;

    public:
        explicit pmLockGuard(pmMutex &mutex) : _mutex(mutex) { _mutex.lock(); }
        ~pmLockGuard() { _mutex.unlock(); }

        pmLockGuard(const pmLockGuard &) = delete;
        pmLockGuard &operator=(const pmLockGuard &) = delete;
};

#endif
