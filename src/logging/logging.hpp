#include "Arduino.h"
#include "ESPAsyncWebServer.h"
#include "../util/lock.hpp"

#ifndef LOGGING_H
#define LOGGING_H

// Number of past boot-logs kept on flash. log0.txt is always the current
// boot, higher numbers are older boots, shifted up on every rotation.
#define LOGFILE_COUNT 5
// Cap on a single boot-log's size so runaway logging can't fill the flash.
#define LOGFILE_MAX_SIZE 32768UL
// Once the library loop is running, log lines are collected in RAM and
// written to the logfile in one go, at the latest after this time.
#define LOGFILE_FLUSH_INTERVAL_MS 1000UL
// Upper limit for the collected lines. Whatever does not fit is dropped
// from the logfile (serial and WebSerial still get it).
#define LOGFILE_BUFFER_MAX 4096U

class pmLoggingClass
{
    private:
        // _lock guards the outputs and the RAM buffer and is only held for a
        // short time. _fileLock guards the logfiles; flash writes are slow, so
        // it is never taken by Log() once buffering is active.
        pmMutex _lock;
        pmMutex _fileLock;

        bool _fileLoggingReady = false;
        bool _buffered = false;
        bool _atLineStart = true;
        size_t _currentLogFileSize = 0;
        String _pending;
        unsigned long _lastFlush = 0;

        String logFileName(int index);
        void rotateLogFiles();
        void writeToLogFile(const char *text, bool newline);

    public:
        void Log(String text, bool newline = false, bool towebserial = true, bool toserial = true);
        void LogLn(String text, bool towebserial = true, bool toserial = true);

        void Log(const char *text, bool newline = false, bool towebserial = true, bool toserial = true);
        void LogLn(const char *text, bool towebserial = true, bool toserial = true);

        void LogLn();

        void Setup();
        void Begin();
        void Loop();

        // Writes the collected log lines to the logfile. Call it before a
        // restart so the last lines are not lost.
        void Flush();

        String handleLogsRoot(AsyncWebServerRequest *request);
        String handleLogsPost(AsyncWebServerRequest *request);
};

extern pmLoggingClass pmLogging;

#endif
