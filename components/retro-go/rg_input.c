#include "rg_system.h"
#include "rg_input.h"
#include "rg_i2c.h"

#include <stdlib.h>
#include <string.h>
#include <math.h>

#ifdef RG_GAMEPAD_BLUETOOTH //fix 2026-06-08
#include "drivers/input/rg_input_bluetooth.h"
#endif

#if defined(RG_GAMEPAD_ADC_MAP) || (defined(RG_BATTERY_DRIVER) && RG_BATTERY_DRIVER == 1)
#define RG_INPUT_USE_ADC 1
#else
#define RG_INPUT_USE_ADC 0
#endif

#ifdef ESP_PLATFORM
#include <driver/gpio.h>
#if RG_INPUT_USE_ADC
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"

// Keep older target profiles working with the IDF 6 attenuation names.
#ifndef ADC_ATTEN_DB_11
#if SOC_ADC_ATTEN_NUM <= 1
#define ADC_ATTEN_DB_11 ADC_ATTEN_DB_0
#else
#define ADC_ATTEN_DB_11 ADC_ATTEN_DB_12
#endif
#endif
#endif
#else
#include <SDL2/SDL.h>
#endif

#ifdef RG_GAMEPAD_ADC_MAP
static rg_keymap_adc_t keymap_adc[] = RG_GAMEPAD_ADC_MAP;
#endif
#ifdef RG_GAMEPAD_GPIO_MAP
static rg_keymap_gpio_t keymap_gpio[] = RG_GAMEPAD_GPIO_MAP;
#endif
#ifdef RG_GAMEPAD_I2C_MAP
static rg_keymap_i2c_t keymap_i2c[] = RG_GAMEPAD_I2C_MAP;
#endif
#ifdef RG_GAMEPAD_KBD_MAP
static rg_keymap_kbd_t keymap_kbd[] = RG_GAMEPAD_KBD_MAP;
#endif
#ifdef RG_GAMEPAD_SERIAL_MAP
static rg_keymap_serial_t keymap_serial[] = RG_GAMEPAD_SERIAL_MAP;
#endif
#ifdef RG_GAMEPAD_VIRT_MAP
static rg_keymap_virt_t keymap_virt[] = RG_GAMEPAD_VIRT_MAP;
#endif
static bool input_task_running = false;
static uint32_t gamepad_state = -1; // _Atomic
static uint32_t gamepad_mapped = 0;
static rg_battery_t battery_state = {0};

#ifdef RG_GAMEPAD_TOUCHSCREEN
#ifndef RG_TOUCH_GT911_ADDR
#define RG_TOUCH_GT911_ADDR 0x5D
#endif
#define GT911_REG_STATUS 0x814E
#define GT911_REG_POINT1 0x8150

static uint8_t touch_addr = RG_TOUCH_GT911_ADDR;

static uint32_t touch_map_point(int x, int y)
{
    uint32_t state = 0;

    if (x >= 80 && x < 135 && y >= 342 && y < 398) state |= RG_KEY_UP;
    if (x >= 80 && x < 135 && y >= 422 && y < 478) state |= RG_KEY_DOWN;
    if (x >= 25 && x < 85 && y >= 382 && y < 442) state |= RG_KEY_LEFT;
    if (x >= 130 && x < 190 && y >= 382 && y < 442) state |= RG_KEY_RIGHT;

    if (x >= 675 && x < 765 && y >= 342 && y < 432) state |= RG_KEY_A;
    if (x >= 585 && x < 675 && y >= 388 && y < 478) state |= RG_KEY_B;
    if (x >= 205 && x < 285 && y >= 352 && y < 410) state |= RG_KEY_L;
    if (x >= 515 && x < 595 && y >= 352 && y < 410) state |= RG_KEY_R;

    if (x >= 300 && x < 390 && y >= 422 && y < 478) state |= RG_KEY_SELECT;
    if (x >= 410 && x < 500 && y >= 422 && y < 478) state |= RG_KEY_START;
    if (x >= 315 && x < 390 && y >= 352 && y < 410) state |= RG_KEY_MENU;
    if (x >= 410 && x < 485 && y >= 352 && y < 410) state |= RG_KEY_OPTION;

    return state;
}

static bool touch_read_reg(uint16_t reg, void *data, size_t len)
{
    if (rg_i2c_read16(touch_addr, reg, data, len)) {
        return true;
    }
    touch_addr = (touch_addr == 0x5D) ? 0x14 : 0x5D;
    return rg_i2c_read16(touch_addr, reg, data, len);
}

static uint32_t touch_read_gamepad(void)
{
    uint8_t status = 0;
    if (!touch_read_reg(GT911_REG_STATUS, &status, 1) || !(status & 0x80)) {
        return 0;
    }

    uint8_t count = status & 0x0F;
    uint8_t points[5 * 8] = {0};
    uint32_t state = 0;

    if (count > 5) {
        count = 5;
    }

    if (count && touch_read_reg(GT911_REG_POINT1, points, count * 8)) {
        for (uint8_t i = 0; i < count; ++i) {
            uint8_t *p = points + i * 8;
            int x = p[0] | (p[1] << 8);
            int y = p[2] | (p[3] << 8);
            state |= touch_map_point(x, y);
        }
    }

    uint8_t clear = 0;
    rg_i2c_write16(touch_addr, GT911_REG_STATUS, &clear, 1);
    return state;
}
#endif

#define UPDATE_GLOBAL_MAP(keymap)                 \
    for (size_t i = 0; i < RG_COUNT(keymap); ++i) \
        gamepad_mapped |= keymap[i].key;          \

#if defined(ESP_PLATFORM) && RG_INPUT_USE_ADC
static adc_oneshot_unit_handle_t adc_unit_handles[2];

#if defined(RG_BATTERY_DRIVER) && RG_BATTERY_DRIVER == 1
static adc_cali_handle_t battery_adc_cali;
#endif

static inline int adc_unit_slot(adc_unit_t unit)
{
    if (unit == ADC_UNIT_1)
        return 0;
    if (unit == ADC_UNIT_2)
        return 1;
    return -1;
}

static bool adc_configure_channel(adc_unit_t unit, adc_channel_t channel, adc_atten_t attenuation)
{
    int slot = adc_unit_slot(unit);
    if (slot < 0)
    {
        RG_LOGE("Invalid ADC unit %d", (int)unit);
        return false;
    }

    if (!adc_unit_handles[slot])
    {
        const adc_oneshot_unit_init_cfg_t unit_config = {.unit_id = unit};
        esp_err_t err = adc_oneshot_new_unit(&unit_config, &adc_unit_handles[slot]);
        if (err != ESP_OK)
        {
            RG_LOGE("Failed to initialize ADC unit %d: %s", (int)unit, esp_err_to_name(err));
            return false;
        }
    }

    const adc_oneshot_chan_cfg_t channel_config = {
        .atten = attenuation,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    esp_err_t err = adc_oneshot_config_channel(adc_unit_handles[slot], channel, &channel_config);
    if (err != ESP_OK)
    {
        RG_LOGE("Failed to configure ADC%d channel %d: %s", (int)unit + 1, (int)channel,
            esp_err_to_name(err));
        return false;
    }
    return true;
}

static inline int adc_get_raw(adc_unit_t unit, adc_channel_t channel)
{
    int slot = adc_unit_slot(unit);
    int value = -1;
    if (slot < 0 || !adc_unit_handles[slot])
    {
        RG_LOGE("ADC unit %d is not initialized", (int)unit);
        return -1;
    }

    esp_err_t err = adc_oneshot_read(adc_unit_handles[slot], channel, &value);
    if (err != ESP_OK)
    {
        RG_LOGE("ADC%d channel %d read failed: %s", (int)unit + 1, (int)channel,
            esp_err_to_name(err));
        return -1;
    }
    return value;
}

#if defined(RG_BATTERY_DRIVER) && RG_BATTERY_DRIVER == 1
static void adc_init_battery_calibration(adc_unit_t unit, adc_channel_t channel, adc_atten_t attenuation)
{
    esp_err_t err = ESP_ERR_NOT_SUPPORTED;
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    const adc_cali_curve_fitting_config_t calibration_config = {
        .unit_id = unit,
        .chan = channel,
        .atten = attenuation,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    err = adc_cali_create_scheme_curve_fitting(&calibration_config, &battery_adc_cali);
#elif ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
    const adc_cali_line_fitting_config_t calibration_config = {
        .unit_id = unit,
        .atten = attenuation,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    err = adc_cali_create_scheme_line_fitting(&calibration_config, &battery_adc_cali);
#endif
    if (err != ESP_OK)
    {
        battery_adc_cali = NULL;
        RG_LOGW("ADC battery calibration unavailable: %s", esp_err_to_name(err));
    }
}
#endif
#endif

bool rg_input_read_battery_raw(rg_battery_t *out)
{
#if defined(RG_BATTERY_DRIVER) && (RG_BATTERY_DRIVER == 1 || RG_BATTERY_DRIVER == 2)
    uint32_t raw_value = 0;
    bool present = true;
    bool charging = false;

#if RG_BATTERY_DRIVER == 1 /* ADC */
    for (int i = 0; i < 4; ++i)
    {
        int value = adc_get_raw(RG_BATTERY_ADC_UNIT, RG_BATTERY_ADC_CHANNEL);
        if (value < 0)
            return false;
        int voltage_mv = 0;
        if (!battery_adc_cali || adc_cali_chan_raw_to_voltage(battery_adc_cali,
                RG_BATTERY_ADC_CHANNEL, value, &voltage_mv) != ESP_OK)
            return false;
        raw_value += voltage_mv;
    }
    raw_value /= 4;
#else /* I2C */
    uint8_t data[5];
    if (!rg_i2c_read(0x20, -1, &data, 5))
        return false;
    raw_value = data[4];
    charging = data[4] == 255;
#endif

    if (!out)
        return true;

    *out = (rg_battery_t){
        .level = RG_MAX(0.f, RG_MIN(100.f, RG_BATTERY_CALC_PERCENT(raw_value))),
        .volts = RG_BATTERY_CALC_VOLTAGE(raw_value),
        .present = present,
        .charging = charging,
    };
    return true;
#else
    (void)out;
    return false;
#endif
}

bool rg_input_read_gamepad_raw(uint32_t *out)
{
    uint32_t state = 0;

#if defined(RG_GAMEPAD_ADC_MAP)
    static int old_adc_values[RG_COUNT(keymap_adc)];
    for (size_t i = 0; i < RG_COUNT(keymap_adc); ++i)
    {
        const rg_keymap_adc_t *mapping = &keymap_adc[i];
        int value = adc_get_raw(mapping->unit, mapping->channel);
        if (value >= mapping->min && value <= mapping->max)
        {
            if (abs(old_adc_values[i] - value) < RG_GAMEPAD_ADC_FILTER_WINDOW)
                state |= mapping->key;
            // else
            //     RG_LOGD("Rejected input: %d", old_adc_values[i] - value);
            old_adc_values[i] = value;
        }
    }
#endif

#if defined(RG_GAMEPAD_GPIO_MAP)
    for (size_t i = 0; i < RG_COUNT(keymap_gpio); ++i)
    {
        const rg_keymap_gpio_t *mapping = &keymap_gpio[i];
        if (gpio_get_level(mapping->num) == mapping->level)
            state |= mapping->key;
    }
#endif

#if defined(RG_GAMEPAD_I2C_MAP)
    uint32_t buttons = 0;
#if defined(RG_I2C_GPIO_DRIVER)
    int data0 = rg_i2c_gpio_read_port(0), data1 = rg_i2c_gpio_read_port(1);
    if (data0 > -1) // && data1 > -1)
    {
        buttons = (data1 << 8) | (data0);
#elif defined(RG_TARGET_T_DECK_PLUS)
    uint8_t data[5];
    if (rg_i2c_read(T_DECK_KBD_ADDRESS, -1, &data, 5))
    {
        buttons = ((data[0] << 25) | (data[1] << 18) | (data[2] << 11) | ((data[3] & 0xF8) << 4) | (data[4]));
#else
    uint8_t data[5];
    if (rg_i2c_read(RG_I2C_GPIO_ADDR, -1, &data, 5))
    {
        buttons = (data[2] << 8) | (data[1]);
#endif
        for (size_t i = 0; i < RG_COUNT(keymap_i2c); ++i)
        {
            const rg_keymap_i2c_t *mapping = &keymap_i2c[i];
            if (((buttons >> mapping->num) & 1) == mapping->level)
                state |= mapping->key;
        }
    }
#endif

#if defined(RG_GAMEPAD_KBD_MAP)
#ifdef RG_TARGET_SDL2
    int numkeys = 0;
    const uint8_t *keys = SDL_GetKeyboardState(&numkeys);
    for (size_t i = 0; i < RG_COUNT(keymap_kbd); ++i)
    {
        const rg_keymap_kbd_t *mapping = &keymap_kbd[i];
        if (mapping->src < 0 || mapping->src >= numkeys)
            continue;
        if (keys[mapping->src])
            state |= mapping->key;
    }
#else
#warning "not implemented"
#endif
#endif

#if defined(RG_GAMEPAD_SERIAL_MAP)
    gpio_set_level(RG_GPIO_GAMEPAD_LATCH, 0);
    rg_usleep(5);
    gpio_set_level(RG_GPIO_GAMEPAD_LATCH, 1);
    rg_usleep(1);
    uint32_t buttons = 0;
    for (int i = 0; i < 16; i++)
    {
        buttons |= gpio_get_level(RG_GPIO_GAMEPAD_DATA) << (15 - i);
        gpio_set_level(RG_GPIO_GAMEPAD_CLOCK, 0);
        rg_usleep(1);
        gpio_set_level(RG_GPIO_GAMEPAD_CLOCK, 1);
        rg_usleep(1);
    }
    for (size_t i = 0; i < RG_COUNT(keymap_serial); ++i)
    {
        const rg_keymap_serial_t *mapping = &keymap_serial[i];
        if (((buttons >> mapping->num) & 1) == mapping->level)
            state |= mapping->key;
    }
#endif

#if defined(RG_GAMEPAD_TOUCHSCREEN)
    state |= touch_read_gamepad();
#endif

#ifdef RG_GAMEPAD_BLUETOOTH //fix 2026-06-08
    state |= rg_input_bluetooth_read();
#endif

#if defined(RG_GAMEPAD_VIRT_MAP)
    for (size_t i = 0; i < RG_COUNT(keymap_virt); ++i)
    {
        if (state == keymap_virt[i].src)
            state = keymap_virt[i].key;
    }
#endif

    if (out)
        *out = state;
    return true;
}

static void input_task(void *arg)
{
    uint8_t debounce[RG_KEY_COUNT];
    uint32_t local_gamepad_state = 0;
    uint32_t state;
    int64_t next_battery_update = 0;
#if defined(RG_TARGET_DNESP32S31)
    int previous_a_level = -1;
    int previous_b_level = -1;
    int previous_a_raw = -1;
    int previous_b_raw = -1;
    int previous_a_state = -1;
    int previous_b_state = -1;
    int64_t next_button_diag = 0;
#endif

    // Start the task with debounce history full to allow a button held during boot to be detected
    memset(debounce, 0xFF, sizeof(debounce));
    input_task_running = true;

    while (input_task_running)
    {
        if (rg_input_read_gamepad_raw(&state))
        {
            for (int i = 0; i < RG_KEY_COUNT; ++i)
            {
                uint32_t val = ((debounce[i] << 1) | ((state >> i) & 1));
                debounce[i] = val & 0xFF;

                if ((val & ((1 << RG_GAMEPAD_DEBOUNCE_PRESS) - 1)) == ((1 << RG_GAMEPAD_DEBOUNCE_PRESS) - 1))
                {
                    local_gamepad_state |= (1 << i); // Pressed
                }
                else if ((val & ((1 << RG_GAMEPAD_DEBOUNCE_RELEASE) - 1)) == 0)
                {
                    local_gamepad_state &= ~(1 << i); // Released
                }
            }
            gamepad_state = local_gamepad_state;

#if defined(RG_TARGET_DNESP32S31)
            int64_t now = rg_system_timer();
            int a_level = gpio_get_level(GPIO_NUM_10);
            int b_level = gpio_get_level(GPIO_NUM_11);
            int a_raw = (state & RG_KEY_A) != 0;
            int b_raw = (state & RG_KEY_B) != 0;
            int a_state = (local_gamepad_state & RG_KEY_A) != 0;
            int b_state = (local_gamepad_state & RG_KEY_B) != 0;

            if (a_level != previous_a_level || b_level != previous_b_level ||
                a_raw != previous_a_raw || b_raw != previous_b_raw ||
                a_state != previous_a_state || b_state != previous_b_state ||
                now >= next_button_diag)
            {
                RG_LOGI("Button diag (I2C KEY1=DOWN/KEY3=UP, GPIO A=10/B=11): GPIO10 level=%d, GPIO11 level=%d; A raw=%d state=%d; B raw=%d state=%d",
                        a_level, b_level, a_raw, a_state, b_raw, b_state);
                previous_a_level = a_level;
                previous_b_level = b_level;
                previous_a_raw = a_raw;
                previous_b_raw = b_raw;
                previous_a_state = a_state;
                previous_b_state = b_state;
                next_button_diag = now + 1000000;
            }
#endif
        }

        if (rg_system_timer() >= next_battery_update)
        {
            rg_battery_t temp = {0};
            if (rg_input_read_battery_raw(&temp))
            {
                if (fabsf(battery_state.level - temp.level) < RG_BATTERY_UPDATE_THRESHOLD)
                    temp.level = battery_state.level;
                if (fabsf(battery_state.volts - temp.volts) < RG_BATTERY_UPDATE_THRESHOLD_VOLT)
                    temp.volts = battery_state.volts;
            }
            battery_state = temp;
            next_battery_update = rg_system_timer() + 2 * 1000000; // update every 2 seconds
        }

        rg_task_delay(10);
    }

    input_task_running = false;
    gamepad_state = -1;
}

void rg_input_init(void)
{
    RG_ASSERT(!input_task_running, "Input already initialized!");

#if defined(RG_GAMEPAD_ADC_MAP)
    RG_LOGI("Initializing ADC gamepad driver...");
    for (size_t i = 0; i < RG_COUNT(keymap_adc); ++i)
    {
        const rg_keymap_adc_t *mapping = &keymap_adc[i];
        (void)adc_configure_channel(mapping->unit, mapping->channel, mapping->atten);
    }
    UPDATE_GLOBAL_MAP(keymap_adc);
#endif

#if defined(RG_GAMEPAD_GPIO_MAP)
    RG_LOGI("Initializing GPIO gamepad driver...");
    for (size_t i = 0; i < RG_COUNT(keymap_gpio); ++i)
    {
        const rg_keymap_gpio_t *mapping = &keymap_gpio[i];
        const gpio_config_t gpio_cfg = {
            .pin_bit_mask = UINT64_C(1) << mapping->num,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = mapping->pullup ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
            .pull_down_en = mapping->pulldown ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        esp_err_t config_result = gpio_config(&gpio_cfg);
        if (config_result != ESP_OK)
        {
            RG_LOGE("Failed to configure gamepad GPIO %d: %s", mapping->num,
                    esp_err_to_name(config_result));
        }

#if defined(RG_TARGET_DNESP32S31)
        if (mapping->key == RG_KEY_A || mapping->key == RG_KEY_B)
        {
            RG_LOGI("Button GPIO init: %s gpio=%d active=%d pullup=%d config_result=%d level=%d",
                    mapping->key == RG_KEY_A ? "A" : "B", mapping->num, mapping->level,
                    mapping->pullup, config_result, gpio_get_level(mapping->num));
        }
#endif
    }
    UPDATE_GLOBAL_MAP(keymap_gpio);
#endif

#if defined(RG_GAMEPAD_I2C_MAP)
    RG_LOGI("Initializing I2C gamepad driver...");
    rg_i2c_init();
#if defined(RG_I2C_GPIO_DRIVER)
    for (size_t i = 0; i < RG_COUNT(keymap_i2c); ++i)
    {
        const rg_keymap_i2c_t *mapping = &keymap_i2c[i];
        if (mapping->pullup)
            rg_i2c_gpio_set_direction(mapping->num, RG_GPIO_INPUT_PULLUP);
        else
            rg_i2c_gpio_set_direction(mapping->num, RG_GPIO_INPUT);
    }
#elif defined(RG_TARGET_T_DECK_PLUS)
    rg_i2c_write_byte(T_DECK_KBD_ADDRESS, -1, T_DECK_KBD_MODE_RAW_CMD);
#endif
    UPDATE_GLOBAL_MAP(keymap_i2c);
#endif

#if defined(RG_GAMEPAD_KBD_MAP)
    RG_LOGI("Initializing KBD gamepad driver...");
    UPDATE_GLOBAL_MAP(keymap_kbd);
#endif

#if defined(RG_GAMEPAD_SERIAL_MAP)
    RG_LOGI("Initializing SERIAL gamepad driver...");
    gpio_set_direction(RG_GPIO_GAMEPAD_CLOCK, GPIO_MODE_OUTPUT);
    gpio_set_direction(RG_GPIO_GAMEPAD_LATCH, GPIO_MODE_OUTPUT);
    gpio_set_direction(RG_GPIO_GAMEPAD_DATA, GPIO_MODE_INPUT);
    gpio_set_level(RG_GPIO_GAMEPAD_LATCH, 0);
    gpio_set_level(RG_GPIO_GAMEPAD_CLOCK, 1);
    UPDATE_GLOBAL_MAP(keymap_serial);
#endif

#if defined(RG_GAMEPAD_TOUCHSCREEN)
    RG_LOGI("Initializing TOUCH gamepad driver...");
    rg_i2c_init();
    gamepad_mapped |= RG_KEY_UP | RG_KEY_RIGHT | RG_KEY_DOWN | RG_KEY_LEFT |
                      RG_KEY_SELECT | RG_KEY_START | RG_KEY_MENU | RG_KEY_OPTION |
                      RG_KEY_A | RG_KEY_B | RG_KEY_L | RG_KEY_R;
#endif

#ifdef RG_GAMEPAD_BLUETOOTH //fix 2026-06-08
    RG_LOGI("Initializing BT gamepad driver...");
    rg_input_bluetooth_init(RG_BT_TRANSPORT_CLASSIC);
    gamepad_mapped |= RG_KEY_UP | RG_KEY_RIGHT | RG_KEY_DOWN | RG_KEY_LEFT |
                      RG_KEY_SELECT | RG_KEY_START | RG_KEY_MENU | RG_KEY_OPTION |
                      RG_KEY_A | RG_KEY_B | RG_KEY_X | RG_KEY_Y | RG_KEY_L | RG_KEY_R;
#endif

#if defined(RG_BATTERY_DRIVER) && RG_BATTERY_DRIVER == 1 /* ADC */
    RG_LOGI("Initializing ADC battery driver...");
    if (adc_configure_channel(RG_BATTERY_ADC_UNIT, RG_BATTERY_ADC_CHANNEL, ADC_ATTEN_DB_11))
        adc_init_battery_calibration(RG_BATTERY_ADC_UNIT, RG_BATTERY_ADC_CHANNEL, ADC_ATTEN_DB_11);
#endif

    // The first read returns bogus data in some drivers, waste it.
    rg_input_read_gamepad_raw(NULL);

    // Start background polling
    rg_task_create("rg_input", &input_task, NULL, 3 * 1024, RG_TASK_PRIORITY_6, 1);
    while (gamepad_state == -1)
        rg_task_yield();
    RG_LOGI("Input ready. state=" PRINTF_BINARY_16 "\n", PRINTF_BINVAL_16(gamepad_state));
}

void rg_input_deinit(void)
{
    input_task_running = false;
#ifdef RG_GAMEPAD_BLUETOOTH //fix 2026-06-08
    rg_input_bluetooth_deinit();
#endif
    RG_LOGI("Input terminated.\n");
}

uint32_t rg_input_read_gamepad(void)
{
#ifdef RG_TARGET_SDL2
    SDL_PumpEvents();
#endif
    return gamepad_state;
}

bool rg_input_key_is_pressed(rg_key_t mask)
{
    return (bool)(rg_input_read_gamepad() & mask);
}

bool rg_input_wait_for_key(rg_key_t mask, bool pressed, int timeout_ms)
{
    int64_t expiration = timeout_ms < 0 ? INT64_MAX : (rg_system_timer() + timeout_ms * 1000);
    while (rg_input_key_is_pressed(mask) != pressed)
    {
        if (rg_system_timer() > expiration)
            return false;
        rg_task_delay(10);
    }
    return true;
}

rg_battery_t rg_input_read_battery(void)
{
    return battery_state;
}

const char *rg_input_get_key_name(rg_key_t key)
{
    switch (key)
    {
    case RG_KEY_UP: return "Up";
    case RG_KEY_RIGHT: return "Right";
    case RG_KEY_DOWN: return "Down";
    case RG_KEY_LEFT: return "Left";
    case RG_KEY_SELECT: return "Select";
    case RG_KEY_START: return "Start";
    case RG_KEY_MENU: return "Menu";
    case RG_KEY_OPTION: return "Option";
    case RG_KEY_A: return "A";
    case RG_KEY_B: return "B";
    case RG_KEY_X: return "X";
    case RG_KEY_Y: return "Y";
    case RG_KEY_L: return "Left Shoulder";
    case RG_KEY_R: return "Right Shoulder";
    case RG_KEY_NONE: return "None";
    default: return "Unknown";
    }
}

const char *rg_input_get_key_mapping(rg_key_t key)
{
    if ((gamepad_mapped & key) == key)
        return "PHYSICAL";
    return NULL;
}
