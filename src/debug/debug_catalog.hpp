// The device types the debug page knows out of the box.

#ifndef PMDEBUG_CATALOG_H
#define PMDEBUG_CATALOG_H

#if defined(ESP32)

#include "debug_types.hpp"

namespace pmDebug
{
    // Types with a read function: PCF8574, PCF8574A, MCP23017, INA219,
    // BMP180, DS3231, MCP4728, Si47xx
    const std::vector<DeviceType> &BuiltinTypes();

    // Common devices the page can only name
    const std::vector<KnownAddress> &KnownAddresses();
}

#endif
#endif
