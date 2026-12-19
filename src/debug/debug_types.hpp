// Data types of the debug page: what a device type of the catalogue is and
// what reading a device returns.

#ifndef PMDEBUG_TYPES_H
#define PMDEBUG_TYPES_H

#if defined(ESP32)

#include <Arduino.h>
#include <Wire.h>
#include <vector>
#include "debug_logic.hpp"

namespace pmDebug
{
    struct Value
    {
        String label;
        String value;
        String unit;
    };

    // What a device said. Either a bit field (bitCount > 0) or a list of values.
    struct Reading
    {
        bool ok = false;
        uint8_t bitCount = 0;    // bit 0 of bits is pin 0
        uint32_t bits = 0;
        std::vector<Value> values;

        // Current value of each output, for types whose outputs are numbers.
        // values[n] then belongs to output n.
        std::vector<uint16_t> outputs;

        void Add(const String &label, const String &value, const String &unit = "")
        {
            values.push_back({label, value, unit});
        }
    };

    // One kind of I2C device the page knows how to show. Applications add
    // their own with pmCommonLib.Debug.AddDeviceType().
    struct DeviceType
    {
        const char *name;

        // The addresses this kind of device can have, both included
        uint8_t firstAddress;
        uint8_t lastAddress;

        // May it be read next to a running application? False for devices
        // whose read is a sequence the application's driver could interrupt,
        // or that only answer to commands.
        bool readableWhileRunning;

        // Tells for sure whether this type sits on the address (an id
        // register). nullptr if the device has no such thing.
        bool (*identify)(TwoWire &wire, uint8_t address);

        // Fills the reading, false if the device did not answer. debugMode
        // is true when the application is switched off and the read may go
        // further than looking.
        bool (*read)(TwoWire &wire, uint8_t address, bool debugMode, Reading &reading);

        // Outputs the page may set in debug mode: how many and their highest
        // value. 0 and nullptr if there is nothing to set.
        uint8_t outputCount;
        uint16_t outputMax;
        // outputMask has a bit for every output the page may set; the other
        // pins of a port expander are inputs and have to stay that. latch is
        // for devices that do not tell what was written to them: start from
        // it and Set() it after a write. Other types leave it alone.
        bool (*write)(TwoWire &wire, uint8_t address, uint8_t output, uint16_t value, uint32_t outputMask, pmDebugLogic::OutputLatch &latch);

        // True if reading only fetches bytes and sends nothing but the
        // address. Such a type is harmless to try on a device that turns out
        // to be something else; any other type the page only reads on a
        // guess in debug mode (a register number sent to a port expander
        // would switch its pins).
        bool safeToGuess = false;

        // True if every pin can be an input or an output and the chip does
        // not know which (PCF8574). The page then only switches pins of a
        // registered device that were declared with SetOutputs().
        bool bidirectional = false;
    };

    // A device that is only known by name: the page suggests it for an
    // address, but cannot read it.
    struct KnownAddress
    {
        uint8_t firstAddress;
        uint8_t lastAddress;
        const char *name;
    };
}

#endif
#endif
