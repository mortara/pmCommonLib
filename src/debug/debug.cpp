#if defined(ESP32)

#include "debug.hpp"
#include "debug_catalog.hpp"
#include "debug_logic.hpp"
#include "../logging/logging.hpp"
#include "LittleFS.h"

namespace
{
    const uint8_t FIRST_ADDRESS = 0x08;
    const uint8_t LAST_ADDRESS = 0x77;

    // Per call of Loop(), so that a scan does not hold up the application
    const int PROBES_PER_LOOP = 4;

    // A probe that takes this long ran into the bus timeout: nobody drives
    // the lines. After a few of them the scan gives up instead of stalling
    // the loop for every single address.
    const uint32_t SLOW_PROBE_MS = 20;
    const uint8_t SLOW_PROBES_UNTIL_ABORT = 3;

    // A device that stopped answering is asked again, but not as often
    const uint32_t RETRY_INTERVAL_MS = 3000;

    const uint32_t BLINK_INTERVAL_MS = 250;
    const size_t MAX_JOBS = 16;

    bool parseNumber(const String &text, long &value)
    {
        if(text.length() == 0 || text.length() > 12)
            return false;

        char *end = nullptr;
        value = strtol(text.c_str(), &end, 0);
        return end != nullptr && *end == '\0';
    }

    const char *stateName(pmDebugLogic::DeviceState state)
    {
        switch(state)
        {
            case pmDebugLogic::DeviceState::Found:    return "found";
            case pmDebugLogic::DeviceState::Missing:  return "missing";
            case pmDebugLogic::DeviceState::NoAnswer: return "noanswer";
            default:                                  return "unknown";
        }
    }

    void readingToJson(const pmDebug::Reading &reading, JsonObject target)
    {
        target["ok"] = reading.ok;

        if(reading.bitCount > 0)
        {
            target["bitCount"] = reading.bitCount;
            target["bits"] = reading.bits;
            return;
        }

        JsonArray values = target["values"].to<JsonArray>();
        for(const pmDebug::Value &value : reading.values)
        {
            JsonObject entry = values.add<JsonObject>();
            entry["l"] = value.label;
            entry["v"] = value.value;
            entry["u"] = value.unit;
        }
    }
}

// ---------------------------------------------------------------------------
// Registration
// ---------------------------------------------------------------------------

void pmDebugClass::loadTypes()
{
    if(_typesLoaded)
        return;

    _types = pmDebug::BuiltinTypes();
    _typesLoaded = true;
}

void pmDebugClass::AddDeviceType(const pmDebug::DeviceType &type)
{
    if(type.name == nullptr || type.read == nullptr)
        return;

    pmLockGuard guard(_lock);
    loadTypes();

    for(size_t i = _types.size(); i-- > 0;)
    {
        if(strcmp(_types[i].name, type.name) == 0)
            _types.erase(_types.begin() + i);
    }

    _types.push_back(type);
    _typesResolved = false;
}

int pmDebugClass::findType(const String &name, uint8_t address) const
{
    int byName = -1;

    for(size_t i = 0; i < _types.size(); i++)
    {
        if(name != _types[i].name)
            continue;

        if(address >= _types[i].firstAddress && address <= _types[i].lastAddress)
            return (int)i;

        if(byName < 0)
            byName = (int)i;
    }

    // The application says so, even if the address is unusual for the type
    return byName;
}

// Types may be added after the devices that use them
void pmDebugClass::resolveTypes()
{
    pmLockGuard guard(_lock);
    loadTypes();

    for(I2CDevice &device : _devices)
        device.type = device.typeName.length() > 0 ? findType(device.typeName, device.address) : -1;

    _typesResolved = true;
}

pmDebugClass::PinEntry *pmDebugClass::pinEntry(int pin)
{
    if(!pmDebugGpio::Valid(pin))
        return nullptr;

    if(_pins.size() < (size_t)pmDebugGpio::PinCount())
        _pins.resize(pmDebugGpio::PinCount());

    return &_pins[pin];
}

void pmDebugClass::claimPin(int pin)
{
    PinEntry *entry = pinEntry(pin);
    if(entry != nullptr)
        entry->ownedByDevice = true;
}

int pmDebugClass::AddI2CBus(const char *name, TwoWire &wire, int sda, int scl, uint32_t frequency)
{
    pmLockGuard guard(_lock);

    I2CBus bus;
    bus.name = name != nullptr ? name : "";
    bus.wire = &wire;
    bus.sda = sda;
    bus.scl = scl;
    bus.frequency = frequency;
    _buses.push_back(bus);

    claimPin(sda);
    claimPin(scl);

    return (int)_buses.size() - 1;
}

void pmDebugClass::AddI2CDevice(int bus, uint8_t address, const char *type, const char *name,
                                std::initializer_list<const char *> labels, std::function<void()> prepare)
{
    pmLockGuard guard(_lock);

    if(bus < 0 || bus >= (int)_buses.size())
    {
        pmLogging.LogLn("Debug: device ignored, there is no I2C bus " + String(bus));
        return;
    }

    if(address < FIRST_ADDRESS || address > LAST_ADDRESS)
    {
        pmLogging.LogLn("Debug: device ignored, " + String(address) + " is no usable I2C address");
        return;
    }

    if(findDevice(bus, address) != nullptr)
    {
        pmLogging.LogLn("Debug: device ignored, address " + String(address) + " is registered twice");
        return;
    }

    I2CDevice device;
    device.bus = bus;
    device.address = address;
    device.typeName = type != nullptr ? type : "";
    device.name = name != nullptr ? name : "";
    device.expected = true;
    device.prepare = prepare;

    for(const char *label : labels)
        device.labels.push_back(label != nullptr ? label : "");

    _devices.push_back(device);
    _typesResolved = false;
}

void pmDebugClass::SetOutputs(int bus, uint8_t address, uint32_t mask)
{
    pmLockGuard guard(_lock);

    I2CDevice *device = findDevice(bus, address);
    if(device == nullptr)
    {
        pmLogging.LogLn("Debug: outputs ignored, no device is registered at address " + String(address));
        return;
    }

    device->outputsDeclared = true;
    device->declaredOutputs = mask;
}

uint32_t pmDebugClass::outputMask(const I2CDevice &device) const
{
    return pmDebugLogic::OutputMask(device.expected, _types[device.type].bidirectional, device.outputsDeclared, device.declaredOutputs);
}

void pmDebugClass::AddSpiDevice(const char *name, int clk, int miso, int mosi, int cs,
                                std::initializer_list<SpiPin> extraPins, bool softwareSpi,
                                std::function<void()> prepare,
                                std::function<bool(pmDebug::Reading &)> read,
                                bool readableWhileRunning)
{
    pmLockGuard guard(_lock);

    SpiDevice device;
    device.name = name != nullptr ? name : "";
    device.clk = clk;
    device.miso = miso;
    device.mosi = mosi;
    device.cs = cs;
    device.softwareSpi = softwareSpi;
    device.prepare = prepare;
    device.read = read;
    device.readableWhileRunning = readableWhileRunning;

    claimPin(clk);
    claimPin(miso);
    claimPin(mosi);
    claimPin(cs);

    for(const SpiPin &extra : extraPins)
    {
        // "Not connected" is a pin like any other for the application
        if(extra.pin < 0)
            continue;

        device.extraPins.push_back({extra.name != nullptr ? extra.name : "", extra.pin});
        claimPin(extra.pin);
    }

    _spi.push_back(device);
}

void pmDebugClass::NamePin(int pin, const char *name, bool locked)
{
    pmLockGuard guard(_lock);

    PinEntry *entry = pinEntry(pin);
    if(entry == nullptr)
        return;

    entry->name = name != nullptr ? name : "";
    entry->locked = entry->locked || locked;
}

void pmDebugClass::SetSafeState(std::function<void()> fn)
{
    _safeState = fn;
}

// ---------------------------------------------------------------------------
// Mode
// ---------------------------------------------------------------------------

void pmDebugClass::Setup()
{
    _active = false;

    // The marker of the page is for one start. It goes before anything else
    // happens: whatever goes wrong from here on, the next start is a normal
    // one. If it cannot be removed, it does not count.
    bool markerRemoved = false;
    if(LittleFS.exists(DebugModeFlagPath))
    {
        markerRemoved = LittleFS.remove(DebugModeFlagPath);
        if(!markerRemoved)
            pmLogging.LogLn("Debug: could not remove the debug mode marker, it is ignored");
    }

    if(!markerRemoved && !_forced)
        return;

    // An application that does not look at Active() would simply run, with
    // the page claiming it is off and switching pins under its drivers.
    if(!pmDebugLogic::StartInDebugMode(_modeEnabled, markerRemoved, _forced))
    {
        pmLogging.LogLn("Debug: debug mode was asked for, but the application does not support it");
        return;
    }

    _active = true;

    if(_forced)
        pmLogging.LogLn("Debug mode: the application is switched off (" + _forcedReason + ")");
    else
        pmLogging.LogLn("Debug mode: the application is switched off for this start");
}

bool pmDebugClass::RequestMode(bool debug)
{
    if(debug && !_modeEnabled)
        return false;

    if(!debug)
    {
        if(LittleFS.exists(DebugModeFlagPath))
            return LittleFS.remove(DebugModeFlagPath);

        return true;
    }

    File file = LittleFS.open(DebugModeFlagPath, "w");
    if(!file)
        return false;

    bool written = file.print("1") == 1;
    file.close();
    return written;
}

void pmDebugClass::StartHardware()
{
    if(!_active || _hardwareStarted)
        return;

    _hardwareStarted = true;

    if(_safeState)
        _safeState();

    resolveTypes();

    for(I2CBus &bus : _buses)
    {
        if(!bus.wire->begin(bus.sda, bus.scl, bus.frequency))
            pmLogging.LogLn("Debug: could not start I2C bus " + bus.name);
    }

    for(I2CDevice &device : _devices)
    {
        if(device.prepare)
            device.prepare();
    }

    for(SpiDevice &device : _spi)
    {
        if(device.prepare)
            device.prepare();
    }
}

// ---------------------------------------------------------------------------
// Loop: the only place that touches buses and pins
// ---------------------------------------------------------------------------

bool pmDebugClass::pageOpen(uint32_t now) const
{
    return _polled && (now - _lastPoll.load()) < pmDebugLogic::PAGE_OPEN_MS;
}

void pmDebugClass::Loop()
{
    uint32_t now = millis();

    if(_looped)
        _loopGapMax.Add(now - _lastLoop.load(), now);

    _lastLoop = now;
    _looped = true;

    loopWork(now);

    uint32_t end = millis();
    _loopWorkMax.Add(end - now, end);
}

void pmDebugClass::loopWork(uint32_t now)
{
    if(!_typesResolved)
        resolveTypes();

    if(debugReady())
    {
        runBlink(now);

        if(runJob())
            return;
    }

    // Nobody looking: leave the buses alone
    if(!pageOpen(now))
        return;

    if(runScan())
        return;

    runRead(now);
}

pmDebugClass::I2CDevice *pmDebugClass::findDevice(int bus, uint8_t address)
{
    for(I2CDevice &device : _devices)
    {
        if(device.bus == bus && device.address == address)
            return &device;
    }

    return nullptr;
}

void pmDebugClass::applyPinMode(int pin, PinMode mode)
{
    switch(mode)
    {
        case PinMode::Input:    pinMode(pin, INPUT); break;
        case PinMode::PullUp:   pinMode(pin, INPUT_PULLUP); break;
        case PinMode::PullDown: pinMode(pin, INPUT_PULLDOWN); break;

        // Level first, so the pin does not start with the wrong one
        case PinMode::Low:      DriveOutput(pin, false); break;
        case PinMode::High:     DriveOutput(pin, true); break;
        case PinMode::Blink:    pinMode(pin, OUTPUT); digitalWrite(pin, _blinkLevel ? HIGH : LOW); break;
        default: break;
    }
}

bool pmDebugClass::runJob()
{
    Job job;
    {
        pmLockGuard guard(_lock);
        if(_jobs.empty())
            return false;

        job = _jobs.front();
        _jobs.pop_front();
    }

    if(job.kind == Job::SetPin)
    {
        // Checked when the command came in and again now: something may have
        // taken the pin in between.
        if(!pinSwitchable(job.pin))
            return true;

        applyPinMode(job.pin, job.mode);

        pmLockGuard guard(_lock);
        PinEntry *entry = pinEntry(job.pin);
        if(entry != nullptr)
            entry->mode = job.mode;

        return true;
    }

    TwoWire *wire = nullptr;
    bool (*write)(TwoWire &, uint8_t, uint8_t, uint16_t, uint32_t, pmDebugLogic::OutputLatch &) = nullptr;
    uint32_t mask = 0;
    pmDebugLogic::OutputLatch latch;
    {
        pmLockGuard guard(_lock);
        I2CDevice *device = findDevice(job.bus, job.address);
        if(device == nullptr || device->type < 0 || !device->inScan)
            return true;

        const pmDebug::DeviceType &type = _types[device->type];
        mask = outputMask(*device);
        if(!pmDebugLogic::OutputWriteAllowed(debugReady(), type.write != nullptr, job.output, type.outputCount, job.value, type.outputMax, mask))
            return true;

        wire = _buses[job.bus].wire;
        write = type.write;
        latch = device->latch;
    }

    bool ok = write(*wire, job.address, job.output, job.value, mask, latch);
    if(!ok)
        pmLogging.LogLn("Debug: writing to device " + String(job.address) + " failed");

    // Show the result right away
    pmLockGuard guard(_lock);
    I2CDevice *device = findDevice(job.bus, job.address);
    if(device != nullptr)
    {
        device->latch = latch;
        device->everRead = false;
    }

    return true;
}

void pmDebugClass::runBlink(uint32_t now)
{
    if(now - _lastBlink < BLINK_INTERVAL_MS)
        return;

    _lastBlink = now;
    _blinkLevel = !_blinkLevel;

    for(size_t pin = 0; pin < _pins.size(); pin++)
    {
        if(_pins[pin].mode == PinMode::Blink)
            digitalWrite((uint8_t)pin, _blinkLevel ? HIGH : LOW);
    }
}

// Probes a few addresses of the bus that is being scanned. Returns true if
// it did something.
bool pmDebugClass::runScan()
{
    int busIndex = -1;
    TwoWire *wire = nullptr;
    uint8_t address = 0;
    uint8_t slowProbes = 0;

    {
        pmLockGuard guard(_lock);

        for(size_t i = 0; i < _buses.size(); i++)
        {
            I2CBus &bus = _buses[i];

            if(!bus.scanning && bus.scanRequested)
            {
                bus.scanRequested = false;
                bus.scanning = true;
                bus.failed = false;
                bus.scanAddress = FIRST_ADDRESS;
                bus.slowProbes = 0;
                memset(bus.found, 0, sizeof(bus.found));
            }

            if(bus.scanning)
            {
                busIndex = (int)i;
                wire = bus.wire;
                address = bus.scanAddress;
                slowProbes = bus.slowProbes;
                break;
            }
        }
    }

    if(busIndex < 0)
        return false;

    uint8_t found[16] = {0};
    bool aborted = false;

    for(int probe = 0; probe < PROBES_PER_LOOP && address <= LAST_ADDRESS; probe++, address++)
    {
        uint32_t started = millis();

        // An empty write: the device only acknowledges its address. The
        // speed of the bus stays as the application set it.
        wire->beginTransmission(address);
        if(wire->endTransmission() == 0)
            found[address / 8] |= (uint8_t)(1 << (address % 8));

        if(millis() - started < SLOW_PROBE_MS)
        {
            slowProbes = 0;
            continue;
        }

        // One slow probe is enough for this round of the loop
        address++;
        slowProbes++;
        aborted = slowProbes >= SLOW_PROBES_UNTIL_ABORT;
        break;
    }

    bool finished = false;
    {
        pmLockGuard guard(_lock);
        I2CBus &bus = _buses[busIndex];

        for(size_t i = 0; i < sizeof(found); i++)
            bus.found[i] |= found[i];

        bus.scanAddress = address;
        bus.slowProbes = slowProbes;

        if(aborted)
        {
            bus.scanning = false;
            bus.failed = true;
            pmLogging.LogLn("Debug: I2C bus " + bus.name + " does not respond, scan stopped");
        }
        else if(address > LAST_ADDRESS)
        {
            finished = true;
        }
    }

    if(finished)
        finishScan(busIndex);

    return true;
}

void pmDebugClass::finishScan(int busIndex)
{
    // Only Loop() changes the list of devices, so it may be read here
    // without the lock. Changes are made with it.
    I2CBus &bus = _buses[busIndex];

    struct NewDevice
    {
        uint8_t address;
        int type;
    };
    std::vector<NewDevice> added;

    for(uint8_t address = FIRST_ADDRESS; address <= LAST_ADDRESS; address++)
    {
        bool answers = bus.found[address / 8] & (1 << (address % 8));
        if(!answers || findDevice(busIndex, address) != nullptr)
            continue;

        // Some devices can say what they are
        int type = -1;
        for(size_t i = 0; i < _types.size() && type < 0; i++)
        {
            const pmDebug::DeviceType &candidate = _types[i];
            if(candidate.identify != nullptr && address >= candidate.firstAddress && address <= candidate.lastAddress
               && candidate.identify(*bus.wire, address))
                type = (int)i;
        }

        added.push_back({address, type});
    }

    pmLockGuard guard(_lock);

    for(size_t i = _devices.size(); i-- > 0;)
    {
        I2CDevice &device = _devices[i];
        if(device.bus != busIndex)
            continue;

        bool answers = bus.found[device.address / 8] & (1 << (device.address % 8));

        // Something the application did not register and that is gone again
        if(!answers && !device.expected)
        {
            _devices.erase(_devices.begin() + i);
            continue;
        }

        // Back again, or still there: give it a fresh try
        if(answers && (!device.inScan || !device.lastReadOk))
        {
            device.lastReadOk = true;
            device.everRead = false;
        }

        if(!answers)
        {
            device.reading = pmDebug::Reading();
            device.latch.Forget();
        }

        device.inScan = answers;
    }

    for(const NewDevice &entry : added)
    {
        I2CDevice device;
        device.bus = busIndex;
        device.address = entry.address;
        device.type = entry.type;
        device.typeName = entry.type >= 0 ? _types[entry.type].name : "";
        device.inScan = true;
        _devices.push_back(device);
    }

    bus.scanning = false;
    bus.scanned = true;
}

// Reads the next device whose turn it is. One device per call.
bool pmDebugClass::runRead(uint32_t now)
{
    size_t total = _devices.size() + _spi.size();
    uint32_t lastPoll = _lastPoll.load();

    for(size_t step = 0; step < total; step++)
    {
        size_t index = (_readCursor + step) % total;

        if(index < _devices.size())
        {
            I2CDevice &device = _devices[index];

            // The page may change the type at any moment: take one look
            int typeIndex;
            bool handPicked;
            {
                pmLockGuard guard(_lock);
                typeIndex = device.type;
                handPicked = device.handPicked;
            }

            if(typeIndex < 0 || !device.inScan)
                continue;

            const pmDebug::DeviceType type = _types[typeIndex];
            if(!pmDebugLogic::ReadAllowed(debugReady(), type.readableWhileRunning, handPicked, type.safeToGuess))
                continue;

            bool due = !device.everRead
                    || (device.lastReadOk ? pmDebugLogic::ReadDue(now, device.lastRead, lastPoll)
                                          : (now - device.lastRead) >= RETRY_INTERVAL_MS);
            if(!due)
                continue;

            pmDebug::Reading reading;
            uint32_t started = millis();
            reading.ok = type.read(*_buses[device.bus].wire, device.address, debugReady(), reading);
            uint32_t took = millis() - started;

            pmLockGuard guard(_lock);
            device.readMs = took;
            device.reading = reading.ok ? reading : pmDebug::Reading();   // no old values for a silent device
            device.lastReadOk = reading.ok;
            if(!reading.ok)
                device.latch.Forget();   // unplugged: it starts with other values
            device.everRead = true;
            device.lastRead = now;
            _readCursor = index + 1;
            return true;
        }

        SpiDevice &device = _spi[index - _devices.size()];
        if(!device.read || (!debugReady() && !device.readableWhileRunning))
            continue;

        bool due = !device.everRead
                || (device.lastReadOk ? pmDebugLogic::ReadDue(now, device.lastRead, lastPoll)
                                      : (now - device.lastRead) >= RETRY_INTERVAL_MS);
        if(!due)
            continue;

        pmDebug::Reading reading;
        uint32_t started = millis();
        reading.ok = device.read(reading);
        uint32_t took = millis() - started;

        pmLockGuard guard(_lock);
        device.readMs = took;
        device.reading = reading.ok ? reading : pmDebug::Reading();
        device.lastReadOk = reading.ok;
        device.everRead = true;
        device.lastRead = now;
        _readCursor = index + 1;
        return true;
    }

    return false;
}

// ---------------------------------------------------------------------------
// For the page
// ---------------------------------------------------------------------------

bool pmDebugClass::pinSwitchable(int pin) const
{
    bool locked = false;
    bool ownedByDevice = false;

    {
        pmLockGuard guard(_lock);
        if(pin >= 0 && (size_t)pin < _pins.size())
        {
            locked = _pins[pin].locked;
            ownedByDevice = _pins[pin].ownedByDevice;
        }
    }

    return pmDebugLogic::PinSwitchable(debugReady(),
                                       pmDebugGpio::ValidOutput(pin),
                                       pmDebugGpio::Reserved(pin) || pmDebugGpio::Usb(pin),
                                       pmDebugGpio::OwnedByPeripheral(pin),
                                       locked,
                                       ownedByDevice);
}

void pmDebugClass::FillState(JsonDocument &doc)
{
    uint32_t fillStarted = millis();
    _lastPoll = fillStarted;
    _polled = true;

    pmLockGuard guard(_lock);
    uint32_t lockWait = millis() - fillStarted;

    static const char *modeNames[] = {"", "in", "pullup", "pulldown", "low", "high", "blink"};

    // Without Loop() nothing is scanned or read; the page says so
    bool loopRunning = pmDebugLogic::LoopRunning(_looped, millis(), _lastLoop.load());

    doc["mode"] = _active ? "debug" : "normal";
    doc["modeSupported"] = _modeEnabled;

    // Held by the application (a switch): the page cannot leave the mode
    if(_active && _forced)
        doc["modeHeldBy"] = _forcedReason;
    doc["loopRunning"] = loopRunning;

    // Longest time between two Loop() calls in the last seconds, and the
    // longest time one of them took itself
    doc["loopGapMs"] = _loopGapMax.Get(millis());
    doc["loopWorkMs"] = _loopWorkMax.Get(millis());

    JsonArray buses = doc["buses"].to<JsonArray>();
    for(size_t b = 0; b < _buses.size(); b++)
    {
        const I2CBus &bus = _buses[b];

        JsonObject busJson = buses.add<JsonObject>();
        busJson["index"] = b;
        busJson["name"] = bus.name;
        busJson["sda"] = bus.sda;
        busJson["scl"] = bus.scl;
        busJson["frequency"] = bus.frequency;
        busJson["scanning"] = bus.scanning || (bus.scanRequested && loopRunning);
        busJson["scanned"] = bus.scanned;
        busJson["failed"] = bus.failed;

        JsonArray devices = busJson["devices"].to<JsonArray>();

        // By address, whatever order they were found in
        for(int address = FIRST_ADDRESS; address <= LAST_ADDRESS; address++)
        {
            for(const I2CDevice &device : _devices)
            {
                if(device.bus != (int)b || device.address != address)
                    continue;

                const pmDebug::DeviceType *type = device.type >= 0 ? &_types[device.type] : nullptr;

                JsonObject deviceJson = devices.add<JsonObject>();
                deviceJson["address"] = device.address;
                deviceJson["name"] = device.name;
                deviceJson["type"] = type != nullptr ? String(type->name) : device.typeName;
                deviceJson["known"] = type != nullptr;
                deviceJson["expected"] = device.expected;

                // Before the first scan nothing is known about anybody
                deviceJson["state"] = bus.scanned
                    ? stateName(pmDebugLogic::GetDeviceState(device.expected, device.inScan, device.lastReadOk))
                    : "pending";

                deviceJson["ms"] = device.readMs;
                deviceJson["readable"] = type != nullptr
                    && pmDebugLogic::ReadAllowed(debugReady(), type->readableWhileRunning, device.handPicked, type->safeToGuess);

                // The type of a device the application registered with a
                // type the catalogue knows is not up for discussion
                if(type == nullptr || !device.expected)
                {
                    JsonArray candidates = deviceJson["candidates"].to<JsonArray>();
                    for(const pmDebug::DeviceType &candidate : _types)
                    {
                        if(device.address < candidate.firstAddress || device.address > candidate.lastAddress)
                            continue;

                        bool listed = false;
                        for(JsonVariant existing : candidates)
                            listed = listed || existing["name"].as<String>() == candidate.name;

                        if(listed)
                            continue;

                        // safe: trying this type sends nothing to the device
                        JsonObject entry = candidates.add<JsonObject>();
                        entry["name"] = candidate.name;
                        entry["safe"] = candidate.safeToGuess;
                    }

                    JsonArray hints = deviceJson["hints"].to<JsonArray>();
                    for(const pmDebug::KnownAddress &known : pmDebug::KnownAddresses())
                    {
                        if(device.address >= known.firstAddress && device.address <= known.lastAddress)
                            hints.add(known.name);
                    }
                }

                if(!device.labels.empty())
                {
                    JsonArray labels = deviceJson["labels"].to<JsonArray>();
                    for(const String &label : device.labels)
                        labels.add(label);
                }

                if(device.everRead)
                    readingToJson(device.reading, deviceJson["reading"].to<JsonObject>());

                if(type != nullptr && type->write != nullptr && type->outputCount > 0)
                {
                    JsonObject outputs = deviceJson["outputs"].to<JsonObject>();
                    outputs["count"] = type->outputCount;
                    outputs["max"] = type->outputMax;
                    outputs["mask"] = outputMask(device);
                    if(device.latch.known)
                        outputs["set"] = device.latch.bits;

                    if(!device.reading.outputs.empty())
                    {
                        JsonArray values = outputs["values"].to<JsonArray>();
                        for(uint16_t value : device.reading.outputs)
                            values.add(value);
                    }
                }
            }
        }
    }

    JsonArray spi = doc["spi"].to<JsonArray>();
    for(const SpiDevice &device : _spi)
    {
        JsonObject deviceJson = spi.add<JsonObject>();
        deviceJson["name"] = device.name;
        deviceJson["software"] = device.softwareSpi;
        deviceJson["ms"] = device.readMs;
        deviceJson["readable"] = (bool)device.read && (debugReady() || device.readableWhileRunning);
        deviceJson["hasRead"] = (bool)device.read;

        JsonArray pins = deviceJson["pins"].to<JsonArray>();
        auto addPin = [&pins](const String &name, int pin)
        {
            if(pin < 0)
                return;

            JsonObject pinJson = pins.add<JsonObject>();
            pinJson["name"] = name;
            pinJson["pin"] = pin;
        };

        addPin("CLK", device.clk);
        addPin("MISO", device.miso);
        addPin("MOSI", device.mosi);
        addPin("CS", device.cs);
        for(const NamedPin &extra : device.extraPins)
            addPin(extra.name, extra.pin);

        if(device.everRead)
            readingToJson(device.reading, deviceJson["reading"].to<JsonObject>());
    }

    JsonArray pins = doc["pins"].to<JsonArray>();
    for(int pin = 0; pin < pmDebugGpio::PinCount(); pin++)
    {
        if(!pmDebugGpio::Valid(pin))
            continue;

        const PinEntry *entry = (size_t)pin < _pins.size() ? &_pins[pin] : nullptr;

        JsonObject pinJson = pins.add<JsonObject>();
        pinJson["pin"] = pin;
        pinJson["name"] = entry != nullptr ? entry->name : String("");
        pinJson["use"] = pmDebugGpio::Use(pin);
        pinJson["dir"] = pmDebugGpio::IsOutput(pin) ? "out" : (pmDebugGpio::InputEnabled(pin) ? "in" : "off");

        int level = pmDebugGpio::Level(pin);
        if(level >= 0)
            pinJson["level"] = level;

        // Drivers reserve their own pins, too (I2C does). Those are shown
        // with what uses them; "reserved" is for flash and the like.
        pinJson["reserved"] = pmDebugGpio::Reserved(pin) && !pmDebugGpio::OwnedByPeripheral(pin);
        pinJson["usb"] = pmDebugGpio::Usb(pin);
        pinJson["strapping"] = pmDebugGpio::Strapping(pin);
        pinJson["locked"] = entry != nullptr && entry->locked;
        pinJson["device"] = entry != nullptr && entry->ownedByDevice;
        pinJson["set"] = modeNames[entry != nullptr ? (int)entry->mode : 0];
        pinJson["switchable"] = pinSwitchable(pin);
    }

    // What this answer cost: waiting for the loop to let go, building it
    doc["lockWaitMs"] = lockWait;
    doc["fillMs"] = millis() - fillStarted - lockWait;
    doc["freeHeap"] = ESP.getFreeHeap();
    doc["maxBlock"] = ESP.getMaxAllocHeap();
}

String pmDebugClass::Command(const String &action, const std::function<String(const char *)> &param)
{
    if(action == "scan")
    {
        long busIndex = -1;
        bool one = parseNumber(param("bus"), busIndex);

        pmLockGuard guard(_lock);

        if(one && (busIndex < 0 || busIndex >= (long)_buses.size()))
            return "no such bus";

        for(size_t i = 0; i < _buses.size(); i++)
        {
            // A scan that is already running is not started a second time
            if((!one || (long)i == busIndex) && !_buses[i].scanning)
                _buses[i].scanRequested = true;
        }

        return "";
    }

    if(action == "type")
    {
        long busIndex, address;
        if(!parseNumber(param("bus"), busIndex) || !parseNumber(param("addr"), address))
            return "bus and addr are needed";

        String name = param("type");

        pmLockGuard guard(_lock);

        I2CDevice *device = (address >= FIRST_ADDRESS && address <= LAST_ADDRESS) ? findDevice((int)busIndex, (uint8_t)address) : nullptr;
        if(device == nullptr)
            return "no such device";

        if(device->expected && device->type >= 0)
            return "the type of this device is set by the application";

        int type = -1;
        if(name.length() > 0)
        {
            for(size_t i = 0; i < _types.size() && type < 0; i++)
            {
                if(name == _types[i].name && address >= _types[i].firstAddress && address <= _types[i].lastAddress)
                    type = (int)i;
            }

            if(type < 0)
                return "this type cannot have this address";
        }

        device->type = type;
        device->handPicked = type >= 0;
        device->typeName = type >= 0 ? name : (device->expected ? device->typeName : String(""));
        device->reading = pmDebug::Reading();
        device->latch.Forget();
        device->everRead = false;
        device->lastReadOk = true;
        return "";
    }

    if(action == "pin")
    {
        if(!debugReady())
            return "pins can only be switched in debug mode";

        long pin;
        if(!parseNumber(param("pin"), pin) || !pmDebugGpio::Valid((int)pin))
            return "no such pin";

        String value = param("v");
        PinMode mode;
        if(value == "in")            mode = PinMode::Input;
        else if(value == "pullup")   mode = PinMode::PullUp;
        else if(value == "pulldown") mode = PinMode::PullDown;
        else if(value == "low")      mode = PinMode::Low;
        else if(value == "high")     mode = PinMode::High;
        else if(value == "blink")    mode = PinMode::Blink;
        else
            return "unknown pin mode";

        if(!pinSwitchable((int)pin))
            return "this pin cannot be switched";

        pmLockGuard guard(_lock);
        if(_jobs.size() >= MAX_JOBS)
            return "busy, try again";

        Job job;
        job.kind = Job::SetPin;
        job.pin = (int)pin;
        job.mode = mode;
        _jobs.push_back(job);
        return "";
    }

    if(action == "out")
    {
        if(!debugReady())
            return "outputs can only be set in debug mode";

        long busIndex, address, output, value;
        if(!parseNumber(param("bus"), busIndex) || !parseNumber(param("addr"), address)
        || !parseNumber(param("output"), output) || !parseNumber(param("value"), value))
            return "bus, addr, output and value are needed";

        if(address < FIRST_ADDRESS || address > LAST_ADDRESS || output < 0 || output > 255 || value < 0)
            return "value out of range";

        pmLockGuard guard(_lock);

        I2CDevice *device = findDevice((int)busIndex, (uint8_t)address);
        if(device == nullptr || device->type < 0)
            return "no such device";

        if(!device->inScan)
            return "the device does not answer";

        const pmDebug::DeviceType &type = _types[device->type];
        if(!pmDebugLogic::OutputWriteAllowed(debugReady(), type.write != nullptr, (uint8_t)output, type.outputCount, (uint32_t)value, type.outputMax, outputMask(*device)))
            return "this output cannot be set to this value";

        if(_jobs.size() >= MAX_JOBS)
            return "busy, try again";

        Job job;
        job.kind = Job::SetOutput;
        job.bus = (int)busIndex;
        job.address = (uint8_t)address;
        job.output = (uint8_t)output;
        job.value = (uint16_t)value;
        _jobs.push_back(job);
        return "";
    }

    return "unknown command";
}

#endif
