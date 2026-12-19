// Host tests for the hardware independent part of the debug page.
// Run with:  pio test -e native   (needs a host C++ compiler, e.g. g++)

#include <unity.h>
#include "debug/debug_logic.hpp"

using namespace pmDebugLogic;

void setUp() {}
void tearDown() {}

void test_ina219_bus_voltage()
{
    TEST_ASSERT_EQUAL(4000, Ina219BusMilliVolts(0x1F40));
}

void test_ina219_shunt_voltage_is_signed()
{
    TEST_ASSERT_EQUAL(-10, Ina219ShuntMicroVolts(0xFFFF));
    TEST_ASSERT_EQUAL(10000, Ina219ShuntMicroVolts(1000));
}

void test_ina219_current_for_a_tenth_ohm_shunt()
{
    TEST_ASSERT_EQUAL(100, Ina219MilliAmps(10000));
}

void test_bmp180_datasheet_example()
{
    Bmp180Calibration c{408, -72, -14383, 32741, 32757, 23153, 6190, 4, -32768, -8711, 2868};
    Bmp180Result r = Bmp180Compensate(c, 27898, 23843, 0);
    TEST_ASSERT_EQUAL(150, r.temperatureTenths);
    TEST_ASSERT_EQUAL(69964, r.pressurePa);
}

void test_ds3231_decodes_bcd_time()
{
    uint8_t t[7] = {0x56, 0x34, 0x12, 0x03, 0x19, 0x12, 0x26};
    Ds3231Time d = Ds3231Decode(t);
    TEST_ASSERT_EQUAL(2026, d.year);
    TEST_ASSERT_EQUAL(12, d.month);
    TEST_ASSERT_EQUAL(19, d.day);
    TEST_ASSERT_EQUAL(12, d.hour);
    TEST_ASSERT_EQUAL(34, d.minute);
    TEST_ASSERT_EQUAL(56, d.second);
}

void test_ds3231_twelve_hour_mode()
{
    uint8_t pm[7] = {0x00, 0x00, 0x65, 0x01, 0x01, 0x01, 0x00};
    TEST_ASSERT_EQUAL(17, Ds3231Decode(pm).hour);

    uint8_t noon[7] = {0x00, 0x00, 0x72, 0x01, 0x01, 0x01, 0x00};
    TEST_ASSERT_EQUAL(12, Ds3231Decode(noon).hour);

    uint8_t midnight[7] = {0x00, 0x00, 0x52, 0x01, 0x01, 0x01, 0x00};
    TEST_ASSERT_EQUAL(0, Ds3231Decode(midnight).hour);
}

void test_ds3231_century_bit_is_not_part_of_the_month()
{
    uint8_t t[7] = {0x00, 0x00, 0x00, 0x01, 0x01, 0x92, 0x05};
    TEST_ASSERT_EQUAL(12, Ds3231Decode(t).month);
}

void test_ds3231_temperature()
{
    TEST_ASSERT_EQUAL_FLOAT(25.25f, Ds3231Temperature(0x19, 0x40));
    TEST_ASSERT_EQUAL_FLOAT(-0.25f, Ds3231Temperature(0xFF, 0xC0));
}

void test_mcp4728_channel_value_ignores_config_bits()
{
    uint8_t m[24] = {0};
    m[6 + 1] = 0x8A;
    m[6 + 2] = 0xBC;
    TEST_ASSERT_EQUAL(0x0ABC, Mcp4728ChannelValue(m, 1));
    TEST_ASSERT_EQUAL(0, Mcp4728ChannelValue(m, 0));
    TEST_ASSERT_EQUAL(0, Mcp4728ChannelValue(m, 4));   // no such channel
}

void test_si47xx_part_name()
{
    uint8_t rev[8] = {0x80, 0x23, '2', '0', 0, 0, 'B', 0};
    char name[16];
    TEST_ASSERT_TRUE(Si47xxPartName(rev, name, sizeof(name)));
    TEST_ASSERT_EQUAL_STRING("Si4735-B20", name);
}

void test_si47xx_part_name_needs_room()
{
    uint8_t rev[8] = {0x80, 0x23, '2', '0', 0, 0, 'B', 0};
    char name[4];
    TEST_ASSERT_FALSE(Si47xxPartName(rev, name, sizeof(name)));
}

void test_si47xx_part_name_rejects_garbage()
{
    // A bus that reads all ones, or a chip that is not ready (CTS clear)
    uint8_t ones[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    uint8_t busy[8] = {0x00, 0x23, '2', '0', 0, 0, 'B', 0};
    char name[16];
    TEST_ASSERT_FALSE(Si47xxPartName(ones, name, sizeof(name)));
    TEST_ASSERT_FALSE(Si47xxPartName(busy, name, sizeof(name)));
}

void test_device_state()
{
    TEST_ASSERT_TRUE(DeviceState::Found    == GetDeviceState(true,  true,  true));
    TEST_ASSERT_TRUE(DeviceState::Missing  == GetDeviceState(true,  false, true));
    TEST_ASSERT_TRUE(DeviceState::Unknown  == GetDeviceState(false, true,  true));
}

void test_device_that_stops_answering_is_reported()
{
    TEST_ASSERT_TRUE(DeviceState::NoAnswer == GetDeviceState(true,  true, false));
    TEST_ASSERT_TRUE(DeviceState::NoAnswer == GetDeviceState(false, true, false));
    // Not in the scan at all: missing wins, there is nothing to read
    TEST_ASSERT_TRUE(DeviceState::Missing  == GetDeviceState(true,  false, false));
}

void test_read_is_due_while_the_page_is_open()
{
    TEST_ASSERT_TRUE(ReadDue(10000, 9400, 9000));
}

void test_read_is_not_due_too_early()
{
    TEST_ASSERT_FALSE(ReadDue(10000, 9600, 9000));
}

void test_read_stops_when_the_page_is_closed()
{
    TEST_ASSERT_FALSE(ReadDue(10000, 0, 4000));
}

void test_read_due_survives_millis_overflow()
{
    TEST_ASSERT_TRUE(ReadDue(100, 0xFFFFFD00u, 0xFFFFFFF0u));
}

void test_pin_is_switchable_in_debug_mode()
{
    TEST_ASSERT_TRUE(PinSwitchable(true, true, false, false, false, false));
}

void test_pin_is_never_switchable_while_the_application_runs()
{
    TEST_ASSERT_FALSE(PinSwitchable(false, true, false, false, false, false));
}

void test_pin_is_not_switchable_when_anything_claims_it()
{
    TEST_ASSERT_FALSE(PinSwitchable(true, false, false, false, false, false)); // input only
    TEST_ASSERT_FALSE(PinSwitchable(true, true,  true,  false, false, false)); // flash, PSRAM
    TEST_ASSERT_FALSE(PinSwitchable(true, true,  false, true,  false, false)); // I2C, SPI, UART ...
    TEST_ASSERT_FALSE(PinSwitchable(true, true,  false, false, true,  false)); // locked by the application
    TEST_ASSERT_FALSE(PinSwitchable(true, true,  false, false, false, true));  // CS, reset ... of a device
}

void test_output_write_allowed()
{
    TEST_ASSERT_TRUE(OutputWriteAllowed(true, true, 3, 4, 4095, 4095, ALL_OUTPUTS));
}

void test_output_write_rejected()
{
    TEST_ASSERT_FALSE(OutputWriteAllowed(false, true, 3, 4, 100, 4095, ALL_OUTPUTS));   // application running
    TEST_ASSERT_FALSE(OutputWriteAllowed(true,  true, 9, 8, 1, 1, ALL_OUTPUTS));        // no such output
    TEST_ASSERT_FALSE(OutputWriteAllowed(true,  true, 0, 4, 70000, 4095, ALL_OUTPUTS)); // value too large
    TEST_ASSERT_FALSE(OutputWriteAllowed(true,  false, 0, 0, 0, 0, ALL_OUTPUTS));       // type cannot write
}

void test_registered_type_is_read_next_to_the_application()
{
    TEST_ASSERT_TRUE(ReadAllowed(false, true, false, false));
}

void test_type_that_needs_debug_mode_is_not_read_next_to_the_application()
{
    TEST_ASSERT_FALSE(ReadAllowed(false, false, false, false));
    TEST_ASSERT_TRUE(ReadAllowed(true, false, false, false));
}

// A type somebody picked on the page may be wrong. Reading it must not send
// anything to a device that could be something else.
void test_guessed_type_is_only_read_if_reading_sends_nothing()
{
    TEST_ASSERT_FALSE(ReadAllowed(false, true, true, false));
    TEST_ASSERT_TRUE(ReadAllowed(false, true, true, true));
    TEST_ASSERT_TRUE(ReadAllowed(true, true, true, false));    // debug mode: allowed
}

void test_forced_debug_mode_starts_without_the_marker(void)
{
    // modeEnabled, marker found and removed, forced by the application
    TEST_ASSERT_TRUE(StartInDebugMode(true, false, true));
    TEST_ASSERT_TRUE(StartInDebugMode(true, true, false));
    TEST_ASSERT_FALSE(StartInDebugMode(true, false, false));
}

void test_debug_mode_never_starts_in_an_application_that_does_not_support_it(void)
{
    TEST_ASSERT_FALSE(StartInDebugMode(false, true, false));
    TEST_ASSERT_FALSE(StartInDebugMode(false, false, true));
}

void test_loop_counts_as_running_shortly_after_it_ran(void)
{
    TEST_ASSERT_TRUE(LoopRunning(true, 1000, 900));
    TEST_ASSERT_FALSE(LoopRunning(true, 5000, 900));
    TEST_ASSERT_FALSE(LoopRunning(false, 1000, 900));
}

void test_loop_that_ran_after_the_page_looked_at_the_clock_is_running(void)
{
    // The page asks from another task: the loop may run between its look at
    // the clock and its look at the loop's time stamp
    TEST_ASSERT_TRUE(LoopRunning(true, 999, 1000));
    TEST_ASSERT_TRUE(LoopRunning(true, 0xFFFFFFF0u, 0x00000010u));
}

void test_loop_running_survives_the_millis_overflow(void)
{
    TEST_ASSERT_TRUE(LoopRunning(true, 0x00000010u, 0xFFFFFFF0u));
}

void test_recent_max_keeps_the_largest_value_of_the_last_seconds(void)
{
    RecentMax longest(10000);

    longest.Add(5, 1000);
    longest.Add(3, 2000);
    TEST_ASSERT_EQUAL_UINT32(5, longest.Get(2500));

    longest.Add(8, 3000);
    TEST_ASSERT_EQUAL_UINT32(8, longest.Get(3500));
}

void test_recent_max_forgets_an_old_peak(void)
{
    RecentMax longest(10000);

    longest.Add(900, 1000);
    longest.Add(3, 11001);
    TEST_ASSERT_EQUAL_UINT32(3, longest.Get(11500));

    // Nothing new for a long time: nothing to tell
    TEST_ASSERT_EQUAL_UINT32(0, longest.Get(40000));
}

void test_registered_expander_has_no_outputs_until_the_application_names_them(void)
{
    // The pins of a PCF8574 may be buttons: nothing to switch by default
    TEST_ASSERT_EQUAL_HEX32(0, OutputMask(true, true, false, 0));
    TEST_ASSERT_EQUAL_HEX32(0x0F, OutputMask(true, true, true, 0x0F));
}

void test_outputs_of_a_dac_need_no_declaration(void)
{
    TEST_ASSERT_EQUAL_HEX32(ALL_OUTPUTS, OutputMask(true, false, false, 0));
    TEST_ASSERT_EQUAL_HEX32(0x07, OutputMask(true, false, true, 0x07));
}

void test_unregistered_expander_may_be_switched_to_find_out_what_it_is(void)
{
    TEST_ASSERT_EQUAL_HEX32(ALL_OUTPUTS, OutputMask(false, true, false, 0));
}

void test_only_declared_outputs_can_be_written(void)
{
    TEST_ASSERT_TRUE(OutputWriteAllowed(true, true, 1, 8, 1, 1, 0x02));
    TEST_ASSERT_FALSE(OutputWriteAllowed(true, true, 0, 8, 1, 1, 0x02));
    TEST_ASSERT_FALSE(OutputWriteAllowed(true, true, 1, 8, 1, 1, 0));
}

void test_expander_write_changes_one_output(void)
{
    TEST_ASSERT_EQUAL_HEX8(0xFB, Pcf8574Byte(0xFF, 2, false, 0xFF));
    TEST_ASSERT_EQUAL_HEX8(0x04, Pcf8574Byte(0x00, 2, true, 0xFF));
}

void test_expander_write_keeps_inputs_released(void)
{
    // Pin 7 is a button that is pressed right now (reads 0). Written back as
    // 0 it would stay "pressed" for good; an input is always written as 1.
    TEST_ASSERT_EQUAL_HEX8(0xF1, Pcf8574Byte(0x73, 1, false, 0x0F));
}

void test_second_led_does_not_switch_off_the_first(void)
{
    // A lit LED pulls its pin so low that it reads 0 although it was set to 1
    const uint8_t level = 0x00;
    OutputLatch latch;

    latch.Set(Pcf8574Byte((uint8_t)latch.Base(level), 0, true, 0xFF));
    TEST_ASSERT_EQUAL_HEX32(0x01, latch.Base(level));

    latch.Set(Pcf8574Byte((uint8_t)latch.Base(level), 3, true, 0xFF));
    TEST_ASSERT_EQUAL_HEX32(0x09, latch.Base(level));
}

void test_unknown_latch_starts_from_the_pin_levels(void)
{
    OutputLatch latch;
    TEST_ASSERT_FALSE(latch.known);
    TEST_ASSERT_EQUAL_HEX32(0xF3, latch.Base(0xF3));

    // A device that was unplugged starts with other values
    latch.Set(0x01);
    latch.Forget();
    TEST_ASSERT_EQUAL_HEX32(0xFF, latch.Base(0xFF));
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_ina219_bus_voltage);
    RUN_TEST(test_ina219_shunt_voltage_is_signed);
    RUN_TEST(test_ina219_current_for_a_tenth_ohm_shunt);
    RUN_TEST(test_bmp180_datasheet_example);
    RUN_TEST(test_ds3231_decodes_bcd_time);
    RUN_TEST(test_ds3231_twelve_hour_mode);
    RUN_TEST(test_ds3231_century_bit_is_not_part_of_the_month);
    RUN_TEST(test_ds3231_temperature);
    RUN_TEST(test_mcp4728_channel_value_ignores_config_bits);
    RUN_TEST(test_si47xx_part_name);
    RUN_TEST(test_si47xx_part_name_needs_room);
    RUN_TEST(test_si47xx_part_name_rejects_garbage);
    RUN_TEST(test_device_state);
    RUN_TEST(test_device_that_stops_answering_is_reported);
    RUN_TEST(test_read_is_due_while_the_page_is_open);
    RUN_TEST(test_read_is_not_due_too_early);
    RUN_TEST(test_read_stops_when_the_page_is_closed);
    RUN_TEST(test_read_due_survives_millis_overflow);
    RUN_TEST(test_pin_is_switchable_in_debug_mode);
    RUN_TEST(test_pin_is_never_switchable_while_the_application_runs);
    RUN_TEST(test_pin_is_not_switchable_when_anything_claims_it);
    RUN_TEST(test_output_write_allowed);
    RUN_TEST(test_output_write_rejected);
    RUN_TEST(test_registered_type_is_read_next_to_the_application);
    RUN_TEST(test_type_that_needs_debug_mode_is_not_read_next_to_the_application);
    RUN_TEST(test_guessed_type_is_only_read_if_reading_sends_nothing);
    RUN_TEST(test_loop_counts_as_running_shortly_after_it_ran);
    RUN_TEST(test_loop_that_ran_after_the_page_looked_at_the_clock_is_running);
    RUN_TEST(test_loop_running_survives_the_millis_overflow);
    RUN_TEST(test_recent_max_keeps_the_largest_value_of_the_last_seconds);
    RUN_TEST(test_recent_max_forgets_an_old_peak);
    RUN_TEST(test_registered_expander_has_no_outputs_until_the_application_names_them);
    RUN_TEST(test_outputs_of_a_dac_need_no_declaration);
    RUN_TEST(test_unregistered_expander_may_be_switched_to_find_out_what_it_is);
    RUN_TEST(test_only_declared_outputs_can_be_written);
    RUN_TEST(test_expander_write_changes_one_output);
    RUN_TEST(test_expander_write_keeps_inputs_released);
    RUN_TEST(test_second_led_does_not_switch_off_the_first);
    RUN_TEST(test_unknown_latch_starts_from_the_pin_levels);
    RUN_TEST(test_forced_debug_mode_starts_without_the_marker);
    RUN_TEST(test_debug_mode_never_starts_in_an_application_that_does_not_support_it);
    return UNITY_END();
}
