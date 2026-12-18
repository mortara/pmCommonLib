#include <Arduino.h>
#include "PubSubClient.h"
#if defined(ESP8266)
#include "ESP8266WiFi.h"
#elif defined(ESP32)
#include "WiFi.h"
#endif
#include <WiFiClient.h>
#include <ArduinoJson.h>
#include <atomic>
#include <functional>
#include <list>
#include <vector>
#include "ESPAsyncWebServer.h"
#include "../util/lock.hpp"

#ifndef MQTTCONNECTOR_H
#define MQTTCONNECTOR_H

// Messages waiting to be sent. When the queue is full the oldest state
// message is dropped, so an unreachable broker cannot eat up the heap.
#ifndef MQTT_MAX_QUEUE
#if defined(ESP8266)
#define MQTT_MAX_QUEUE 32
#else
#define MQTT_MAX_QUEUE 128
#endif
#endif

// Messages sent per Loop() call at most.
#ifndef MQTT_MAX_SEND_PER_LOOP
#define MQTT_MAX_SEND_PER_LOOP 8
#endif

// A message the broker keeps refusing is dropped after this many attempts.
#define MQTT_MAX_SEND_ATTEMPTS 3

// Pause between connection attempts; doubles after every failure.
#define MQTT_RECONNECT_MIN_MS 5000UL
#define MQTT_RECONNECT_MAX_MS 60000UL

// Seconds to wait for the broker's answer. Connecting blocks the calling
// task for that long, so keep it short.
#define MQTT_SOCKET_TIMEOUT_S 5

enum MQTTClassType {
    SENSOR,
    SWITCH,
    SELECT,
    BUTTON,
    TEXT
  };

struct MQTTMessages
{
    String payload;
    String component;
    String topic;
    bool Retain = false;
    uint8_t Attempts = 0;
};

typedef std::function<void(char*, uint8_t*, unsigned int)> MQTTCallBackFunction;

typedef struct {
    String DeviceName;
    String ManuFacturer;
    String Model;
    String Broker;
    String Port; //stations name
    String User;
    String Pass;
    bool changed = false;
    bool AllowChanges = true;
    MQTTCallBackFunction callback;
} MQTTCreds;

#define MQTTconfigFilePath "/mqtt_config.txt"

class MQTTConnectorClass
{
    private:
        WiFiClient *_wifiClientmqtt = nullptr;
        PubSubClient *_mqttClient = nullptr;

        MQTTCreds _mqttcredentials;

        // Changed settings wait here until Loop() applies them, so the client
        // is never reconfigured while another task is using it.
        MQTTCreds _pendingcredentials;
        bool _pendingValid = false;

        // _queueLock guards Tasks and the settings and is only held for a
        // moment. _clientLock guards the MQTT client and can be held for
        // seconds while connecting. Never take _clientLock while holding
        // _queueLock.
        pmMutex _queueLock;
        pmMutex _clientLock;

        std::atomic<bool> _active{false};
        // false as long as no real broker is entered
        std::atomic<bool> _configured{false};

        unsigned long _lastConnectAttempt = 0;
        unsigned long _reconnectDelay = MQTT_RECONNECT_MIN_MS;
        bool _sendPaused = false;
        unsigned long _sendFailedAt = 0;
        uint32_t _dropped = 0;

        // Topics to subscribe again after every reconnect.
        std::vector<String> _subscriptions;

        bool _setup = false;

        void saveConfig(const MQTTCreds &creds);
        MQTTCreds currentConfig();
        void changeConfig(const MQTTCreds &creds);
        void applyPendingConfig();
        void enqueue(MQTTMessages *msg);
        void sendQueued();
        bool setupEntity(const char *type, MQTTClassType classtype, const String &topic, const String &component, const String &deviceclass, const String &icon, bool command, std::function<void(JsonDocument &)> extra = nullptr);

    public:
        ~MQTTConnectorClass();
        void Setup(MQTTCallBackFunction callback = NULL);
        void Begin();
        void ConfigureCallback(MQTTCallBackFunction callback);
        void ConfigureDevice(String devicename, String manufacturer, String model);
        void Configure(String broker, int port, String user, String password, String devicename, String manufacturer, String model, bool allowchanges = true);
        void Loop();
        void PublishMessage(JsonDocument msg, String component, bool retain = false, String topic = "", MQTTClassType type = SENSOR);
        bool SendPayload(String msg, String topic, bool retain = false);
        bool isActive();
        bool IsSetup();
        bool SetupSensor(String topic, String component, String deviceclass = "", String unit = "", String icon = "");
        bool SetupSwitch(String topic, String component, String deviceclass, String icon);
        bool SetupSelect(String topic, String component, String deviceclass, String icon, std::vector<String> options);
        bool SetupButton(String topic, String component, String deviceclass, String icon);
        bool SetupText(String topic, String component, String deviceclass, String icon);

        // Drops the current connection, if any, and connects again.
        bool Connect();

        // Subscribes to a topic and keeps the subscription across reconnects.
        void Subscribe(const String &topic);

        // Number of messages waiting to be sent.
        size_t QueueSize();

        String mqtt_config_page(AsyncWebServerRequest *request);
        String mqtt_config_page_POST(AsyncWebServerRequest *request);
        void default_callback(char* topic, byte* payload, unsigned int length);

        // The library guards this list with a lock of its own. Reading or
        // changing it directly is only safe if everything is published from
        // the task that calls Loop(); otherwise use QueueSize().
        std::list<MQTTMessages *>* Tasks = nullptr;

};

#endif
