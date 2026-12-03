/* DNESP32S31 with the ATK-MD0240 320x240 SPI LCD. */

#define RG_TARGET_NAME             "DNESP32S31"

/****************************************************************************
 * Storage                                                                  *
 ****************************************************************************/
#define RG_STORAGE_ROOT             "/sd"
#define RG_STORAGE_SDMMC_HOST       SDMMC_HOST_SLOT_0
#define RG_STORAGE_SDMMC_SPEED      10000
#define RG_STORAGE_SDMMC_FORCE_1BIT 1
#define RG_STORAGE_SDMMC_INTERNAL_PULLUPS 1
#define RG_GPIO_SDMMC_D0            GPIO_NUM_20
#define RG_GPIO_SDMMC_D1            GPIO_NUM_21
#define RG_GPIO_SDMMC_D2            GPIO_NUM_22
#define RG_GPIO_SDMMC_D3            GPIO_NUM_23
#define RG_GPIO_SDMMC_CLK           GPIO_NUM_24
#define RG_GPIO_SDMMC_CMD           GPIO_NUM_25

/****************************************************************************
 * Video                                                                    *
 ****************************************************************************/
#define RG_SCREEN_DRIVER            0 /* SPI LCD via ILI9341-compatible transport */
#define RG_SCREEN_HOST              SPI2_HOST
#define RG_SCREEN_SPEED             SPI_MASTER_FREQ_40M
#define RG_SCREEN_BACKLIGHT         100
#define RG_SCREEN_WIDTH             320
#define RG_SCREEN_HEIGHT            240
#define RG_SCREEN_ROTATE            0
#define RG_SCREEN_VISIBLE_AREA      {0, 0, 0, 0}
#define RG_SCREEN_SAFE_AREA         {0, 0, 0, 0}
#define RG_SCREEN_PARTIAL_UPDATES   1

/* S31's 10_spilcd example uses landscape MADCTL, RGB order and inversion. */
#define RG_SCREEN_INIT() \
    ILI9341_CMD(0x36, 0x60); \
    ILI9341_CMD(0x3A, 0x55); \
    ILI9341_CMD(0x21)
#define RG_SCREEN_DEINIT() \
    do { (void)rg_i2c_gpio_set_level(RG_GPIO_LCD_BACKLIGHT_I2C, 0); } while (0)

/* 10_spilcd: CS=IO40, SCK=IO44, MOSI=IO45, DC=IO43. The LCD is write-only. */
#define RG_GPIO_LCD_MISO            GPIO_NUM_NC
#define RG_GPIO_LCD_MOSI            GPIO_NUM_45
#define RG_GPIO_LCD_CLK             GPIO_NUM_44
#define RG_GPIO_LCD_CS              GPIO_NUM_40
#define RG_GPIO_LCD_DC              GPIO_NUM_43
#define RG_GPIO_LCD_RESET_I2C       8  /* XL9555 EXIO8 / SLCD_RST, active low */
#define RG_GPIO_LCD_BACKLIGHT_I2C   9  /* XL9555 EXIO9 / SLCD_PWR, active high */
#define RG_SCREEN_SLEEP_OUT_DELAY_MS 100

/****************************************************************************
 * I2C expander and controls                                                *
 ****************************************************************************/
#define RG_GPIO_I2C_SDA             GPIO_NUM_0
#define RG_GPIO_I2C_SCL             GPIO_NUM_1
#define RG_I2C_GPIO_DRIVER          2 /* XL9555 uses the PCF9539 register map. */
#define RG_I2C_GPIO_ADDR            0x24
#define RG_GPIO_SND_AMP_ENABLE_I2C  15 /* XL9555 EXIO15, active high */

/****************************************************************************
 * Gamepad                                                                  *
 ****************************************************************************/
/* KEY0..KEY3 are active-low XL9555 EXIO2, EXIO1, EXIO0 and EXIO3. */
#define RG_GAMEPAD_I2C_MAP {\
    {RG_KEY_RIGHT,.num = 2, .pullup = 0, .level = 0},\
    {RG_KEY_DOWN, .num = 1, .pullup = 0, .level = 0},\
    {RG_KEY_LEFT, .num = 0, .pullup = 0, .level = 0},\
    {RG_KEY_UP,   .num = 3, .pullup = 0, .level = 0},\
}
#define RG_GAMEPAD_GPIO_MAP {\
    {RG_KEY_A,    .num = GPIO_NUM_10, .pullup = 1, .level = 0},\
    {RG_KEY_B,    .num = GPIO_NUM_11, .pullup = 1, .level = 0},\
    {RG_KEY_MENU, .num = GPIO_NUM_61, .pullup = 0, .level = 0},\
}
#define RG_GAMEPAD_BLUETOOTH        1
#define RG_RECOVERY_BTN             RG_KEY_MENU

/****************************************************************************
 * Audio                                                                    *
 ****************************************************************************/
#define RG_AUDIO_USE_INT_DAC        0
#define RG_AUDIO_USE_EXT_DAC        0
#define RG_AUDIO_USE_ES8389         1
#define RG_AUDIO_DEFAULT_VOLUME     10
#define RG_AUDIO_DEFAULT_MUTED      1
#define RG_AUDIO_ES8389_GAIN_SHIFT  0
#define RG_AUDIO_USE_I2S_MCLK       1
#define RG_GPIO_SND_I2S_MCLK        GPIO_NUM_2
#define RG_GPIO_SND_I2S_BCK         GPIO_NUM_3
#define RG_GPIO_SND_I2S_WS          GPIO_NUM_4
#define RG_GPIO_SND_I2S_DATA        GPIO_NUM_5

/****************************************************************************
 * Board initialization                                                     *
 ****************************************************************************/
#define RG_CUSTOM_PLATFORM_INIT() \
    do { \
        if (rg_i2c_init() && rg_i2c_gpio_init()) { \
            (void)rg_i2c_gpio_set_direction(RG_GPIO_LCD_RESET_I2C, RG_GPIO_OUTPUT); \
            (void)rg_i2c_gpio_set_direction(RG_GPIO_LCD_BACKLIGHT_I2C, RG_GPIO_OUTPUT); \
            (void)rg_i2c_gpio_set_direction(RG_GPIO_SND_AMP_ENABLE_I2C, RG_GPIO_OUTPUT); \
            (void)rg_i2c_gpio_set_level(RG_GPIO_LCD_RESET_I2C, 0); \
            (void)rg_i2c_gpio_set_level(RG_GPIO_LCD_BACKLIGHT_I2C, 0); \
            (void)rg_i2c_gpio_set_level(RG_GPIO_SND_AMP_ENABLE_I2C, 0); \
            vTaskDelay(pdMS_TO_TICKS(100)); \
            (void)rg_i2c_gpio_set_level(RG_GPIO_LCD_RESET_I2C, 1); \
            vTaskDelay(pdMS_TO_TICKS(120)); \
        } else { \
            RG_LOGE("DNESP32S31 XL9555 initialization failed."); \
        } \
    } while (0)
