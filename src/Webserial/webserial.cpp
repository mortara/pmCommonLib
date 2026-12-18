#include "webserial.hpp"
#include "../util/lock.hpp"

// Filled by the web server task, read by whoever calls GetInput().
static String inputString;
static pmMutex inputLock;

// Input nobody fetches must not pile up without limit.
static const size_t MaxPendingInput = 256;

void recvMsg(const uint8_t *data, size_t len)
{
    pmLockGuard guard(inputLock);

    for(size_t i = 0; i < len && inputString.length() < MaxPendingInput; i++)
        inputString += char(data[i]);
}

void WebSerialLoggerClass::Setup()
{
    Serial.println("Starting webserial server!");
    _setup = true;
}

void WebSerialLoggerClass::Begin(AsyncWebServer *_server)
{
    Serial.println("Starting webserial connection!");

    webSerial.begin(_server);
    webSerial.onMessage(recvMsg);

    running = true;
}

char WebSerialLoggerClass::GetInput()
{
    pmLockGuard guard(inputLock);

    if(inputString.length() == 0)
        return ' ';

    char c = inputString[0];
    inputString.remove(0, 1);
    return c;
}

bool WebSerialLoggerClass::IsSetup()
{
    return _setup;
}

bool WebSerialLoggerClass::IsRunning()
{
    return running;
}

void WebSerialLoggerClass::print(const char *text)
{
    if(running)
        webSerial.print(text);
}

void WebSerialLoggerClass::print(String text)
{
    if(running)
        webSerial.print(text);
}

void WebSerialLoggerClass::println(const char *text)
{
    if(running)
        webSerial.println(text);
}

void WebSerialLoggerClass::println(String text)
{
    if(running)
        webSerial.println(text);

}

void WebSerialLoggerClass::Loop()
{
    
}

void WebSerialLoggerClass::Flush()
{
    if(running)
        webSerial.flush();
}
