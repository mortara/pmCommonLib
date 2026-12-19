#include "ota_handler.hpp"
#include "../pmCommonLib.hpp"

void OTAHandlerClass::Setup()
{
    _setup = true;
}

void OTAHandlerClass::Start()
{
    Serial.println("Startup ota handler!");
    if(!_setup)
        return;

    ArduinoOTA.onStart(std::bind(&OTAHandlerClass::onStart, this));
    ArduinoOTA.onEnd(std::bind(&OTAHandlerClass::onEnd, this));
    ArduinoOTA.onProgress([this](unsigned int progress, unsigned int total) { this->onProgress(progress, total); });
    ArduinoOTA.onError([this](ota_error_t error) { this->onError(error); });
    applyPassword();
    ArduinoOTA.begin();

    pmLogging.LogLn("OTA started");
    ota_running = true;
    ota_timer = millis();
}

bool OTAHandlerClass::IsSetup()
{
    return _setup;
}

void OTAHandlerClass::applyPassword()
{
    _securityRevision = pmCommonLib.Security.Revision();

    // Without a library password the application stays free to call
    // ArduinoOTA.setPassword() itself.
    if(!pmCommonLib.Security.Enabled())
        return;

    ArduinoOTA.setPassword(pmCommonLib.Security.Password().c_str());
}

void OTAHandlerClass::onStart()
{
    String type;
    if (ArduinoOTA.getCommand() == U_FLASH) 
    {
        type = "sketch";
    } else {  // U_FS
        type = "filesystem";
    }

    // NOTE: if updating FS this would be the place to unmount FS using FS.end()
    pmLogging.LogLn("Start updating " + type);
    pmLogging.Flush();
    OTAOnly = true;
}

void OTAHandlerClass::onEnd()
{
    pmLogging.LogLn("Done!");
    pmLogging.LogLn("Rebooting");
    pmLogging.Flush();

    delay(1000);
}

void OTAHandlerClass::onProgress(unsigned int progress, unsigned int total)
{
    if(total < 100)
        return;

    // Steps of ten: a line per percent fills the logfile and costs flash
    // writes in the middle of the update.
    int perc = (progress / (total / 100)) / 10 * 10;

    if(perc != last_perc)
    {
        String str = "Progress: " + String(perc) + "\r";
        pmLogging.LogLn(str.c_str());
        last_perc = perc;
    }
}

void OTAHandlerClass::onError(ota_error_t error)
{
    Serial.printf("Error[%u]: ", error);

    if (error == OTA_AUTH_ERROR) {
        pmLogging.LogLn("Auth Failed");
    } else if (error == OTA_BEGIN_ERROR) {
        pmLogging.LogLn("Begin Failed");
    } else if (error == OTA_CONNECT_ERROR) {
        pmLogging.LogLn("Connect Failed");
    } else if (error == OTA_RECEIVE_ERROR) {
        pmLogging.LogLn("Receive Failed");
    } else if (error == OTA_END_ERROR) {
        pmLogging.LogLn("End Failed");
    }
}

void OTAHandlerClass::Loop()
{
    if(!_setup)
        return;

    unsigned long now = millis();
   
    if(now - ota_timer > 100UL)
    {
      if(ota_running)
      {
        // The password was changed on the config page.
        if(_securityRevision != pmCommonLib.Security.Revision())
          applyPassword();

        ArduinoOTA.handle();
      }
      else
      {
        if(WiFi.isConnected())
          Start();
      }
      ota_timer = now;
    }
}