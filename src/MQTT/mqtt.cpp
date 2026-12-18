#include "mqtt.hpp"
#include "../pmCommonLib.hpp"

static bool isRealBroker(const String &broker)
{
    return broker != "" && broker != "dummy";
}

static bool sameConfig(const MQTTCreds &a, const MQTTCreds &b)
{
    return a.Broker == b.Broker && a.Port == b.Port && a.User == b.User && a.Pass == b.Pass &&
           a.DeviceName == b.DeviceName && a.ManuFacturer == b.ManuFacturer && a.Model == b.Model &&
           a.AllowChanges == b.AllowChanges;
}

static uint16_t brokerPort(const String &port)
{
    long value = port.toInt();
    return (value > 0 && value <= 65535) ? (uint16_t)value : 1883;
}

MQTTConnectorClass::~MQTTConnectorClass()
{
    // Clean up MQTT client
    if(_mqttClient != nullptr)
    {
        delete _mqttClient;
        _mqttClient = nullptr;
    }

    // Clean up dynamically allocated WiFi client
    if(_wifiClientmqtt != nullptr)
    {
        delete _wifiClientmqtt;
        _wifiClientmqtt = nullptr;
    }

    // Clean up task list and all pending messages
    if(Tasks != nullptr)
    {
        // Delete all pending messages
        for(auto it = Tasks->begin(); it != Tasks->end(); ++it)
        {
            delete *it;
        }
        delete Tasks;
        Tasks = nullptr;
    }
}

MQTTCreds MQTTConnectorClass::currentConfig()
{
    pmLockGuard queue(_queueLock);
    return _pendingValid ? _pendingcredentials : _mqttcredentials;
}

void MQTTConnectorClass::changeConfig(const MQTTCreds &creds)
{
    {
        pmLockGuard queue(_queueLock);

        if(sameConfig(creds, _pendingValid ? _pendingcredentials : _mqttcredentials))
            return;

        _pendingcredentials = creds;
        _pendingValid = true;
    }

    saveConfig(creds);
}

void MQTTConnectorClass::saveConfig(const MQTTCreds &creds)
{
    JsonDocument data;
    data["Broker"] = creds.Broker;
    data["Port"] = creds.Port;
    data["User"] = creds.User;
    data["Pass"] = creds.Pass;
    data["DeviceName"] = creds.DeviceName;
    data["ManuFacturer"] = creds.ManuFacturer;
    data["Model"] = creds.Model;
    data["AllowChanges"] = creds.AllowChanges;
    pmCommonLib.ConfigHandler.SaveConfigFile(MQTTconfigFilePath, data);
}

String MQTTConnectorClass::mqtt_config_page(AsyncWebServerRequest *request) {
    MQTTCreds creds = currentConfig();

    String status = "not configured";
    if(isRealBroker(creds.Broker))
        status = _active ? "connected" : "not connected";

    String html = "<p class='muted'>Status: " + status + "</p>";
    html += pmConfigHandler::FormStart("mqtt");
    html += pmConfigHandler::TextField("broker", "Broker", creds.Broker);
    html += pmConfigHandler::TextField("port", "Port", creds.Port, "number");
    html += pmConfigHandler::TextField("user", "User", creds.User);
    html += pmConfigHandler::TextField("pass", "Password", "", "password", "Leave empty to keep the current password.");
    html += pmConfigHandler::TextField("manufacturer", "Manufacturer", creds.ManuFacturer);
    html += pmConfigHandler::TextField("model", "Model", creds.Model);
    html += pmConfigHandler::FormEnd();

    return html;
}

String MQTTConnectorClass::mqtt_config_page_POST(AsyncWebServerRequest *request)
{
    MQTTCreds creds = currentConfig();

    if(!creds.AllowChanges)
        return pmConfigHandler::Notice("The MQTT settings of this device are fixed by its firmware.", true) + mqtt_config_page(request);

    int params = request->params();
    for(int i=0;i<params;i++)
    {
        const AsyncWebParameter* p = request->getParam(i);
        if(!p->isPost())
            continue;

        if (p->name() == "broker") {
            creds.Broker = p->value();
            creds.Broker.trim();
        }

        if (p->name() == "port")
            creds.Port = p->value();

        if (p->name() == "user")
            creds.User = p->value();

        if (p->name() == "pass" && p->value() != "")
            creds.Pass = p->value();

        if (p->name() == "manufacturer")
            creds.ManuFacturer = p->value();

        if (p->name() == "model")
            creds.Model = p->value();
    }

    pmLogging.LogLn("MQTT settings saved, broker: " + creds.Broker + ":" + creds.Port);

    // Loop() picks the new settings up and reconnects.
    changeConfig(creds);

    return pmConfigHandler::Notice("MQTT settings saved.") + mqtt_config_page(request);
}

void MQTTConnectorClass::default_callback(char* topic, uint8_t* payload, unsigned int length) {

    String msg;
    for (unsigned int i = 0; i < length; i++) {
        char tmp = char(payload[i]);
        msg += tmp;
    }
    pmLogging.LogLn(msg);
}

void MQTTConnectorClass::Setup(std::function<void(char*, uint8_t*, unsigned int)> callback)
{
    if(_setup)
        return;

    JsonDocument doc = pmCommonLib.ConfigHandler.LoadConfigFile(MQTTconfigFilePath);

    if(doc["Broker"].is<String>())
    {
        pmLogging.LogLn("Reading MQTT config-file!");
        _mqttcredentials.Broker = doc["Broker"].as<String>();
        _mqttcredentials.Port = doc["Port"].as<String>();
        _mqttcredentials.User = doc["User"].as<String>();
        _mqttcredentials.Pass = doc["Pass"].as<String>();
        _mqttcredentials.DeviceName = doc["DeviceName"].as<String>();
        _mqttcredentials.ManuFacturer = doc["ManuFacturer"].as<String>();
        _mqttcredentials.Model = doc["Model"].as<String>();

        pmLogging.LogLn("Broker: " + _mqttcredentials.Broker);
        pmLogging.LogLn("Port: " + _mqttcredentials.Port);
    }
    else
    {
        _mqttcredentials.Broker = "dummy";
        _mqttcredentials.Port = "1883";
        _mqttcredentials.User = "";
        _mqttcredentials.Pass = "";
        _mqttcredentials.DeviceName = WiFi.getHostname();
        _mqttcredentials.ManuFacturer = "Patrick Mortara";
        _mqttcredentials.Model = "v1";

    }

    _mqttcredentials.callback = callback;
    _configured = isRealBroker(_mqttcredentials.Broker);

    _wifiClientmqtt = new WiFiClient();
    _mqttClient = new PubSubClient(_mqttcredentials.Broker.c_str(), brokerPort(_mqttcredentials.Port), *_wifiClientmqtt);
    _mqttClient->setBufferSize(4096);
    _mqttClient->setSocketTimeout(MQTT_SOCKET_TIMEOUT_S);

    if(callback != NULL)
        _mqttClient->setCallback(_mqttcredentials.callback);
    else
    {
        MQTTCallBackFunction f1 = std::bind(&MQTTConnectorClass::default_callback, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3);
        _mqttClient->setCallback(f1);
    }

    Tasks = new std::list<MQTTMessages *>();
    _lastConnectAttempt = millis();
    _setup = true;
}

void MQTTConnectorClass::Begin()
{
    if(pmCommonLib.WebServer.IsSetup())
    {
        ConfigHTTPRegisterFunction f1 = std::bind(&MQTTConnectorClass::mqtt_config_page, this, std::placeholders::_1);
        ConfigHTTPRegisterFunction f2 = std::bind(&MQTTConnectorClass::mqtt_config_page_POST, this, std::placeholders::_1);
        pmCommonLib.ConfigHandler.RegisterConfigPage("mqtt", f1, f2, "MQTT");
    }
}

void MQTTConnectorClass::ConfigureCallback(std::function<void(char*, uint8_t*, unsigned int)> callback)
{
    pmLockGuard client(_clientLock);

    _mqttcredentials.callback = callback;

    if(_mqttClient != nullptr)
        _mqttClient->setCallback(_mqttcredentials.callback);
}

bool MQTTConnectorClass::IsSetup()
{
    return _setup;
}

void MQTTConnectorClass::ConfigureDevice(String devicename, String manufacturer, String model)
{
    MQTTCreds creds = currentConfig();
    creds.DeviceName = devicename;
    creds.ManuFacturer = manufacturer;
    creds.Model = model;

    // Only writes to flash if something really changed.
    changeConfig(creds);
}

void MQTTConnectorClass::Configure(String broker, int port, String user, String password, String devicename, String manufacturer, String model, bool allowchanges)
{
    MQTTCreds creds = currentConfig();
    creds.Broker = broker;
    creds.Port = String(port);
    creds.User = user;
    creds.Pass = password;
    creds.DeviceName = devicename;
    creds.ManuFacturer = manufacturer;
    creds.Model = model;
    creds.AllowChanges = allowchanges;

    changeConfig(creds);
}

bool MQTTConnectorClass::isActive()
{
    if(WiFi.status() != WL_CONNECTED)
        _active = false;

    return _active;
}

size_t MQTTConnectorClass::QueueSize()
{
    if(Tasks == nullptr)
        return 0;

    pmLockGuard queue(_queueLock);
    return Tasks->size();
}

void MQTTConnectorClass::applyPendingConfig()
{
    {
        pmLockGuard queue(_queueLock);

        if(!_pendingValid)
            return;

        // The callback is not part of the stored settings.
        MQTTCallBackFunction callback = _mqttcredentials.callback;
        _mqttcredentials = _pendingcredentials;
        _mqttcredentials.callback = callback;
        _pendingValid = false;
    }

    pmLockGuard client(_clientLock);

    pmLogging.LogLn("MQTT settings changed, reconnecting ...");

    if(_mqttClient->connected())
        _mqttClient->disconnect();

    _mqttClient->setServer(_mqttcredentials.Broker.c_str(), brokerPort(_mqttcredentials.Port));

    _configured = isRealBroker(_mqttcredentials.Broker);
    _active = false;
    _reconnectDelay = MQTT_RECONNECT_MIN_MS;
    _lastConnectAttempt = millis() - MQTT_RECONNECT_MIN_MS;
}

void MQTTConnectorClass::Loop()
{
    if(Tasks == nullptr || _mqttClient == nullptr)
        return;

    applyPendingConfig();

    if(!_configured)
        return;

    pmLockGuard client(_clientLock);

    unsigned long now = millis();

    if(WiFi.status() != WL_CONNECTED)
    {
        _active = false;
        return;
    }

    // The broker or the network can drop the connection at any time.
    if(_active && !_mqttClient->connected())
    {
        pmLogging.LogLn("MQTT connection lost, state: " + String(_mqttClient->state()));
        _active = false;
        _reconnectDelay = MQTT_RECONNECT_MIN_MS;
        _lastConnectAttempt = now - MQTT_RECONNECT_MIN_MS;
    }

    if(!_active)
    {
        if(now - _lastConnectAttempt < _reconnectDelay)
            return;

        if(!Connect())
            return;
    }

    _mqttClient->loop();

    sendQueued();
}

void MQTTConnectorClass::sendQueued()
{
    // Called with _clientLock held.
    unsigned long start = millis();

    if(_sendPaused)
    {
        if(start - _sendFailedAt < 1000UL)
            return;

        _sendPaused = false;
    }

    for(int i = 0; i < MQTT_MAX_SEND_PER_LOOP; i++)
    {
        MQTTMessages *msg = nullptr;
        {
            pmLockGuard queue(_queueLock);

            if(Tasks->empty())
                return;

            msg = Tasks->front();
            Tasks->pop_front();
        }

        if(!SendPayload(msg->payload, msg->topic, msg->Retain))
        {
            // Still connected: the broker or the client refuses this message,
            // for example because it is too large. Do not let it block
            // everything behind it forever.
            if(_active)
                msg->Attempts++;

            if(msg->Attempts >= MQTT_MAX_SEND_ATTEMPTS)
            {
                pmLogging.LogLn("MQTT message dropped after " + String(msg->Attempts) + " attempts: " + msg->topic + " (" + String(msg->payload.length()) + " bytes)");
                delete msg;
            }
            else
            {
                pmLockGuard queue(_queueLock);
                Tasks->push_front(msg);
            }

            _sendPaused = true;
            _sendFailedAt = millis();
            return;
        }

        delete msg;

        // Leave time for the rest of the caller's loop.
        if(millis() - start > 50UL)
            return;
    }
}

bool MQTTConnectorClass::Connect()
{
    pmLockGuard client(_clientLock);

    _lastConnectAttempt = millis();
    _active = false;

    if(_mqttClient == nullptr || !_configured || WiFi.status() != WL_CONNECTED)
        return false;

    pmLogging.LogLn("Connecting to MQTT broker " + _mqttcredentials.Broker + ":" + String(brokerPort(_mqttcredentials.Port)) + " ...");

    if(_wifiClientmqtt == NULL)
    {
        _wifiClientmqtt = new WiFiClient();
        _mqttClient->setClient(*_wifiClientmqtt);
    }

    // connect() does nothing while the client believes it is still connected,
    // so a stale connection has to go first.
    if(_mqttClient->connected())
        _mqttClient->disconnect();
    else
        _wifiClientmqtt->stop();

    String id = _mqttcredentials.DeviceName;
    if(id == "")
        id = WiFi.macAddress();

    bool ok = false;
    if(_mqttcredentials.User != "")
        ok = _mqttClient->connect(id.c_str(), _mqttcredentials.User.c_str(), _mqttcredentials.Pass.c_str());
    else
        ok = _mqttClient->connect(id.c_str());

    if(!ok)
    {
        pmLogging.LogLn("Could not connect to MQTT broker, state: " + String(_mqttClient->state()) + ", next attempt in " + String(_reconnectDelay / 1000UL) + " s");

        _reconnectDelay *= 2;
        if(_reconnectDelay > MQTT_RECONNECT_MAX_MS)
            _reconnectDelay = MQTT_RECONNECT_MAX_MS;

        return false;
    }

    pmLogging.LogLn("Successfully connected to MQTT broker!");

    _reconnectDelay = MQTT_RECONNECT_MIN_MS;
    _sendPaused = false;

    // The broker forgets the subscriptions of a clean session.
    _mqttClient->subscribe("motd");
    for(const String &topic : _subscriptions)
        _mqttClient->subscribe(topic.c_str());

    _active = true;

    return true;
}

void MQTTConnectorClass::Subscribe(const String &topic)
{
    if(topic == "" || _mqttClient == nullptr)
        return;

    pmLockGuard client(_clientLock);

    bool known = false;
    for(const String &existing : _subscriptions)
    {
        if(existing == topic)
        {
            known = true;
            break;
        }
    }

    if(!known)
        _subscriptions.push_back(topic);

    if(_active)
        _mqttClient->subscribe(topic.c_str());
}

bool MQTTConnectorClass::setupEntity(const char *type, MQTTClassType classtype, const String &topic, const String &component, const String &deviceclass, const String &icon, bool command, std::function<void(JsonDocument &)> extra)
{
    if(!_active)
        return false;

    String header = "homeassistant/" + String(type) + "/" + _mqttcredentials.DeviceName + "_" + component;

    String config_topic = header + "_" + topic + "/config";
    String name = _mqttcredentials.DeviceName + "_" + component + "_" + topic;

    pmLogging.LogLn("Configuring " + String(type) + " " + config_topic);

    JsonDocument root;

    if(deviceclass != "")
        root["device_class"] = deviceclass;

    root["name"] = name;

    if(icon != "")
        root["icon"] = icon;

    root["value_template"] = "{{ value_json." + topic + "}}";
    root["unique_id"] = name;
    root["state_topic"] = header + "/state";

    if(command)
    {
        root["command_topic"] = header + "/" + topic;
        Subscribe(header + "/" + topic);
    }

    root["entity_category"] = "diagnostic";

    if(extra)
        extra(root);

    JsonObject devobj = root["dev"].to<JsonObject>();
    JsonArray deviceids = devobj["ids"].to<JsonArray>();
    deviceids.add(_mqttcredentials.DeviceName);

    devobj["name"] = _mqttcredentials.DeviceName;
    devobj["manufacturer"] = _mqttcredentials.ManuFacturer;
    devobj["model"] = _mqttcredentials.Model;

    PublishMessage(root, component, true, config_topic, classtype);

    return true;
}

bool MQTTConnectorClass::SetupSensor(String topic, String component, String deviceclass, String unit, String icon)
{
    return setupEntity("sensor", SENSOR, topic, component, deviceclass, icon, false, [&unit](JsonDocument &root) {
        if(unit != "")
            root["unit_of_measurement"] = unit;
    });
}

bool MQTTConnectorClass::SetupSwitch(String topic, String component, String deviceclass, String icon)
{
    return setupEntity("switch", SWITCH, topic, component, deviceclass, icon, true);
}

bool MQTTConnectorClass::SetupSelect(String topic, String component, String deviceclass, String icon, std::vector<String> options)
{
    return setupEntity("select", SELECT, topic, component, deviceclass, icon, true, [&options](JsonDocument &root) {
        JsonArray optionobj = root["options"].to<JsonArray>();
        for(std::size_t i=0;i<options.size();i++)
        {
            optionobj.add(options[i]);
        }
    });
}

bool MQTTConnectorClass::SetupButton(String topic, String component, String deviceclass, String icon)
{
    return setupEntity("button", BUTTON, topic, component, deviceclass, icon, true);
}

bool MQTTConnectorClass::SetupText(String topic, String component, String deviceclass, String icon)
{
    return setupEntity("text", TEXT, topic, component, deviceclass, icon, true);
}

bool MQTTConnectorClass::SendPayload(String payload, String topic, bool retain)
{
    if(!_active || _mqttClient == nullptr)
        return false;

    pmLockGuard client(_clientLock);

    if(!_mqttClient->publish(topic.c_str(), payload.c_str(), retain))
    {
        pmLogging.LogLn("Error publishing to " + topic + ", state: " + String(_mqttClient->state()));

        if(!_mqttClient->connected())
        {
            pmLogging.LogLn("MQTT connection lost ...");
            _active = false;
        }

        return false;
    }

    return true;
}

void MQTTConnectorClass::enqueue(MQTTMessages *msg)
{
    uint32_t dropped = 0;

    {
        pmLockGuard queue(_queueLock);

        // While there is no connection only the latest message per topic is
        // of any use once the broker is back.
        if(!_active)
        {
            for(MQTTMessages *queued : *Tasks)
            {
                if(queued->topic == msg->topic)
                {
                    queued->payload = msg->payload;
                    queued->Retain = msg->Retain;
                    queued->Attempts = 0;
                    delete msg;
                    return;
                }
            }
        }

        if(Tasks->size() >= MQTT_MAX_QUEUE)
        {
            // Retained messages (the Home Assistant configuration) are kept in
            // favour of plain state updates.
            auto victim = Tasks->begin();
            while(victim != Tasks->end() && (*victim)->Retain)
                ++victim;

            if(victim == Tasks->end())
            {
                if(!msg->Retain)
                {
                    delete msg;
                    msg = nullptr;
                }
                else
                {
                    victim = Tasks->begin();
                }
            }

            if(victim != Tasks->end())
            {
                delete *victim;
                Tasks->erase(victim);
            }

            dropped = ++_dropped;
        }

        if(msg != nullptr)
            Tasks->push_back(msg);
    }

    if(dropped == 1 || (dropped > 0 && dropped % 100 == 0))
        pmLogging.LogLn("MQTT queue is full, " + String(dropped) + " message(s) dropped so far");
}

void MQTTConnectorClass::PublishMessage(JsonDocument root, String component, bool retain, String topic, MQTTClassType sensor)
{
    // Without a broker nobody will ever fetch the message.
    if(root.isNull() || Tasks == nullptr || !_configured)
        return;

    String msg;
    size_t size = serializeJson(root, msg);

    if(size == 0)
        return;

    if(size > 1024)
        pmLogging.LogLn("Size : " + String(size));

    if(topic == "")
    {
        String typ = "sensor";
        if(sensor == SWITCH)
            typ = "switch";
        else if(sensor == SELECT)
            typ = "select";
        else if(sensor == BUTTON)
            typ = "button";
        else if(sensor == TEXT)
            typ = "text";

        topic = "homeassistant/" + typ + "/" + _mqttcredentials.DeviceName + "_" + component + "/state";
    }

    MQTTMessages *bt = new MQTTMessages();
    bt->payload = msg;
    bt->component = component;
    bt->topic = topic;
    bt->Retain = retain;

    enqueue(bt);
}
