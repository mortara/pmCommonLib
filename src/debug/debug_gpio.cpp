#if defined(ESP32)

#include "debug.hpp"
#include "driver/gpio.h"
#include "soc/gpio_reg.h"
#include "soc/soc_caps.h"

#if __has_include("soc/gpio_periph.h")
#include "soc/gpio_periph.h"
#endif

#if __has_include("soc/io_mux_reg.h")
#include "soc/io_mux_reg.h"
#endif

#if __has_include("esp32-hal-periman.h")
#include "esp32-hal-periman.h"
#define PMDEBUG_HAS_PERIMAN 1
#endif

#if __has_include("esp_private/esp_gpio_reserve.h")
#include "esp_private/esp_gpio_reserve.h"
#define PMDEBUG_HAS_GPIO_RESERVE 1
#endif

// Everything here only looks at registers. No pin is reconfigured by asking
// about it.

namespace
{
    bool inList(int pin, const int8_t *list, size_t count)
    {
        for(size_t i = 0; i < count; i++)
        {
            if(list[i] == pin)
                return true;
        }

        return false;
    }

    // Pins the chip samples at reset to decide how to boot
#if defined(CONFIG_IDF_TARGET_ESP32)
    const int8_t strappingPins[] = {0, 2, 5, 12, 15};
    const int8_t usbPins[] = {-1};
#elif defined(CONFIG_IDF_TARGET_ESP32S2)
    const int8_t strappingPins[] = {0, 45, 46};
    const int8_t usbPins[] = {19, 20};
#elif defined(CONFIG_IDF_TARGET_ESP32S3)
    const int8_t strappingPins[] = {0, 3, 45, 46};
    const int8_t usbPins[] = {19, 20};
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
    const int8_t strappingPins[] = {2, 8, 9};
    const int8_t usbPins[] = {18, 19};
#elif defined(CONFIG_IDF_TARGET_ESP32C6)
    const int8_t strappingPins[] = {4, 5, 8, 9, 15};
    const int8_t usbPins[] = {12, 13};
#elif defined(CONFIG_IDF_TARGET_ESP32H2)
    const int8_t strappingPins[] = {2, 3, 8, 9, 25};
    const int8_t usbPins[] = {26, 27};
#else
    const int8_t strappingPins[] = {-1};
    const int8_t usbPins[] = {-1};
#endif

    bool registerBit(uint32_t lowRegister, uint32_t highRegister, int pin)
    {
        if(pin < 32)
            return (REG_READ(lowRegister) >> pin) & 1;

        if(highRegister == 0)
            return false;

        return (REG_READ(highRegister) >> (pin - 32)) & 1;
    }
}

void pmDebugClass::DriveOutput(int pin, bool high)
{
    if(!pmDebugGpio::ValidOutput(pin))
        return;

    // The output latch can be set before the driver is switched on
    gpio_set_level((gpio_num_t)pin, high ? 1 : 0);
    pinMode(pin, OUTPUT);
    digitalWrite(pin, high ? HIGH : LOW);
}

namespace pmDebugGpio
{
    int PinCount()
    {
        return SOC_GPIO_PIN_COUNT;
    }

    bool Valid(int pin)
    {
        return pin >= 0 && pin < SOC_GPIO_PIN_COUNT && GPIO_IS_VALID_GPIO(pin);
    }

    bool ValidOutput(int pin)
    {
        return Valid(pin) && GPIO_IS_VALID_OUTPUT_GPIO(pin);
    }

    bool Reserved(int pin)
    {
#if defined(CONFIG_IDF_TARGET_ESP32S3) && (defined(CONFIG_SPIRAM_MODE_OCT) || defined(CONFIG_ESPTOOLPY_OCT_FLASH))
        // The upper data lines of octal flash or PSRAM. The chip does not
        // report them as reserved.
        if(pin >= 33 && pin <= 37)
            return true;
#endif

#ifdef PMDEBUG_HAS_GPIO_RESERVE
        return Valid(pin) && esp_gpio_is_reserved(1ULL << pin);
#else
        // Not known on this core: rather lock a pin too many than switch a
        // flash pin.
        return true;
#endif
    }

    bool Usb(int pin)
    {
        return inList(pin, usbPins, sizeof(usbPins));
    }

    bool Strapping(int pin)
    {
        return inList(pin, strappingPins, sizeof(strappingPins));
    }

    bool OwnedByPeripheral(int pin)
    {
#ifdef PMDEBUG_HAS_PERIMAN
        if(!Valid(pin))
            return false;

        peripheral_bus_type_t type = perimanGetPinBusType((uint8_t)pin);
        return type != ESP32_BUS_TYPE_INIT && type != ESP32_BUS_TYPE_GPIO;
#else
        return true;
#endif
    }

    String Use(int pin)
    {
#ifdef PMDEBUG_HAS_PERIMAN
        if(!Valid(pin))
            return "";

        peripheral_bus_type_t type = perimanGetPinBusType((uint8_t)pin);
        if(type == ESP32_BUS_TYPE_INIT)
            return "";

        const char *name = perimanGetTypeName(type);
        return name != nullptr ? String(name) : String("in use");
#else
        return "unknown";
#endif
    }

    bool IsOutput(int pin)
    {
        if(!Valid(pin))
            return false;

#ifdef GPIO_ENABLE1_REG
        return registerBit(GPIO_ENABLE_REG, GPIO_ENABLE1_REG, pin);
#else
        return registerBit(GPIO_ENABLE_REG, 0, pin);
#endif
    }

    bool InputEnabled(int pin)
    {
        if(!Valid(pin))
            return false;

#if defined(FUN_IE) && (defined(CONFIG_IDF_TARGET_ESP32) || defined(CONFIG_IDF_TARGET_ESP32S2) || defined(CONFIG_IDF_TARGET_ESP32S3) || defined(CONFIG_IDF_TARGET_ESP32C3) || defined(CONFIG_IDF_TARGET_ESP32C6))
        uint32_t muxRegister = GPIO_PIN_MUX_REG[pin];
        if(muxRegister == 0)
            return false;

        return REG_GET_BIT(muxRegister, FUN_IE) != 0;
#else
        return true;
#endif
    }

    int Level(int pin)
    {
        if(!Valid(pin))
            return -1;

        // The input register shows what is really on the pin, also for an
        // output or a bus line. Without the input stage only what the chip
        // itself drives is known.
        if(InputEnabled(pin))
            return gpio_get_level((gpio_num_t)pin);

        if(IsOutput(pin))
        {
#ifdef GPIO_OUT1_REG
            return registerBit(GPIO_OUT_REG, GPIO_OUT1_REG, pin) ? 1 : 0;
#else
            return registerBit(GPIO_OUT_REG, 0, pin) ? 1 : 0;
#endif
        }

        return -1;
    }
}

#endif
