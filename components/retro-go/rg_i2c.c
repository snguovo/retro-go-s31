#include "rg_system.h"
#include "rg_i2c.h"

#include <stdlib.h>
#include <string.h>

#if defined(ESP_PLATFORM) && defined(RG_GPIO_I2C_SDA) && defined(RG_GPIO_I2C_SCL)
#include <esp_err.h>
#include "esp_idf_version.h"
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 3, 0) && !CONFIG_CODEC_I2C_BACKWARD_COMPATIBLE
#include <driver/i2c_master.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#define USE_I2C_MASTER_BUS 1
#else
#include <driver/i2c.h>
#define USE_I2C_LEGACY 1
#endif
#endif

#ifndef USE_I2C_MASTER_BUS
#define USE_I2C_MASTER_BUS 0
#endif

#ifndef USE_I2C_LEGACY
#define USE_I2C_LEGACY 0
#endif

static bool i2c_initialized = false;

#define TRY(x)                 \
    if ((err = (x)) != ESP_OK) \
    {                          \
        goto fail;             \
    }

#if USE_I2C_MASTER_BUS
#define RG_I2C_MAX_DEVICES 8

static i2c_master_bus_handle_t i2c_bus_handle;
static SemaphoreHandle_t i2c_device_lock;
static struct
{
    uint8_t address;
    i2c_master_dev_handle_t handle;
} i2c_devices[RG_I2C_MAX_DEVICES];

/* Caller holds i2c_device_lock through both lookup and transfer. */
static i2c_master_dev_handle_t i2c_get_device_locked(uint8_t address, esp_err_t *error)
{
    if (!i2c_initialized || !i2c_bus_handle || !i2c_device_lock)
    {
        *error = ESP_ERR_INVALID_STATE;
        return NULL;
    }

    for (size_t i = 0; i < RG_I2C_MAX_DEVICES; ++i)
    {
        if (i2c_devices[i].handle && i2c_devices[i].address == address)
        {
            *error = ESP_OK;
            return i2c_devices[i].handle;
        }
    }

    for (size_t i = 0; i < RG_I2C_MAX_DEVICES; ++i)
    {
        if (!i2c_devices[i].handle)
        {
            const i2c_device_config_t device_config = {
                .dev_addr_length = I2C_ADDR_BIT_LEN_7,
                .device_address = address,
                .scl_speed_hz = 400000,
            };
            *error = i2c_master_bus_add_device(i2c_bus_handle, &device_config,
                &i2c_devices[i].handle);
            if (*error == ESP_OK)
            {
                i2c_devices[i].address = address;
                return i2c_devices[i].handle;
            }

            return NULL;
        }
    }

    *error = ESP_ERR_NO_MEM;
    return NULL;
}

static esp_err_t i2c_read_transfer(uint8_t address, const uint8_t *register_data,
    size_t register_size, void *read_data, size_t read_size, int timeout_ms)
{
    if (!read_data || read_size == 0 || address > 0x7f)
        return ESP_ERR_INVALID_ARG;

    if (!i2c_device_lock)
        return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(i2c_device_lock, pdMS_TO_TICKS(500)) != pdTRUE)
        return ESP_ERR_TIMEOUT;

    esp_err_t error = ESP_OK;
    i2c_master_dev_handle_t device = i2c_get_device_locked(address, &error);
    if (!device)
    {
        xSemaphoreGive(i2c_device_lock);
        return error;
    }

    if (register_size > 0)
        error = i2c_master_transmit_receive(device, register_data, register_size,
            read_data, read_size, timeout_ms);
    else
        error = i2c_master_receive(device, read_data, read_size, timeout_ms);

    xSemaphoreGive(i2c_device_lock);
    return error;
}

static esp_err_t i2c_write_transfer(uint8_t address, const uint8_t *register_data,
    size_t register_size, const void *write_data, size_t write_size, int timeout_ms)
{
    if (address > 0x7f || (register_size && !register_data) ||
        (write_size && !write_data) || register_size + write_size == 0)
        return ESP_ERR_INVALID_ARG;

    size_t total_size = register_size + write_size;
    uint8_t *buffer = malloc(total_size);
    if (!buffer)
        return ESP_ERR_NO_MEM;

    if (register_size)
        memcpy(buffer, register_data, register_size);
    if (write_size)
        memcpy(buffer + register_size, write_data, write_size);

    if (!i2c_device_lock)
    {
        free(buffer);
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(i2c_device_lock, pdMS_TO_TICKS(500)) != pdTRUE)
    {
        free(buffer);
        return ESP_ERR_TIMEOUT;
    }

    esp_err_t error = ESP_OK;
    i2c_master_dev_handle_t device = i2c_get_device_locked(address, &error);
    if (device)
        error = i2c_master_transmit(device, buffer, total_size, timeout_ms);

    xSemaphoreGive(i2c_device_lock);
    free(buffer);
    return error;
}
#endif

#if defined(ESP_PLATFORM)
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 3, 0)
i2c_master_bus_handle_t rg_i2c_get_bus_handle(void)
{
#if USE_I2C_MASTER_BUS
    return i2c_bus_handle;
#else
    return NULL;
#endif
}
#endif
#endif


bool rg_i2c_init(void)
{
#if USE_I2C_MASTER_BUS
    const i2c_master_bus_config_t bus_config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = RG_GPIO_I2C_SDA,
        .scl_io_num = RG_GPIO_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = ESP_FAIL;

    if (i2c_initialized)
        return true;

    if (!i2c_device_lock)
    {
        i2c_device_lock = xSemaphoreCreateMutex();
        if (!i2c_device_lock)
        {
            RG_LOGE("Failed to create I2C device lock.\n");
            return false;
        }
    }

    err = i2c_new_master_bus(&bus_config, &i2c_bus_handle);
    if (err != ESP_OK)
    {
        RG_LOGE("Failed to initialize I2C master bus. err=0x%x\n", (unsigned)err);
        i2c_bus_handle = NULL;
        return false;
    }

    RG_LOGI("I2C master bus ready (SDA:%d SCL:%d).\n", bus_config.sda_io_num, bus_config.scl_io_num);
    i2c_initialized = true;
    return true;
#elif USE_I2C_LEGACY
    const i2c_config_t i2c_config = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = RG_GPIO_I2C_SDA,
        .scl_io_num = RG_GPIO_I2C_SCL,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = 400000,
    };
    esp_err_t err = ESP_FAIL;

    if (i2c_initialized)
        return true;

    TRY(i2c_param_config(I2C_NUM_0, &i2c_config));
    TRY(i2c_driver_install(I2C_NUM_0, I2C_MODE_MASTER, 0, 0, 0));
    RG_LOGI("I2C driver ready (SDA:%d SCL:%d).\n", i2c_config.sda_io_num, i2c_config.scl_io_num);
    i2c_initialized = true;
    return true;
fail:
    RG_LOGE("Failed to initialize I2C driver. err=0x%x\n", err);
#else
    RG_LOGE("I2C is not available on this device.\n");
#endif
    i2c_initialized = false;
    return false;
}

bool rg_i2c_deinit(void)
{
#if USE_I2C_MASTER_BUS
    if (!i2c_initialized)
        return true;

    bool success = true;
    if (!i2c_device_lock || xSemaphoreTake(i2c_device_lock, pdMS_TO_TICKS(500)) != pdTRUE)
        return false;
    if (!i2c_initialized)
    {
        xSemaphoreGive(i2c_device_lock);
        return true;
    }

    for (size_t i = 0; i < RG_I2C_MAX_DEVICES; ++i)
    {
        if (i2c_devices[i].handle)
        {
            esp_err_t err = i2c_master_bus_rm_device(i2c_devices[i].handle);
            if (err != ESP_OK)
            {
                RG_LOGE("Failed to remove I2C device 0x%02X. err=0x%x\n",
                    i2c_devices[i].address, (unsigned)err);
                success = false;
            }
            else
            {
                i2c_devices[i].handle = NULL;
            }
        }
    }
    if (success)
    {
        esp_err_t err = i2c_del_master_bus(i2c_bus_handle);
        if (err != ESP_OK)
        {
            RG_LOGE("Failed to delete I2C master bus. err=0x%x\n", (unsigned)err);
            success = false;
        }
        else
        {
            i2c_bus_handle = NULL;
            i2c_initialized = false;
        }
    }
    xSemaphoreGive(i2c_device_lock);
    return success;
#elif USE_I2C_LEGACY
    if (i2c_initialized && i2c_driver_delete(I2C_NUM_0) == ESP_OK)
        RG_LOGI("I2C driver terminated.\n");
#endif
    i2c_initialized = false;
    return true;
}

bool rg_i2c_read(uint8_t addr, int reg, void *read_data, size_t read_len)
{
#if USE_I2C_MASTER_BUS
    uint8_t register_data = (uint8_t)reg;
    esp_err_t err = i2c_read_transfer(addr, reg >= 0 ? &register_data : NULL,
        reg >= 0 ? 1 : 0, read_data, read_len, 500);
    if (err == ESP_OK)
        return true;
    RG_LOGE("Read from 0x%02X failed. reg=0x%02X, err=0x%03X, init=%d\n",
        addr, reg, (unsigned)err, i2c_initialized);
    return false;
#elif USE_I2C_LEGACY
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    esp_err_t err = ESP_FAIL;

    if (!cmd || !i2c_initialized)
        goto fail;

    if (reg >= 0)
    {
        TRY(i2c_master_start(cmd));
        TRY(i2c_master_write_byte(cmd, (addr << 1) | I2C_MASTER_WRITE, true));
        TRY(i2c_master_write_byte(cmd, (uint8_t)reg, true));
    }
    TRY(i2c_master_start(cmd));
    TRY(i2c_master_write_byte(cmd, (addr << 1) | I2C_MASTER_READ, true));
    TRY(i2c_master_read(cmd, read_data, read_len, I2C_MASTER_LAST_NACK));
    TRY(i2c_master_stop(cmd));
    TRY(i2c_master_cmd_begin(I2C_NUM_0, cmd, pdMS_TO_TICKS(500)));
    i2c_cmd_link_delete(cmd);
    return true;
fail:
    i2c_cmd_link_delete(cmd);
    RG_LOGE("Read from 0x%02X failed. reg=0x%02X, err=0x%03X, init=%d\n", addr, reg, err, i2c_initialized);
#endif
    return false;
}

bool rg_i2c_write(uint8_t addr, int reg, const void *write_data, size_t write_len)
{
#if USE_I2C_MASTER_BUS
    uint8_t register_data = (uint8_t)reg;
    esp_err_t err = i2c_write_transfer(addr, reg >= 0 ? &register_data : NULL,
        reg >= 0 ? 1 : 0, write_data, write_len, 500);
    if (err == ESP_OK)
        return true;
    RG_LOGE("Write to 0x%02X failed. reg=0x%02X, err=0x%03X, init=%d\n",
        addr, reg, (unsigned)err, i2c_initialized);
    return false;
#elif USE_I2C_LEGACY
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    esp_err_t err = ESP_FAIL;

    if (!cmd || !i2c_initialized)
        goto fail;

    TRY(i2c_master_start(cmd));
    TRY(i2c_master_write_byte(cmd, (addr << 1) | I2C_MASTER_WRITE, true));
    if (reg >= 0)
    {
        TRY(i2c_master_write_byte(cmd, (uint8_t)reg, true));
    }
    TRY(i2c_master_write(cmd, (void *)write_data, write_len, true));
    TRY(i2c_master_stop(cmd));
    TRY(i2c_master_cmd_begin(I2C_NUM_0, cmd, pdMS_TO_TICKS(500)));
    i2c_cmd_link_delete(cmd);
    return true;
fail:
    i2c_cmd_link_delete(cmd);
    RG_LOGE("Write to 0x%02X failed. reg=0x%02X, err=0x%03X, init=%d\n", addr, reg, err, i2c_initialized);
#endif
    return false;
}

bool rg_i2c_read16(uint8_t addr, uint16_t reg, void *read_data, size_t read_len)
{
#if USE_I2C_MASTER_BUS
    uint8_t register_data[] = {(uint8_t)(reg >> 8), (uint8_t)reg};
    esp_err_t err = i2c_read_transfer(addr, register_data, sizeof(register_data),
        read_data, read_len, 50);
    if (err == ESP_OK)
        return true;
    RG_LOGE("Read from 0x%02X failed. reg=0x%04X, err=0x%03X, init=%d\n",
        addr, reg, (unsigned)err, i2c_initialized);
    return false;
#elif USE_I2C_LEGACY
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    esp_err_t err = ESP_FAIL;

    if (!cmd || !i2c_initialized)
        goto fail;

    TRY(i2c_master_start(cmd));
    TRY(i2c_master_write_byte(cmd, (addr << 1) | I2C_MASTER_WRITE, true));
    TRY(i2c_master_write_byte(cmd, (uint8_t)(reg >> 8), true));
    TRY(i2c_master_write_byte(cmd, (uint8_t)reg, true));
    TRY(i2c_master_start(cmd));
    TRY(i2c_master_write_byte(cmd, (addr << 1) | I2C_MASTER_READ, true));
    TRY(i2c_master_read(cmd, read_data, read_len, I2C_MASTER_LAST_NACK));
    TRY(i2c_master_stop(cmd));
    TRY(i2c_master_cmd_begin(I2C_NUM_0, cmd, pdMS_TO_TICKS(50)));
    i2c_cmd_link_delete(cmd);
    return true;
fail:
    i2c_cmd_link_delete(cmd);
    RG_LOGE("Read from 0x%02X failed. reg=0x%04X, err=0x%03X, init=%d\n", addr, reg, err, i2c_initialized);
#endif
    return false;
}

bool rg_i2c_write16(uint8_t addr, uint16_t reg, const void *write_data, size_t write_len)
{
#if USE_I2C_MASTER_BUS
    uint8_t register_data[] = {(uint8_t)(reg >> 8), (uint8_t)reg};
    esp_err_t err = i2c_write_transfer(addr, register_data, sizeof(register_data),
        write_data, write_len, 50);
    if (err == ESP_OK)
        return true;
    RG_LOGE("Write to 0x%02X failed. reg=0x%04X, err=0x%03X, init=%d\n",
        addr, reg, (unsigned)err, i2c_initialized);
    return false;
#elif USE_I2C_LEGACY
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    esp_err_t err = ESP_FAIL;

    if (!cmd || !i2c_initialized)
        goto fail;

    TRY(i2c_master_start(cmd));
    TRY(i2c_master_write_byte(cmd, (addr << 1) | I2C_MASTER_WRITE, true));
    TRY(i2c_master_write_byte(cmd, (uint8_t)(reg >> 8), true));
    TRY(i2c_master_write_byte(cmd, (uint8_t)reg, true));
    TRY(i2c_master_write(cmd, (void *)write_data, write_len, true));
    TRY(i2c_master_stop(cmd));
    TRY(i2c_master_cmd_begin(I2C_NUM_0, cmd, pdMS_TO_TICKS(50)));
    i2c_cmd_link_delete(cmd);
    return true;
fail:
    i2c_cmd_link_delete(cmd);
    RG_LOGE("Write to 0x%02X failed. reg=0x%04X, err=0x%03X, init=%d\n", addr, reg, err, i2c_initialized);
#endif
    return false;
}

int rg_i2c_read_byte(uint8_t addr, uint8_t reg)
{
    uint8_t value;
    return rg_i2c_read(addr, reg, &value, 1) ? value : -1;
}

bool rg_i2c_write_byte(uint8_t addr, uint8_t reg, uint8_t value)
{
    return rg_i2c_write(addr, reg, &value, 1);
}


#ifdef RG_I2C_GPIO_DRIVER

typedef struct {int input_reg, output_reg, direction_reg, pullup_reg;} _gpio_port;
typedef struct {uint8_t reg, value;} _gpio_sequence;

#if RG_I2C_GPIO_DRIVER == 1 // AW9523

static const _gpio_port gpio_ports[] = {
    {0x00, 0x02, 0x04, -1}, // PORT 0
    {0x01, 0x03, 0x05, -1}, // PORT 1
};
static const _gpio_sequence gpio_init_seq[] = {
    {0x7F, 0x00  }, // Software reset (is it really necessary?)
    {0x11, 1 << 4}, // Push-Pull mode
};
static const _gpio_sequence gpio_deinit_seq[] = {};

#elif RG_I2C_GPIO_DRIVER == 2 // PCF9539 / XL9555-compatible register map

static const _gpio_port gpio_ports[] = {
    {0x00, 0x02, 0x06, -1}, // PORT 0
    {0x01, 0x03, 0x07, -1}, // PORT 1
};
static const _gpio_sequence gpio_init_seq[] = {};
static const _gpio_sequence gpio_deinit_seq[] = {};

#elif RG_I2C_GPIO_DRIVER == 3 // MCP23017

// Mappings when IOCON.BANK = 0 (which should be default on power-on)
static const _gpio_port gpio_ports[] = {
    {0x12, 0x14, 0x00, 0x0C}, // PORT A
    {0x13, 0x15, 0x01, 0x0D}, // PORT B
};
static const _gpio_sequence gpio_init_seq[] = {};
static const _gpio_sequence gpio_deinit_seq[] = {};

#elif RG_I2C_GPIO_DRIVER == 4 // PCF8575

static const _gpio_port gpio_ports[] = {
    {-1, -1, -1, -1}, // PORT 0
    {-1, -1, -1, -1}, // PORT 1
};
static const _gpio_sequence gpio_init_seq[] = {};
static const _gpio_sequence gpio_deinit_seq[] = {};
static rg_gpio_mode_t PCF857x_mode = -1;

#elif RG_I2C_GPIO_DRIVER == 5 // PCF8574

static const _gpio_port gpio_ports[] = {
    {-1, -1, -1, -1}, // PORT 0
};
static const _gpio_sequence gpio_init_seq[] = {};
static const _gpio_sequence gpio_deinit_seq[] = {};
static rg_gpio_mode_t PCF857x_mode = -1;

#else

#error "Unknown I2C GPIO Extender driver type!"

#endif

static const size_t gpio_ports_count = RG_COUNT(gpio_ports);
static uint8_t gpio_output_values[RG_COUNT(gpio_ports)];
static uint8_t gpio_address = RG_I2C_GPIO_ADDR;
static bool gpio_initialized = false;
static rg_mutex_t *gpio_output_lock;


bool rg_i2c_gpio_init(void)
{
    if (gpio_initialized)
        return true;

    if (!gpio_output_lock)
        gpio_output_lock = rg_mutex_create();
    if (!gpio_output_lock)
        return false;

    if (!i2c_initialized && !rg_i2c_init())
        return false;

    // Configure extender-specific registers if needed (disable open-drain, interrupts, inversion, etc)
    for (size_t i = 0; (int)i < (int)RG_COUNT(gpio_init_seq); ++i)
    {
        if (!rg_i2c_write_byte(gpio_address, gpio_init_seq[i].reg, gpio_init_seq[i].value))
            goto fail;
    }

    // Set all pins as inputs and clear output latches
    for (size_t i = 0; i < gpio_ports_count; ++i)
    {
        if (!rg_i2c_gpio_configure_port(i, 0xFF, RG_GPIO_INPUT))
            goto fail;
        if (!rg_i2c_gpio_write_port(i, 0x00))
            goto fail;
    }

    RG_LOGI("GPIO Extender ready (driver:%d, addr:0x%02X).", RG_I2C_GPIO_DRIVER, gpio_address);
    gpio_initialized = true;
    return true;
fail:
    RG_LOGE("Failed to initialize extender (driver:%d, addr:0x%02X).", RG_I2C_GPIO_DRIVER, gpio_address);
    gpio_initialized = false;
    return false;
}

bool rg_i2c_gpio_deinit(void)
{
    if (gpio_initialized)
    {
        for (size_t i = 0; (int)i < (int)RG_COUNT(gpio_deinit_seq); ++i)
            rg_i2c_write_byte(gpio_address, gpio_deinit_seq[i].reg, gpio_deinit_seq[i].value);
        // Should we reset all pins to be high impedance?
        gpio_initialized = false;
    }
    return true;
}

static bool update_register(int reg, uint8_t clear_mask, uint8_t set_mask)
{
    uint8_t value;
    return rg_i2c_read(gpio_address, reg, &value, 1) &&
           rg_i2c_write_byte(gpio_address, reg, (value & ~clear_mask) | set_mask);
}

bool rg_i2c_gpio_configure_port(int port, uint8_t mask, rg_gpio_mode_t mode)
{
    if (port < 0 || port >= gpio_ports_count)
        return false;
#if RG_I2C_GPIO_DRIVER == 4 || RG_I2C_GPIO_DRIVER == 5 // PCF8575/PCF8574
    uint32_t temp = 0xFFFFFFFF;
    if (mask != 0xFF && mode != PCF857x_mode && (mode == RG_GPIO_OUTPUT || PCF857x_mode == RG_GPIO_OUTPUT))
        RG_LOGW("PCF857x mode cannot be set by pin. (mask is 0x%02X, expected 0xFF)", mask);
    PCF857x_mode = mode;
    if (mode != RG_GPIO_OUTPUT)
        return rg_i2c_write(gpio_address, -1, &temp, gpio_ports_count)
            && rg_i2c_read(gpio_address, -1, &temp, gpio_ports_count);
    if (!gpio_output_lock || !rg_mutex_take(gpio_output_lock, 500))
        return false;
    bool success = rg_i2c_write(gpio_address, -1, gpio_output_values, gpio_ports_count);
    rg_mutex_give(gpio_output_lock);
    return success;
#else
    int direction_reg = gpio_ports[port].direction_reg;
    int pullup_reg = gpio_ports[port].pullup_reg;
    if (pullup_reg != -1 && !update_register(pullup_reg, mask, mode == RG_GPIO_INPUT_PULLUP ? mask : 0))
        return false;
    return update_register(direction_reg, mask, mode != RG_GPIO_OUTPUT ? mask : 0);
#endif
}

int rg_i2c_gpio_read_port(int port)
{
    if (port < 0 || port >= gpio_ports_count)
        return -1;
#if RG_I2C_GPIO_DRIVER == 4 || RG_I2C_GPIO_DRIVER == 5 // PCF8575/PCF8574
    uint8_t values[gpio_ports_count];
    return rg_i2c_read(gpio_address, -1, &values, gpio_ports_count) ? values[port] : -1;
#else
    return rg_i2c_read_byte(gpio_address, gpio_ports[port].input_reg);
#endif
}

static bool rg_i2c_gpio_write_port_locked(int port, uint8_t value)
{
    gpio_output_values[port] = value;
#if RG_I2C_GPIO_DRIVER == 4 || RG_I2C_GPIO_DRIVER == 5 // PCF8575/PCF8574
    if (PCF857x_mode != RG_GPIO_OUTPUT)
        return true; // This is consistent with other extenders, where the output latch is updated even in input mode
    return rg_i2c_write(gpio_address, -1, &gpio_output_values, gpio_ports_count);
#else
    return rg_i2c_write_byte(gpio_address, gpio_ports[port].output_reg, value);
#endif
}

bool rg_i2c_gpio_write_port(int port, uint8_t value)
{
    if (port < 0 || port >= gpio_ports_count || !gpio_output_lock ||
        !rg_mutex_take(gpio_output_lock, 500))
        return false;

    bool success = rg_i2c_gpio_write_port_locked(port, value);
    rg_mutex_give(gpio_output_lock);
    return success;
}

bool rg_i2c_gpio_set_direction(int pin, rg_gpio_mode_t mode)
{
    return rg_i2c_gpio_configure_port(pin >> 3, 1 << (pin & 7), mode);
}

int rg_i2c_gpio_get_level(int pin)
{
    return (rg_i2c_gpio_read_port(pin >> 3) >> (pin & 7)) & 1;
}

bool rg_i2c_gpio_set_level(int pin, int level)
{
    uint8_t port = (pin >> 3) % gpio_ports_count, mask = 1 << (pin & 7);
    if (!gpio_output_lock || !rg_mutex_take(gpio_output_lock, 500))
        return false;
    uint8_t value = (gpio_output_values[port] & ~mask) | (level ? mask : 0);
    bool success = rg_i2c_gpio_write_port_locked(port, value);
    rg_mutex_give(gpio_output_lock);
    return success;
}
#endif
