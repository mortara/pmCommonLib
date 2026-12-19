// The part of the debug page that needs no hardware: converting raw register
// values and the rules that decide what may be read or switched. Nothing in
// here includes Arduino, so it is tested on the PC (test/test_debug_logic).

#ifndef PMDEBUG_LOGIC_H
#define PMDEBUG_LOGIC_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

namespace pmDebugLogic
{
    // ---- INA219 ---------------------------------------------------------

    // Bus voltage register (0x02): 4 mV per step, the lowest three bits are flags
    inline int32_t Ina219BusMilliVolts(uint16_t reg)
    {
        return (int32_t)(reg >> 3) * 4;
    }

    // Shunt voltage register (0x01): signed, 10 uV per step
    inline int32_t Ina219ShuntMicroVolts(uint16_t reg)
    {
        return (int32_t)(int16_t)reg * 10;
    }

    // The current register depends on a calibration only the application
    // knows. The usual breakout boards carry a 0.1 Ohm shunt.
    inline int32_t Ina219MilliAmps(int32_t shuntMicroVolts)
    {
        return shuntMicroVolts / 100;
    }

    // ---- BMP180 ---------------------------------------------------------

    struct Bmp180Calibration
    {
        int16_t ac1, ac2, ac3;
        uint16_t ac4, ac5, ac6;
        int16_t b1, b2, mb, mc, md;
    };

    struct Bmp180Result
    {
        int32_t temperatureTenths;   // 0.1 degrees Celsius
        int32_t pressurePa;
    };

    // Datasheet, "Calculating pressure and temperature"
    inline Bmp180Result Bmp180Compensate(const Bmp180Calibration &c, int32_t ut, int32_t up, uint8_t oss)
    {
        Bmp180Result result = {0, 0};

        int32_t x1 = ((ut - (int32_t)c.ac6) * (int32_t)c.ac5) >> 15;
        int32_t divisor = x1 + (int32_t)c.md;
        if(divisor == 0)
            return result;   // calibration data that cannot be real

        int32_t x2 = ((int32_t)c.mc * 2048) / divisor;
        int32_t b5 = x1 + x2;
        result.temperatureTenths = (b5 + 8) >> 4;

        int32_t b6 = b5 - 4000;
        x1 = ((int32_t)c.b2 * ((b6 * b6) >> 12)) >> 11;
        x2 = ((int32_t)c.ac2 * b6) >> 11;
        int32_t x3 = x1 + x2;
        int32_t b3 = ((((int32_t)c.ac1 * 4 + x3) << oss) + 2) / 4;

        x1 = ((int32_t)c.ac3 * b6) >> 13;
        x2 = ((int32_t)c.b1 * ((b6 * b6) >> 12)) >> 16;
        x3 = ((x1 + x2) + 2) >> 2;
        uint32_t b4 = ((uint32_t)c.ac4 * (uint32_t)(x3 + 32768)) >> 15;
        if(b4 == 0)
            return result;

        uint32_t b7 = ((uint32_t)up - (uint32_t)b3) * (uint32_t)(50000 >> oss);

        int32_t p;
        if(b7 < 0x80000000u)
            p = (int32_t)((b7 * 2) / b4);
        else
            p = (int32_t)((b7 / b4) * 2);

        x1 = (p >> 8) * (p >> 8);
        x1 = (x1 * 3038) >> 16;
        x2 = (-7357 * p) >> 16;
        result.pressurePa = p + ((x1 + x2 + 3791) >> 4);

        return result;
    }

    // ---- DS3231 ---------------------------------------------------------

    struct Ds3231Time
    {
        int year, month, day, hour, minute, second;
    };

    inline int BcdToInt(uint8_t value)
    {
        return (value >> 4) * 10 + (value & 0x0F);
    }

    // Registers 0x00 .. 0x06
    inline Ds3231Time Ds3231Decode(const uint8_t reg[7])
    {
        Ds3231Time t;
        t.second = BcdToInt(reg[0] & 0x7F);
        t.minute = BcdToInt(reg[1] & 0x7F);

        if(reg[2] & 0x40)
        {
            // 12 hour mode: bit 5 is PM, 12 stands for 0
            int hour = BcdToInt(reg[2] & 0x1F) % 12;
            t.hour = (reg[2] & 0x20) ? hour + 12 : hour;
        }
        else
        {
            t.hour = BcdToInt(reg[2] & 0x3F);
        }

        t.day = BcdToInt(reg[4] & 0x3F);
        t.month = BcdToInt(reg[5] & 0x1F);   // bit 7 is the century
        t.year = 2000 + BcdToInt(reg[6]);
        return t;
    }

    // Registers 0x11 and 0x12: signed, a quarter degree per step
    inline float Ds3231Temperature(uint8_t msb, uint8_t lsb)
    {
        int16_t raw = (int16_t)(((uint16_t)msb << 8) | lsb);
        return (float)(raw >> 6) * 0.25f;
    }

    // ---- MCP4728 --------------------------------------------------------

    // A read returns 24 bytes: per channel three bytes of the output register
    // followed by three of the EEPROM. The upper four bits of the second byte
    // are configuration.
    inline uint16_t Mcp4728ChannelValue(const uint8_t data[24], uint8_t channel)
    {
        if(channel > 3)
            return 0;

        return (uint16_t)(((data[channel * 6 + 1] & 0x0F) << 8) | data[channel * 6 + 2]);
    }

    // ---- Si47xx ---------------------------------------------------------

    // Answer to POWER_UP with FUNC = 15 (query library id), eight bytes:
    // status, part number, firmware major, firmware minor, 2 x reserved,
    // chip revision, library id. Writes e.g. "Si4735-B20".
    inline bool Si47xxPartName(const uint8_t response[8], char *out, size_t outSize)
    {
        if(out == nullptr || outSize < 11)
            return false;

        bool ready = (response[0] & 0x80) != 0;                     // CTS
        bool digits = response[2] >= '0' && response[2] <= '9'
                   && response[3] >= '0' && response[3] <= '9';
        bool revision = response[6] >= 'A' && response[6] <= 'Z';
        bool twoDigits = response[1] <= 99;

        if(!ready || !digits || !revision || !twoDigits)
            return false;

        // The part number is the last two digits, as a number: 35 (0x23) = Si4735
        snprintf(out, outSize, "Si47%02u-%c%c%c", (unsigned)response[1], (char)response[6], (char)response[2], (char)response[3]);
        return true;
    }

    // ---- Rules ----------------------------------------------------------

    enum class DeviceState
    {
        Found,      // registered by the application and answering
        Missing,    // registered, but nothing answers on the address
        Unknown,    // answers, but the application did not register it
        NoAnswer    // was there at the scan, the last read failed
    };

    // lastReadOk is true as long as nothing was read yet
    inline DeviceState GetDeviceState(bool expected, bool inScan, bool lastReadOk)
    {
        if(!inScan)
            return expected ? DeviceState::Missing : DeviceState::Unknown;

        if(!lastReadOk)
            return DeviceState::NoAnswer;

        return expected ? DeviceState::Found : DeviceState::Unknown;
    }

    // Devices are only read while somebody looks at the page (it polls), and
    // each of them at most twice a second. Unsigned subtraction keeps this
    // right when millis() wraps.
    const uint32_t PAGE_OPEN_MS = 5000;
    const uint32_t READ_INTERVAL_MS = 500;

    inline bool ReadDue(uint32_t now, uint32_t lastRead, uint32_t lastPoll)
    {
        return (now - lastPoll) < PAGE_OPEN_MS && (now - lastRead) >= READ_INTERVAL_MS;
    }

    // Largest value of the last windowMs: "how long did the longest loop
    // take lately". A peak older than the window gives way to the next
    // value; with nothing new for two windows there is nothing to tell.
    class RecentMax
    {
        public:
            explicit RecentMax(uint32_t windowMs) : _windowMs(windowMs) {}

            void Add(uint32_t value, uint32_t now)
            {
                if(!_any || value >= _max || (uint32_t)(now - _at) > _windowMs)
                {
                    _max = value;
                    _at = now;
                    _any = true;
                }
            }

            uint32_t Get(uint32_t now) const
            {
                if(!_any || (uint32_t)(now - _at) > 2 * _windowMs)
                    return 0;

                return _max;
            }

        private:
            uint32_t _windowMs;
            uint32_t _max = 0;
            uint32_t _at = 0;
            bool _any = false;
    };

    // Is the application calling Loop()? Asked from the web task, while the
    // loop runs in another one: the loop's time stamp may be newer than the
    // clock value the caller took a moment earlier. That is "just ran", not
    // "four billion milliseconds ago".
    const int32_t LOOP_ALIVE_MS = 2000;

    inline bool LoopRunning(bool looped, uint32_t now, uint32_t lastLoop)
    {
        return looped && (int32_t)(now - lastLoop) < LOOP_ALIVE_MS;
    }

    // Does this start run in debug mode? Either the page left its marker for
    // one start (and it could be removed), or the application forces it, with
    // a hardware switch for example. Never in an application that does not
    // look at the mode: it would simply run.
    inline bool StartInDebugMode(bool modeEnabled, bool markerRemoved, bool forced)
    {
        return modeEnabled && (markerRemoved || forced);
    }

    // May a device be read right now? debugReady: the application is off and
    // the library owns the buses. handPicked: somebody chose the type on the
    // page, so it may be wrong; then it is only read next to a running
    // application if reading sends nothing to the device (safeToGuess).
    inline bool ReadAllowed(bool debugReady, bool readableWhileRunning, bool handPicked, bool safeToGuess)
    {
        if(debugReady)
            return true;

        return readableWhileRunning && (!handPicked || safeToGuess);
    }

    // May the page change this pin by hand?
    inline bool PinSwitchable(bool debugMode, bool validOutputPin, bool reserved, bool ownedByPeripheral, bool lockedByApp, bool ownedByDevice)
    {
        return debugMode && validOutputPin && !reserved && !ownedByPeripheral && !lockedByApp && !ownedByDevice;
    }

    // One bit per output of a device, bit 0 is output 0
    const uint32_t ALL_OUTPUTS = 0xFFFFFFFFu;

    // Which outputs of a device may be set? What the application declared
    // counts. Without that, the pins of a bidirectional device (a port
    // expander) the application registered are taken for inputs, and a device
    // it does not know may be switched: that is how to find out what it is.
    inline uint32_t OutputMask(bool registered, bool bidirectional, bool declared, uint32_t declaredMask)
    {
        if(declared)
            return declaredMask;

        return registered && bidirectional ? 0 : ALL_OUTPUTS;
    }

    // May the page set this output of a device?
    inline bool OutputWriteAllowed(bool debugMode, bool typeHasWrite, uint8_t output, uint8_t outputCount, uint32_t value, uint16_t maxValue, uint32_t outputMask)
    {
        bool declared = output < 32 ? ((outputMask >> output) & 1) != 0 : outputMask == ALL_OUTPUTS;
        return debugMode && typeHasWrite && declared && output < outputCount && value <= maxValue;
    }

    // What was last written to the outputs of a device that only tells the
    // levels of its pins. Those are something else: an LED that is lit pulls
    // its pin so low that it reads 0, and writing that back for the next
    // output would switch the LED off.
    struct OutputLatch
    {
        bool known = false;
        uint32_t bits = 0;

        // What to start from: the last write, or the levels before the first
        uint32_t Base(uint32_t level) const { return known ? bits : level; }
        void Set(uint32_t written) { known = true; bits = written; }
        void Forget() { known = false; bits = 0; }
    };

    // New port byte of a PCF8574 when one output changes. level is what was
    // last written, or what the pins read if that is not known. Pins that are no outputs are always written 1: that
    // releases them. Writing back the 0 of a button that is being pressed
    // would hold the pin low after the button is let go.
    inline uint8_t Pcf8574Byte(uint8_t level, uint8_t output, bool high, uint32_t outputMask)
    {
        uint8_t bit = (uint8_t)(1u << (output & 7));
        uint8_t value = high ? (uint8_t)(level | bit) : (uint8_t)(level & ~bit);
        return (uint8_t)(value | (uint8_t)~outputMask);
    }
}

#endif
