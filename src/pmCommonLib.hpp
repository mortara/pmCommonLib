#include <Arduino.h>
#include "logging/logging.hpp"
#include "config/config_handler.hpp"
#include "settings/settings.hpp"
#include "OTA/ota_handler.hpp"
#include "WiFi/wifimanager.hpp"
#include "I2C/i2cdevice.hpp"
#include "I2C/i2cscanner.hpp"

#ifndef PMCOMMONNOMQTT
#include "MQTT/mqtt.hpp"
#endif

#ifndef PMCOMMONNOWEBSERIAL
#include "Webserial/webserial.hpp"
#endif

#include "Webserver/webserver.hpp"
#include "security/security.hpp"

#if defined(ESP32)
#include "debug/debug.hpp"
#endif

#ifndef PMCOMMONLIB_H
#define PMCOMMONLIB_H

// Lets applications check at compile time what this version offers.
#define PMCOMMONLIB_VERSION_MAJOR 1
#define PMCOMMONLIB_VERSION_MINOR 2
#define PMCOMMONLIB_HAS_SECURITY 1

// The debug page (pmCommonLib.Debug) exists on the ESP32 only
#if defined(ESP32)
#define PMCOMMONLIB_HAS_DEBUG 1
#endif

class pmCommonLibClass
{
    private:
        unsigned long previousMillis = 0;
    public:
        pmConfigHandler ConfigHandler;
        pmSettingsClass Settings;
        pmSecurityClass Security;

        #ifdef PMCOMMONLIB_HAS_DEBUG
        pmDebugClass Debug;
        #endif

        #ifndef PMCOMMONNOMQTT
        MQTTConnectorClass MQTTConnector;
        #endif

        #ifndef PMCOMMONNOWEBSERIAL
        WebSerialLoggerClass WebSerial;
        #endif

        WebServerClass WebServer;
        WIFIManagerClass WiFiManager;
        OTAHandlerClass OTAHandler;

        void Setup(bool mqtt = true, bool webserial = true, bool ota = true, bool general = true);
        void Start();
        void Loop();
};

extern pmCommonLibClass pmCommonLib;

#endif