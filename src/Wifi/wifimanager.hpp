#include <Arduino.h>
#if defined(ESP8266)
#include <ESPAsyncTCP.h>
#include <ESP8266WiFi.h>
#elif defined(ESP32)
#include <AsyncTCP.h>
#include <WiFi.h>
#endif
#include "config/config_handler.hpp"
#include "../Webserial/webserial.hpp"

#ifndef WIFIMANAGER_H
#define WIFIMANAGER_H

#define FORMAT_LITTLEFS_IF_FAILED true

typedef struct {
    String SSID;  //stream url
    String PASS; //stations name
    String IP;
    String Subnet;
    String Gateway;
    String DNS; 
    String ConfigMode = "dhcp";
    String Hostname = "";
} WIFICreds;


#define WIFIconfigFilePath "/wifi_config.txt"

// How long a single connection attempt is given to succeed before it is
// considered failed. Real routers/DHCP servers can need well over 5s under
// load, weak signal or busy channels, so this must not be too tight.
#define WIFI_CONNECT_TIMEOUT_MS 20000UL
// Number of connection attempts tried against the stored credentials before
// falling back to the captive portal.
#define WIFI_MAX_CONNECT_ATTEMPTS 3
// Once the captive portal is active, retry the stored credentials on this
// interval so the device can recover on its own once the network is back.
#define WIFI_PORTAL_RETRY_INTERVAL_MS 60000UL

class WIFIManagerClass
{
    private:
        AsyncWebServer *_WebServer;
        WIFICreds _wificredentials;

        bool connecting = false;
        bool captiveportalactive = false;
        bool _portalRouteRegistered = false;
        bool connected = false;
        unsigned long interval = 10000;
        unsigned long _lastConnectionTry = 0;
        unsigned long _lastPortalRetry = 0;
        int _connectionAttempts = 0;
        unsigned long _lastMqttupdate = 0;

        // Timer variables
        unsigned long previousMillis = 0;
      
        #ifndef PMCOMMONNOMQTT
        void setupMQTT();
        bool mqttsetup = false;
        #endif
        
        bool initWiFi();

    public:
        void Setup(bool autoconnect = true);
        void Begin();
        bool Connect();
        void StartCaptivePortal();

        void Disconnect();
        void Loop();
        void DisplayInfo();
        bool IsConnected();
        unsigned long LastConnectionTry();
        void LoadConfig();
        void SaveConfig();
        IPAddress GetIP();

        String captivePortalRedirector(AsyncWebServerRequest *request);
        String handlePOSTrequest(AsyncWebServerRequest *request);
        String handleWifManagerRoot(AsyncWebServerRequest *request);
};

#endif