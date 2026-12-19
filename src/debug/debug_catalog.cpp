#if defined(ESP32)

#include "debug_catalog.hpp"
#include "debug_logic.hpp"

namespace
{
    using pmDebug::Reading;

    // ---- Bus helpers. All of them return false when the device is silent.

    bool readBytes(TwoWire &wire, uint8_t address, uint8_t *buffer, uint8_t count)
    {
        if(wire.requestFrom(address, count) != count)
        {
            while(wire.available())
                wire.read();
            return false;
        }

        for(uint8_t i = 0; i < count; i++)
            buffer[i] = wire.read();

        return true;
    }

    bool readRegisters(TwoWire &wire, uint8_t address, uint8_t reg, uint8_t *buffer, uint8_t count)
    {
        wire.beginTransmission(address);
        wire.write(reg);
        if(wire.endTransmission(false) != 0)
            return false;

        return readBytes(wire, address, buffer, count);
    }

    bool writeBytes(TwoWire &wire, uint8_t address, const uint8_t *data, uint8_t count)
    {
        wire.beginTransmission(address);
        wire.write(data, count);
        return wire.endTransmission() == 0;
    }

    bool readWord(TwoWire &wire, uint8_t address, uint8_t reg, uint16_t &value)
    {
        uint8_t raw[2];
        if(!readRegisters(wire, address, reg, raw, 2))
            return false;

        value = ((uint16_t)raw[0] << 8) | raw[1];
        return true;
    }

    String hexByte(uint8_t value)
    {
        char text[5];
        snprintf(text, sizeof(text), "0x%02X", value);
        return String(text);
    }

    // ---- PCF8574 / PCF8574A: eight quasi bidirectional pins

    bool pcf8574Read(TwoWire &wire, uint8_t address, bool, Reading &reading)
    {
        uint8_t value;
        if(!readBytes(wire, address, &value, 1))
            return false;

        reading.bitCount = 8;
        reading.bits = value;
        return true;
    }

    // A pin written 1 is an input with a weak pull-up, written 0 it pulls low
    bool pcf8574Write(TwoWire &wire, uint8_t address, uint8_t output, uint16_t value, uint32_t outputMask, pmDebugLogic::OutputLatch &latch)
    {
        uint8_t state;
        if(!readBytes(wire, address, &state, 1))
            return false;

        state = pmDebugLogic::Pcf8574Byte((uint8_t)latch.Base(state), output, value != 0, outputMask);
        if(!writeBytes(wire, address, &state, 1))
            return false;

        latch.Set(state);
        return true;
    }

    // ---- MCP23017: sixteen pins, registers in the power-on layout (BANK = 0)

    bool mcp23017Read(TwoWire &wire, uint8_t address, bool, Reading &reading)
    {
        uint8_t ports[2];
        if(!readRegisters(wire, address, 0x12, ports, 2))
            return false;

        reading.bitCount = 16;
        reading.bits = ((uint32_t)ports[1] << 8) | ports[0];
        return true;
    }

    // ---- INA219: voltage and current sensor

    bool ina219Read(TwoWire &wire, uint8_t address, bool, Reading &reading)
    {
        uint16_t shunt, bus;
        if(!readWord(wire, address, 0x01, shunt) || !readWord(wire, address, 0x02, bus))
            return false;

        int32_t busMilliVolts = pmDebugLogic::Ina219BusMilliVolts(bus);
        int32_t shuntMicroVolts = pmDebugLogic::Ina219ShuntMicroVolts(shunt);
        int32_t milliAmps = pmDebugLogic::Ina219MilliAmps(shuntMicroVolts);

        reading.Add("Bus voltage", String(busMilliVolts / 1000.0f, 3), "V");
        reading.Add("Shunt voltage", String(shuntMicroVolts / 1000.0f, 2), "mV");
        reading.Add("Current (0.1 Ohm shunt assumed)", String(milliAmps), "mA");
        reading.Add("Power", String((int32_t)((int64_t)busMilliVolts * milliAmps / 1000)), "mW");
        return true;
    }

    // ---- BMP180: temperature and pressure

    bool bmp180Identify(TwoWire &wire, uint8_t address)
    {
        uint8_t id;
        return readRegisters(wire, address, 0xD0, &id, 1) && id == 0x55;
    }

    // A measurement is "start, wait, fetch". The application's own driver
    // does the same, so this type is not read while it runs.
    bool bmp180Read(TwoWire &wire, uint8_t address, bool, Reading &reading)
    {
        uint8_t id;
        if(!readRegisters(wire, address, 0xD0, &id, 1))
            return false;

        // Eleven calibration words, fetched one by one as the data sheet
        // shows it. Read in one go the chip gave wrong values and ran the
        // bus into its timeout.
        uint8_t raw[22];
        for(uint8_t index = 0; index < 11; index++)
        {
            if(!readRegisters(wire, address, (uint8_t)(0xAA + index * 2), raw + index * 2, 2))
                return false;
        }

        // Not "word": Arduino has a macro of that name, which won silently
        auto calibrationWord = [&raw](int index) { return (uint16_t)(((uint16_t)raw[index * 2] << 8) | raw[index * 2 + 1]); };

        pmDebugLogic::Bmp180Calibration c;
        c.ac1 = (int16_t)calibrationWord(0);
        c.ac2 = (int16_t)calibrationWord(1);
        c.ac3 = (int16_t)calibrationWord(2);
        c.ac4 = calibrationWord(3);
        c.ac5 = calibrationWord(4);
        c.ac6 = calibrationWord(5);
        c.b1 = (int16_t)calibrationWord(6);
        c.b2 = (int16_t)calibrationWord(7);
        c.mb = (int16_t)calibrationWord(8);
        c.mc = (int16_t)calibrationWord(9);
        c.md = (int16_t)calibrationWord(10);

        const uint8_t startTemperature[2] = {0xF4, 0x2E};
        if(!writeBytes(wire, address, startTemperature, 2))
            return false;
        delay(6);   // a conversion takes up to 4.5 ms, delay() may return a tick early

        uint8_t result[2];
        if(!readRegisters(wire, address, 0xF6, result, 2))
            return false;
        int32_t ut = ((int32_t)result[0] << 8) | result[1];

        // Lowest resolution: one sample, 4.5 ms
        const uint8_t startPressure[2] = {0xF4, 0x34};
        if(!writeBytes(wire, address, startPressure, 2))
            return false;
        delay(6);   // a conversion takes up to 4.5 ms, delay() may return a tick early

        if(!readRegisters(wire, address, 0xF6, result, 2))
            return false;
        int32_t up = ((int32_t)result[0] << 8) | result[1];

        pmDebugLogic::Bmp180Result r = pmDebugLogic::Bmp180Compensate(c, ut, up, 0);

        reading.Add("Chip ID", hexByte(id) + (id == 0x55 ? "" : " (not a BMP180)"));
        reading.Add("Temperature", String(r.temperatureTenths / 10.0f, 1), "C");
        reading.Add("Pressure", String(r.pressurePa / 100.0f, 1), "hPa");

        // What the chip delivered, to check the numbers above by hand
        reading.Add("Raw", "UT " + String(ut) + ", UP " + String(up));
        String calibration;
        for(int index = 0; index < 11; index++)
            calibration += (index > 0 ? " " : "") + String(index == 3 || index == 4 || index == 5 ? (int32_t)calibrationWord(index) : (int32_t)(int16_t)calibrationWord(index));
        reading.Add("Calibration", calibration);
        return true;
    }

    // ---- DS3231: real time clock

    bool ds3231Read(TwoWire &wire, uint8_t address, bool, Reading &reading)
    {
        uint8_t time[7];
        uint8_t status;
        uint8_t temperature[2];

        if(!readRegisters(wire, address, 0x00, time, 7)
        || !readRegisters(wire, address, 0x0F, &status, 1)
        || !readRegisters(wire, address, 0x11, temperature, 2))
            return false;

        pmDebugLogic::Ds3231Time t = pmDebugLogic::Ds3231Decode(time);

        char text[12];
        snprintf(text, sizeof(text), "%04d-%02d-%02d", t.year, t.month, t.day);
        reading.Add("Date", text);
        snprintf(text, sizeof(text), "%02d:%02d:%02d", t.hour, t.minute, t.second);
        reading.Add("Time", text);
        reading.Add("Temperature", String(pmDebugLogic::Ds3231Temperature(temperature[0], temperature[1]), 2), "C");
        reading.Add("Oscillator stopped (time not trustworthy)", (status & 0x80) ? "yes" : "no");
        return true;
    }

    // ---- MCP4728: four channel DAC

    bool mcp4728Read(TwoWire &wire, uint8_t address, bool, Reading &reading)
    {
        uint8_t data[24];
        if(!readBytes(wire, address, data, 24))
            return false;

        static const char *names[4] = {"Channel A", "Channel B", "Channel C", "Channel D"};
        for(uint8_t channel = 0; channel < 4; channel++)
        {
            uint16_t value = pmDebugLogic::Mcp4728ChannelValue(data, channel);
            reading.Add(names[channel], String(value), "of 4095");
            reading.outputs.push_back(value);
        }

        return true;
    }

    // Multi-write of one channel. Reference voltage, power-down and gain
    // stay as they are.
    bool mcp4728Write(TwoWire &wire, uint8_t address, uint8_t output, uint16_t value, uint32_t, pmDebugLogic::OutputLatch &)
    {
        uint8_t data[24];
        if(!readBytes(wire, address, data, 24))
            return false;

        uint8_t command[3];
        command[0] = (uint8_t)(0x40 | (output << 1));
        command[1] = (uint8_t)((data[output * 6 + 1] & 0xF0) | ((value >> 8) & 0x0F));
        command[2] = (uint8_t)(value & 0xFF);
        return writeBytes(wire, address, command, 3);
    }

    // ---- Si47xx: radio receiver

    // Waits for "clear to send" and fetches the answer of a command
    bool si47xxResponse(TwoWire &wire, uint8_t address, uint8_t *buffer, uint8_t count)
    {
        for(int attempt = 0; attempt < 10; attempt++)
        {
            delay(2);

            if(!readBytes(wire, address, buffer, count))
                return false;

            if(buffer[0] & 0x80)
                return true;
        }

        return false;
    }

    // The chip only answers to commands, so it is asked in debug mode only.
    // Powered down (after a reset) it tells its type on POWER_UP with
    // FUNC = 15 and stays powered down. Up and running it knows GET_REV.
    bool si47xxRead(TwoWire &wire, uint8_t address, bool debugMode, Reading &reading)
    {
        if(!debugMode)
            return false;

        char name[16];
        uint8_t response[9] = {0};

        const uint8_t queryLibraryId[3] = {0x01, 0x0F, 0x05};
        if(!writeBytes(wire, address, queryLibraryId, 3))
            return false;

        if(si47xxResponse(wire, address, response, 8) && pmDebugLogic::Si47xxPartName(response, name, sizeof(name)))
        {
            reading.Add("Part", name);
            reading.Add("State", "powered down");
            return true;
        }

        const uint8_t getRevision = 0x10;
        if(!writeBytes(wire, address, &getRevision, 1) || !si47xxResponse(wire, address, response, 9))
            return false;

        // Same fields as above, the chip revision sits two bytes further back
        response[6] = response[8];
        if(!pmDebugLogic::Si47xxPartName(response, name, sizeof(name)))
            return false;

        reading.Add("Part", name);
        reading.Add("State", "powered up");
        return true;
    }
}

namespace pmDebug
{
    const std::vector<DeviceType> &BuiltinTypes()
    {
        static const std::vector<DeviceType> types = {
            // name       first last  running  identify        read          outputs max   write         safeToGuess, bidirectional
            {"PCF8574",   0x20, 0x27, true,    nullptr,        pcf8574Read,  8,      1,    pcf8574Write, true, true},
            {"PCF8574A",  0x38, 0x3F, true,    nullptr,        pcf8574Read,  8,      1,    pcf8574Write, true, true},
            {"MCP23017",  0x20, 0x27, true,    nullptr,        mcp23017Read, 0,      0,    nullptr},
            {"INA219",    0x40, 0x4F, true,    nullptr,        ina219Read,   0,      0,    nullptr},
            {"BMP180",    0x77, 0x77, false,   bmp180Identify, bmp180Read,   0,      0,    nullptr},
            {"DS3231",    0x68, 0x68, true,    nullptr,        ds3231Read,   0,      0,    nullptr},
            {"MCP4728",   0x60, 0x67, true,    nullptr,        mcp4728Read,  4,      4095, mcp4728Write, true},
            {"Si47xx",    0x11, 0x11, false,   nullptr,        si47xxRead,   0,      0,    nullptr},
            {"Si47xx",    0x63, 0x63, false,   nullptr,        si47xxRead,   0,      0,    nullptr},
        };

        return types;
    }

    const std::vector<KnownAddress> &KnownAddresses()
    {
        static const std::vector<KnownAddress> known = {
            {0x27, 0x27, "HD44780 LCD backpack (PCF8574)"},
            {0x3F, 0x3F, "HD44780 LCD backpack (PCF8574A)"},
            {0x38, 0x38, "AHT20"},
            {0x3C, 0x3D, "SSD1306 / SH1106 display"},
            {0x40, 0x7F, "PCA9685"},
            {0x44, 0x45, "SHT3x"},
            {0x48, 0x4B, "ADS1115"},
            {0x48, 0x4F, "LM75"},
            {0x50, 0x57, "AT24Cxx EEPROM"},
            {0x57, 0x57, "AT24C32 on a DS3231 board"},
            {0x58, 0x5F, "serial number of an AT24CSxx EEPROM (the EEPROM itself is 8 lower)"},
            {0x5A, 0x5A, "MPR121 / CCS811 / MLX90614"},
            {0x68, 0x69, "MPU6050 / DS1307"},
            {0x70, 0x77, "HT16K33 / TCA9548A"},
            {0x76, 0x77, "BME280 / BMP280"},
        };

        return known;
    }
}

#endif
