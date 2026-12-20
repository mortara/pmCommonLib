#include "logging.hpp"
#include "LittleFS.h"
#include "pmCommonLib.hpp"


void pmLoggingClass::LogLn(String text, bool towebserial, bool toserial, bool tofile)
{
    Log(text.c_str(), true, towebserial, toserial, tofile);
}

void pmLoggingClass::Log(String text, bool newline, bool towebserial, bool toserial, bool tofile)
{
    Log(text.c_str(), newline, towebserial, toserial, tofile);
}

void pmLoggingClass::LogLn(const char *text, bool towebserial, bool toserial, bool tofile)
{
    Log(text, true, towebserial, toserial, tofile);
}

void pmLoggingClass::LogLn()
{
    Log("", true);
}

void pmLoggingClass::Log(const char *text, bool newline, bool towebserial, bool toserial, bool tofile)
{
    if(text == nullptr)
        text = "";

    bool flushNow = false;

    {
        // Several tasks log at the same time; without the lock their output
        // gets mixed up and the line bookkeeping breaks.
        pmLockGuard guard(_lock);

        #ifndef PMCOMMONNOWEBSERIAL
        if(towebserial)
        {
            if(newline)
                pmCommonLib.WebSerial.println(text);
            else
                pmCommonLib.WebSerial.print(text);
        }
        #endif

        if(toserial)
        {
            if(newline)
                Serial.println(text);
            else
                Serial.print(text);
        }

        if(tofile)
            writeToLogFile(text, newline);

        if(tofile && _fileLoggingReady && _pending.length() > 0)
        {
            // A burst of lines must not wait for the next regular flush, or
            // the buffer runs full and lines get lost.
            if(_pending.length() >= LOGFILE_BUFFER_FLUSH_AT)
                flushNow = true;

            // During startup the lines go to the logfile quickly, so a crash
            // in setup() still leaves a boot log.
            if(!_buffered && millis() - _lastFlush >= LOGFILE_BOOT_FLUSH_INTERVAL_MS)
                flushNow = true;
        }
    }

    // Flush() takes the locks in its own order, so it must run after _lock
    // is released.
    if(flushNow)
        Flush();
}

String pmLoggingClass::logFileName(int index)
{
    return "/log" + String(index) + ".txt";
}

void pmLoggingClass::rotateLogFiles()
{
    String oldest = logFileName(LOGFILE_COUNT - 1);
    if(LittleFS.exists(oldest))
        LittleFS.remove(oldest);

    for(int i = LOGFILE_COUNT - 2; i >= 0; i--)
    {
        String from = logFileName(i);
        String to = logFileName(i + 1);
        if(LittleFS.exists(from))
            LittleFS.rename(from, to);
    }
}

void pmLoggingClass::Setup()
{
    pmLockGuard files(_fileLock);

    rotateLogFiles();

    File file = LittleFS.open(logFileName(0), "w");
    if(file)
        file.close();

    pmLockGuard guard(_lock);
    _currentLogFileSize = 0;
    _atLineStart = true;
    _pending = "";
    _fileLoggingReady = true;
}

void pmLoggingClass::Loop()
{
    // From the first loop on the lines are only collected by Log(), which
    // keeps slow flash writes out of the tasks that log.
    if(!_buffered)
    {
        pmLockGuard guard(_lock);
        _buffered = true;
        _lastFlush = millis();
        return;
    }

    if(millis() - _lastFlush >= LOGFILE_FLUSH_INTERVAL_MS)
        Flush();
}

void pmLoggingClass::Flush()
{
    pmLockGuard files(_fileLock);

    String chunk;
    {
        pmLockGuard guard(_lock);
        _lastFlush = millis();
        if(_pending.length() == 0)
            return;
        chunk = std::move(_pending);
        _pending = "";
    }

    File file = LittleFS.open(logFileName(0), "a");
    if(!file)
        return;

    file.print(chunk);
    file.close();
}

void pmLoggingClass::Begin()
{
    ConfigHTTPRegisterFunction f1 = std::bind(&pmLoggingClass::handleLogsRoot, this, std::placeholders::_1);
    ConfigHTTPRegisterFunction f2 = std::bind(&pmLoggingClass::handleLogsPost, this, std::placeholders::_1);

    pmCommonLib.ConfigHandler.RegisterConfigPage("logs", f1, f2, "Logs");
}

void pmLoggingClass::writeToLogFile(const char *text, bool newline)
{
    // Called with _lock held.
    if(!_fileLoggingReady || _currentLogFileSize >= LOGFILE_MAX_SIZE)
        return;

    String line;
    if(_atLineStart)
    {
        // Make a gap in the logfile visible instead of hiding it.
        if(_dropped > 0)
            line = "[" + String(millis()) + "] " + String(_dropped) + " log line(s) dropped, buffer was full\r\n";

        line += "[" + String(millis()) + "] ";
    }

    line += text;

    if(newline)
        line += "\r\n";

    bool startsLine = _atLineStart;
    _atLineStart = newline;

    if(_pending.length() + line.length() > LOGFILE_BUFFER_MAX)
    {
        if(startsLine)
            _dropped++;
        return;
    }

    if(startsLine)
        _dropped = 0;

    _pending += line;
    _currentLogFileSize += line.length();
}

String pmLoggingClass::handleLogsRoot(AsyncWebServerRequest *request)
{
    // Show the current log including the lines that are still in RAM.
    Flush();

    pmLockGuard files(_fileLock);

    if(request->hasParam("file"))
    {
        String requestedFile = request->getParam("file")->value();
        bool valid = false;

        for(int i = 0; i < LOGFILE_COUNT; i++)
        {
            if(requestedFile == logFileName(i).substring(1))
            {
                valid = true;
                break;
            }
        }

        if(!valid)
            return pmConfigHandler::Notice("Unknown logfile.", true) + "<p><a href='/config/logs.html'>&larr; Back to logfile list</a></p>";

        File file = LittleFS.open("/" + requestedFile, "r");
        if(!file)
            return pmConfigHandler::Notice("Logfile not found.", true) + "<p><a href='/config/logs.html'>&larr; Back to logfile list</a></p>";

        String content = file.readString();
        file.close();

        return "<p><a href='/config/logs.html'>&larr; Back to logfile list</a></p><pre class='log'>" + pmConfigHandler::HtmlEscape(content) + "</pre>";
    }

    String html = "<p class='muted'>Stored boot logfiles (log0 = current/most recent):</p><ul class='list'>";
    bool any = false;

    for(int i = 0; i < LOGFILE_COUNT; i++)
    {
        String name = logFileName(i);
        if(!LittleFS.exists(name))
            continue;

        any = true;
        File file = LittleFS.open(name, "r");
        size_t size = file ? file.size() : 0;
        if(file)
            file.close();

        html += "<li><a href='/config/logs.html?file=" + name.substring(1) + "'>" + name.substring(1) + "</a><span class='muted'>" + String(size) + " bytes</span></li>";
    }

    if(!any)
        html += "<li>No logfiles stored yet.</li>";

    html += "</ul><form action='/config/logs.html' method='POST'><input type='hidden' name='action' value='clear'><div class='form-actions'><input class='btn-danger' type='submit' value='Clear all logfiles' onclick=\"return confirm('Delete all logfiles?')\"></div></form>";

    return html;
}

String pmLoggingClass::handleLogsPost(AsyncWebServerRequest *request)
{
    if(request->hasParam("action", true) && request->getParam("action", true)->value() == "clear")
    {
        {
            pmLockGuard files(_fileLock);

            for(int i = 0; i < LOGFILE_COUNT; i++)
            {
                String name = logFileName(i);
                if(LittleFS.exists(name))
                    LittleFS.remove(name);
            }

            pmLockGuard guard(_lock);
            _currentLogFileSize = 0;
            _atLineStart = true;
            _pending = "";
        }

        pmLogging.LogLn("Logfiles cleared by user");
    }

    return handleLogsRoot(request);
}


pmLoggingClass pmLogging;