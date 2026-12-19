// Debug page: shows what is connected to the device and what it is doing.
//
//  - every I2C device on the buses the application registered, with live data
//    for the types the catalogue knows (debug_catalog.hpp)
//  - the SPI devices the application registered (SPI has no addresses, they
//    cannot be found)
//  - every GPIO pin of the chip: what uses it, direction and level
//
// Two ways of running:
//
//  Normal:      the application runs. The page only looks: pin levels and the
//               devices whose type is safe to read next to a running driver.
//               Nothing is written or switched.
//  Debug mode:  entered from the page, for one start. The application leaves
//               its own hardware setup out (see Active()), the library owns
//               buses and pins. Everything is readable, outputs of devices
//               and free pins can be set.
//
// The application tells the library what it has, in both modes alike:
//
//      int bus = pmCommonLib.Debug.AddI2CBus("Bus 1", Wire, SDA, SCL, 100000);
//      pmCommonLib.Debug.AddI2CDevice(bus, 0x20, "PCF8574", "Buttons", {"Up", "Down"});
//      pmCommonLib.Debug.AddSpiDevice("Display", SCK, MISO, MOSI, CS, {{"Reset", 4}});
//      pmCommonLib.Debug.NamePin(21, "Relay", true);   // true: never switchable
//      pmCommonLib.Debug.EnableDebugMode();            // the application checks Active()
//
//      pmCommonLib.Setup();
//      if(pmCommonLib.Debug.Active())
//          pmCommonLib.Debug.StartHardware();
//      else
//          setupMyHardware();
//
// and calls pmCommonLib.Debug.Loop() from the task that owns the buses. Web
// requests are served by another task; they never touch a bus themselves.
//
// ESP32 only.

#ifndef PMDEBUG_H
#define PMDEBUG_H

#if defined(ESP32)

#include <Arduino.h>
#include <Wire.h>
#include <ArduinoJson.h>
#include <atomic>
#include <deque>
#include <functional>
#include <initializer_list>
#include <vector>
#include "debug_types.hpp"
#include "debug_logic.hpp"
#include "../util/lock.hpp"

#define DebugModeFlagPath "/debug_mode.flag"

class pmDebugClass
{
    public:
        struct SpiPin
        {
            const char *name;
            int pin;
        };

        // ---- Registration. Call before StartHardware() and the first Loop().

        // Returns the number of the bus for AddI2CDevice(). In debug mode the
        // library starts the bus itself with these pins and this frequency.
        int AddI2CBus(const char *name, TwoWire &wire, int sda, int scl, uint32_t frequency = 100000);

        // A device the application expects. type is a name from the catalogue
        // or of a type added with AddDeviceType(); an unknown name is shown
        // as it is, without data. labels name the pins of a bit field (first
        // is pin 0). prepare is called once in debug mode before the device
        // is read, for what the application's driver would normally do (a
        // reset line, for example).
        void AddI2CDevice(int bus, uint8_t address, const char *type, const char *name,
                          std::initializer_list<const char *> labels = {},
                          std::function<void()> prepare = nullptr);

        // Which outputs of a registered device the page may set in debug
        // mode, one bit each (0x0F: the first four). Needed for port
        // expanders, whose pins are otherwise taken for inputs; for other
        // types it restricts the choice. Call after AddI2CDevice().
        void SetOutputs(int bus, uint8_t address, uint32_t mask);

        // Pins that are not connected are passed as -1. read is optional and
        // returns what the page shows for the device; it runs in the task
        // that calls Loop(), next to a running application only if
        // readableWhileRunning is set.
        void AddSpiDevice(const char *name, int clk, int miso, int mosi, int cs,
                          std::initializer_list<SpiPin> extraPins = {},
                          bool softwareSpi = false,
                          std::function<void()> prepare = nullptr,
                          std::function<bool(pmDebug::Reading &)> read = nullptr,
                          bool readableWhileRunning = false);

        // Gives a pin a name on the page. A locked pin can never be switched
        // from the page.
        void NamePin(int pin, const char *name, bool locked = false);

        // Adds a device type to the catalogue. A type with the name of a
        // built-in one replaces it.
        void AddDeviceType(const pmDebug::DeviceType &type);

        // Called first thing in debug mode: put outputs that must not float
        // into a harmless state (relays off, fans on ...). Use DriveOutput().
        void SetSafeState(std::function<void()> fn);

        // Tells the library that the application knows about debug mode: it
        // checks Active() and leaves its hardware alone then. Without this
        // call the page does not offer debug mode. Call before
        // pmCommonLib.Setup().
        void EnableDebugMode() { _modeEnabled = true; }

        // Makes this start a start in debug mode, whatever the page asked
        // for: for a hardware switch or jumper the application reads itself.
        // The page shows the reason and does not offer to leave the mode,
        // the application decides when to restart. Needs EnableDebugMode().
        // Call before pmCommonLib.Setup().
        void ForceDebugMode(const String &reason) { _forced = true; _forcedReason = reason; }

        // Makes a pin an output that starts with the given level. Arduino's
        // digitalWrite() does nothing on a pin that is not an output yet, so
        // "digitalWrite, then pinMode" starts low whatever was written.
        static void DriveOutput(int pin, bool high);

        // ---- Life cycle

        // Called by pmCommonLib.Setup(): finds out whether this start is a
        // debug start.
        void Setup();

        // Called by pmCommonLib.Start(): registers the page.
        void Begin();

        // True in debug mode: the application leaves its hardware setup out.
        bool Active() const { return _active; }

        // Debug mode only: safe state, buses, prepare functions.
        void StartHardware();

        // From the task that owns the buses and pins.
        void Loop();

        // ---- For the page (called from the web server task)

        // The whole state. Also tells the module that somebody is looking.
        void FillState(JsonDocument &doc);

        // Runs one command of the page: scan, type, pin, out. param returns
        // the value of a request parameter ("" if missing). Returns "" or
        // why the command was refused.
        String Command(const String &action, const std::function<String(const char *)> &param);

        // Asks for debug mode (or for normal mode) at the next start.
        bool RequestMode(bool debug);

    private:
        struct I2CBus
        {
            String name;
            TwoWire *wire = nullptr;
            int sda = -1;
            int scl = -1;
            uint32_t frequency = 0;

            bool scanRequested = true;
            bool scanning = false;
            bool scanned = false;
            bool failed = false;
            uint8_t scanAddress = 0;
            uint8_t slowProbes = 0;
            uint8_t found[16] = {0};
        };

        struct I2CDevice
        {
            int bus = 0;
            uint8_t address = 0;
            String name;
            String typeName;
            int type = -1;          // index into _types, -1: unknown
            bool expected = false;
            bool inScan = false;
            bool lastReadOk = true;
            bool everRead = false;
            uint32_t readMs = 0;       // how long the last read took
            bool handPicked = false;   // type chosen on the page, may be wrong
            uint32_t lastRead = 0;
            std::vector<String> labels;
            bool outputsDeclared = false;
            uint32_t declaredOutputs = 0;
            pmDebugLogic::OutputLatch latch;
            std::function<void()> prepare;
            pmDebug::Reading reading;
        };

        struct NamedPin
        {
            String name;
            int pin;
        };

        struct SpiDevice
        {
            String name;
            int clk, miso, mosi, cs;
            std::vector<NamedPin> extraPins;
            bool softwareSpi = false;
            bool readableWhileRunning = false;
            bool lastReadOk = true;
            bool everRead = false;
            uint32_t readMs = 0;       // how long the last read took
            uint32_t lastRead = 0;
            std::function<void()> prepare;
            std::function<bool(pmDebug::Reading &)> read;
            pmDebug::Reading reading;
        };

        enum class PinMode : uint8_t { Untouched, Input, PullUp, PullDown, Low, High, Blink };

        struct PinEntry
        {
            String name;
            bool locked = false;
            bool ownedByDevice = false;
            PinMode mode = PinMode::Untouched;
        };

        struct Job
        {
            enum Kind : uint8_t { SetPin, SetOutput } kind;
            int pin = -1;
            PinMode mode = PinMode::Untouched;
            int bus = 0;
            uint8_t address = 0;
            uint8_t output = 0;
            uint16_t value = 0;
        };

        // Guards everything the page and Loop() share: devices, readings,
        // scan state, pins, jobs.
        mutable pmMutex _lock;

        std::vector<pmDebug::DeviceType> _types;
        bool _typesLoaded = false;
        bool _typesResolved = false;

        std::vector<I2CBus> _buses;
        std::vector<I2CDevice> _devices;
        std::vector<SpiDevice> _spi;
        std::vector<PinEntry> _pins;
        std::deque<Job> _jobs;

        std::function<void()> _safeState;

        bool _modeEnabled = false;
        bool _forced = false;
        String _forcedReason;
        bool _active = false;
        bool _hardwareStarted = false;

        // Debug mode in full: the application is off and the library has
        // started the hardware. Only then anything is written, and only
        // then devices are read that need more than looking.
        bool debugReady() const { return _active && _hardwareStarted; }

        std::atomic<uint32_t> _lastLoop{0};
        std::atomic<bool> _looped{false};

        // For the page: how long the application's loop took lately, and how
        // much of that was this library. Written by Loop(), read by the page.
        pmDebugLogic::RecentMax _loopGapMax{10000};
        pmDebugLogic::RecentMax _loopWorkMax{10000};
        void loopWork(uint32_t now);
        std::atomic<uint32_t> _lastPoll{0};
        std::atomic<bool> _polled{false};
        size_t _readCursor = 0;
        uint32_t _lastBlink = 0;
        bool _blinkLevel = false;

        void loadTypes();
        void resolveTypes();
        int findType(const String &name, uint8_t address) const;
        I2CDevice *findDevice(int bus, uint8_t address);
        uint32_t outputMask(const I2CDevice &device) const;   // device.type has to be known
        PinEntry *pinEntry(int pin);
        void claimPin(int pin);
        bool pinSwitchable(int pin) const;
        bool pageOpen(uint32_t now) const;

        bool runJob();
        bool runScan();
        void finishScan(int busIndex);
        bool runRead(uint32_t now);
        void runBlink(uint32_t now);
        void applyPinMode(int pin, PinMode mode);
};

// What the chip itself knows about its pins (debug_gpio.cpp)
namespace pmDebugGpio
{
    int PinCount();
    bool Valid(int pin);
    bool ValidOutput(int pin);
    bool Reserved(int pin);            // flash, PSRAM
    bool Usb(int pin);
    bool Strapping(int pin);
    bool OwnedByPeripheral(int pin);   // a bus or an interface has it
    String Use(int pin);               // "I2C_MASTER_SDA", "GPIO", "" if free
    bool IsOutput(int pin);
    bool InputEnabled(int pin);
    int Level(int pin);                // -1 if the pin is switched off
}

#endif
#endif
