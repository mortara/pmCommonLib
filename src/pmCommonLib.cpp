#include "pmCommonLib.hpp"


void pmCommonLibClass::Setup(bool mqtt, bool webserial, bool ota, bool general)
{
    pmLogging.LogLn("pmCommonLib Setup");

    ConfigHandler.Setup();
    pmLogging.Setup();

    // Needs the file system: is this a start in debug mode?
    #ifdef PMCOMMONLIB_HAS_DEBUG
    Debug.Setup();
    #endif

    // Before the WiFi manager: it may open the setup access point right away.
    Security.Setup();

    if(general)
    {
        Settings.Setup();
    }

    WebServer.Setup();

    WiFiManager.Setup();

    #ifndef PMCOMMONNOWEBSERIAL
    if(webserial)
    {
        WebSerial.Setup();
    }
    #endif

    #ifndef PMCOMMONNOMQTT
    if(mqtt)
    {
        MQTTConnector.Setup(NULL);
    }
    #endif

    if(ota)
    {
        OTAHandler.Setup();
    }
}

void pmCommonLibClass::Start()
{
    pmLogging.LogLn("pmCommonLib Start");

    WebServer.Begin();
 
    if(Settings.IsSetup())
        Settings.Begin();

    ConfigHandler.Begin();

    #ifdef PMCOMMONLIB_HAS_DEBUG
    Debug.Begin();
    #endif
    WiFiManager.Begin();
    pmLogging.Begin();

    #ifndef PMCOMMONNOMQTT
    if(MQTTConnector.IsSetup())
        MQTTConnector.Begin();
    #endif

    Security.Begin();

    #ifndef PMCOMMONNOWEBSERIAL
    if(WebSerial.IsSetup())
        WebSerial.Begin(WebServer.GetServer());
    #endif
}

void pmCommonLibClass::Loop()
{
    unsigned long currentMillis = millis();
    if((currentMillis - previousMillis) < 100UL)
        return;

    previousMillis = currentMillis;

    pmLogging.Loop();
    ConfigHandler.Loop();
    WiFiManager.Loop();

    if(OTAHandler.IsSetup())
        OTAHandler.Loop();
    
    if(WebServer.IsSetup())
        WebServer.Loop();

    #ifndef PMCOMMONNOWEBSERIAL
    if(WebSerial.IsSetup())
        WebSerial.Loop();
    #endif

    #ifndef PMCOMMONNOMQTT
    if(MQTTConnector.IsSetup())
        MQTTConnector.Loop();
    #endif
 
}


pmCommonLibClass pmCommonLib;