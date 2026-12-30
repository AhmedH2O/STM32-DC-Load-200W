#include <stdint.h>

/* ============================================================================
 *  4-CHANNEL STM32F103C8T6 ELECTRONIC LOAD — COMPLETE BARE-METAL FIRMWARE
 *  Clock: 8 MHz HSI | Dead LCD columns 10..11 left blank on BOTH rows
 *  Mod: 2.2k bottom V_REF divider (~15 A), Coarse/Fine pot, Spirito,
 *       45s >200W thermal throttle, 51V+ active throttle, >100W alert, I2C
 * ============================================================================ */

/* --- CALIBRATION CONSTANTS --- */
/* Predicted 100% PWM ceiling after 1.5k -> 2.2k swap (10.75A * 1.403 = 15.1A).
 * After soldering 2.2k, test 100% PWM on a low-V supply and set this to DMM A. */
#define I_FULLSCALE_MA      15100U
#define I_SHUNT_FS_MA       28500U  /* Verified against DMM */
/* Per-channel zero offset (+45 mA * 4 = +180 mA when load ON).
 * Set to 0U if DMM measured total shared 12V supply (board + fan + load). */
#define I_CH_OFFSET_MA         45U
#define VLOAD_FS_MV         66520U  /* Verified accurate (10.8V vs 10.9V DMM) */

/* --- CURRENT, POWER, SPIRITO & VOLTAGE PROTECTION LIMITS --- */
#define I_MAX_MA       I_FULLSCALE_MA /* Full 100% PWM unlocked (~15.10 A)     */
#define I_TRIP_TOTAL_MA     18000U  /* Hard over-current trip (total)          */
#define I_TRIP_CH_MA         4800U  /* Hard over-current trip (per channel)    */
#define I_IMB_DIFF_MA        1400U  /* Max CH spread before imbalance fault    */

/* Power limits & timed >200W thermal throttle */
#define P_BURST_CAP_MW     210000U  /* Short-term live ceiling <= 25 V: 210 W  */
#define P_BURST_TRIG_MW    198000U  /* Accumulate throttle timer >= 198 W      */
#define P_BURST_TIME_MS     45000U  /* 45 s at >=200W -> throttle to 150 W     */
#define P_THROTTLE_MW      150000U  /* Throttled continuous ceiling: 150 W     */
#define P_THROTTLE_REL_MW  130000U  /* Cool below 130 W for 20s to clear THRT  */
#define P_THROTTLE_COOL_MS  20000U
#define P_TRIP_MW          240000U  /* Hard over-power fault (sustained 500ms) */
#define P_WARN_ON_MW       100000U  /* High-power alert ON  >= 100 W           */
#define P_WARN_OFF_MW       95000U  /* High-power alert OFF <=  95 W           */

/* Spirito linear derating (loaded only): 210 W @ 25 V -> 100 W (2.0 A) @ 50 V */
#define V_SPIRITO_START_MV  25000U
#define V_SPIRITO_END_MV    50000U
#define P_SPIRITO_50V_MW   100000U

/* Active 51V+ throttle (debounced 150ms against spikes) & 54V hard OV trip */
#define V_THROT_START_MV    51000U  /* Begin throttling current at 51.0 V      */
#define V_THROT_REL_MV      50500U  /* Hysteresis release at 50.5 V            */
#define V_THROT_ZERO_MV     53000U  /* Current throttled to 0 A at 53.0 V      */
#define V_TRIP_MV           54000U  /* Hard OV fault (IRFZ44N V_DSS = 55 V)    */
#define V_DEBOUNCE_MS         150U  /* Must stay >= threshold 150 ms (no spike)*/

/* Heatsink NTC limits (tenths of deg C) */
#define T_TRIP_DC             800   /* Over-temp trip: 80.0 C                  */
#define T_RECOVER_DC          650   /* Cool below 65.0 C to clear OT           */

/* Potentiometer range (20k pot + 10k divider -> ~0..67% of 4095) */
#define POT_ADC_MIN            35U
#define POT_ADC_MAX          2700U

/* PCB Channel -> ADC pin map:
 * CH1 = PA3 (3), CH2 = PA1 (1), CH3 = PA2 (2), CH4 = PA0 (0) */
static const uint8_t CH_ADC_MAP[4] = { 3U, 1U, 2U, 0U };

/* I2C1 Slave 7-bit address (PB6 = SCL, PB7 = SDA, 5k pull-ups to 3.3V) */
#define I2C_SLAVE_ADDR       0x42U
#define I2C_HOLD_MS          7000U  /* Hold BTN1 + BTN2 >= 7s to toggle I2C    */
#define CHORD_WINDOW_MS       120U  /* Window to catch simultaneous dual-click */
#define DUAL_CLICK_MAX_MS    1500U  /* Dual release < 1.5s = Coarse/Fine toggle*/

/* --- DIRECT STM32F103 REGISTER DEFINITIONS --- */
#define REG32(addr)   (*(volatile uint32_t *)(addr))

#define RCC_APB1RSTR  REG32(0x40021010U)
#define RCC_APB2ENR   REG32(0x40021018U)
#define RCC_APB1ENR   REG32(0x4002101CU)

#define AFIO_EXTICR3  REG32(0x40010010U)

#define GPIOA_CRL     REG32(0x40010800U)
#define GPIOA_CRH     REG32(0x40010804U)
#define GPIOA_BSRR    REG32(0x40010810U)

#define GPIOB_CRL     REG32(0x40010C00U)
#define GPIOB_CRH     REG32(0x40010C04U)
#define GPIOB_IDR     REG32(0x40010C08U)
#define GPIOB_BSRR    REG32(0x40010C10U)

#define GPIOC_CRH     REG32(0x40011004U)
#define GPIOC_ODR     REG32(0x4001100CU)
#define GPIOC_BSRR    REG32(0x40011010U)

#define EXTI_IMR      REG32(0x40010400U)
#define EXTI_RTSR     REG32(0x40010408U)
#define EXTI_FTSR     REG32(0x4001040CU)
#define EXTI_PR       REG32(0x40010414U)

#define NVIC_ISER0    REG32(0xE000E100U)
#define NVIC_ISER1    REG32(0xE000E104U)
#define NVIC_ICER0    REG32(0xE000E180U)
#define NVIC_ICER1    REG32(0xE000E184U)

#define TIM1_CR1      REG32(0x40012C00U)
#define TIM1_EGR      REG32(0x40012C14U)
#define TIM1_CCMR1    REG32(0x40012C18U)
#define TIM1_CCER     REG32(0x40012C20U)
#define TIM1_PSC      REG32(0x40012C28U)
#define TIM1_ARR      REG32(0x40012C2CU)
#define TIM1_CCR1     REG32(0x40012C34U)
#define TIM1_CCR2     REG32(0x40012C38U)
#define TIM1_BDTR     REG32(0x40012C44U)

#define TIM2_CR1      REG32(0x40000000U)
#define TIM2_EGR      REG32(0x40000014U)
#define TIM2_CNT      REG32(0x40000024U)
#define TIM2_PSC      REG32(0x40000028U)
#define TIM2_ARR      REG32(0x4000002CU)

#define ADC1_SR       REG32(0x40012400U)
#define ADC1_CR2      REG32(0x40012408U)
#define ADC1_SMPR2    REG32(0x40012410U)
#define ADC1_SQR1     REG32(0x4001242CU)
#define ADC1_SQR3     REG32(0x40012434U)
#define ADC1_DR       REG32(0x4001244CU)

#define I2C1_CR1      REG32(0x40005400U)
#define I2C1_CR2      REG32(0x40005404U)
#define I2C1_OAR1     REG32(0x40005408U)
#define I2C1_DR       REG32(0x40005410U)
#define I2C1_SR1      REG32(0x40005414U)
#define I2C1_SR2      REG32(0x40005418U)
#define I2C1_CCR      REG32(0x4000541CU)
#define I2C1_TRISE    REG32(0x40005420U)

/* --- PIN BIT DEFINITIONS --- */
#define LCD_RS_PIN    14U  /* PB14 -> LCD 4 RS  */
#define LCD_E_PIN     15U  /* PB15 -> LCD 6 E   */
#define LCD_D4_PIN     7U  /* PA7  -> LCD 11 D4 */
#define LCD_D5_PIN     0U  /* PB0  -> LCD 12 D5 */
#define LCD_D6_PIN     1U  /* PB1  -> LCD 13 D6 */
#define LCD_D7_PIN    10U  /* PB10 -> LCD 14 D7 */

#define BTN1_PIN       9U  /* PB9: Load ON/OFF & Fault Reset */
#define BTN2_PIN       8U  /* PB8: Toggle Page 1 / Page 2    */

#define PWM_ARR      399U  /* 8 MHz / 400 = 20.0 kHz ultrasonic PWM */

/* Status / Fault bitmask (shared with I2C telemetry byte 16) */
#define ST_LOAD_ON    (1U << 0)
#define ST_I2C_MODE   (1U << 1)
#define FLT_OT        (1U << 2)
#define FLT_OC        (1U << 3)
#define FLT_OP        (1U << 4)
#define FLT_OV        (1U << 5)
#define FLT_IMB       (1U << 6)
#define ST_NTC_OPEN   (1U << 7)
#define FLT_ANY_MASK  (FLT_OT | FLT_OC | FLT_OP | FLT_OV | FLT_IMB)

/* Active limiter reason codes (priority order for display) */
#define LIM_NONE      0U
#define LIM_PLIM      1U   /* Hit 210 W short-term burst ceiling    */
#define LIM_SPIR      2U   /* Hit Spirito high-voltage power curve  */
#define LIM_THRT      3U   /* 45 s >200W thermal throttle -> 150 W  */
#define LIM_VLIM      4U   /* Sustained >=51V active voltage ramp   */

/* Temporary full-screen / row alert banners */
#define BANNER_NONE   0U
#define BANNER_HI100  1U   /* 1.0 s full-screen >100W alert         */
#define BANNER_THRT   2U   /* 1.5 s full-screen 200W->150W throttle */
#define BANNER_FINE   3U   /* 0.9 s Row 0 Fine mode banner          */
#define BANNER_CRSE   4U   /* 0.9 s Row 0 Coarse mode banner        */

/* --- TIMEBASE (TIM2 @ 1 MHz) --- */
static volatile uint32_t g_ms = 0U;
static uint16_t g_last_us = 0U;

static void tim2_init(void) {
    RCC_APB1ENR |= (1U << 0);
    (void)RCC_APB1ENR;
    TIM2_PSC = 7U;        /* 8 MHz / 8 = 1 MHz (1 us/tick) */
    TIM2_ARR = 0xFFFFU;
    TIM2_EGR = 1U;
    TIM2_CR1 = 1U;
    g_last_us = (uint16_t)TIM2_CNT;
}

static void delay_us(uint16_t us) {
    uint16_t start = (uint16_t)TIM2_CNT;
    while ((uint16_t)((uint16_t)TIM2_CNT - start) < us);
}

static void delay_ms(uint32_t ms) {
    while (ms--) {
        delay_us(1000U);
    }
}

static uint32_t millis(void) {
    uint16_t now = (uint16_t)TIM2_CNT;
    uint16_t diff = (uint16_t)(now - g_last_us);
    if (diff >= 1000U) {
        uint16_t add = (uint16_t)(diff / 1000U);
        g_ms += add;
        g_last_us = (uint16_t)(g_last_us + (uint16_t)(add * 1000U));
    }
    return g_ms;
}

/* --- GPIO, TIM1 PWM & EXTI10 TACH --- */
static void gpio_init(void) {
    RCC_APB2ENR |= (1U << 0) | (1U << 2) | (1U << 3) | (1U << 4);
    (void)RCC_APB2ENR;

    /* PA0..PA6: Analog (0x0), PA7 (D4): Output PP 2 MHz (0x2) */
    GPIOA_CRL = (0x2U << 28);

    /* PA8 (V_REF_PWM), PA9 (FAN_PWM): AF PP 2 MHz (0xA, soft edges)
     * PA10 (TACH): Input Pull-Up (0x8) */
    GPIOA_CRH &= ~((0xFU << 0) | (0xFU << 4) | (0xFU << 8));
    GPIOA_CRH |=  ((0xAU << 0) | (0xAU << 4) | (0x8U << 8));
    GPIOA_BSRR =  (1U << 10);

    /* PB0 (D5), PB1 (D6): Out PP 2 MHz (0x2); PB6 (SCL), PB7 (SDA): AF OD 2 MHz (0xE) */
    GPIOB_CRL &= ~((0xFU << 0) | (0xFU << 4) | (0xFU << 24) | (0xFU << 28));
    GPIOB_CRL |=  ((0x2U << 0) | (0x2U << 4) | (0xEU << 24) | (0xEU << 28));

    /* PB8, PB9: Input PU (0x8); PB10 (D7), PB14 (RS), PB15 (E): Out PP 2 MHz (0x2) */
    GPIOB_CRH &= ~((0xFU << 0) | (0xFU << 4) | (0xFU << 8) | (0xFU << 24) | (0xFU << 28));
    GPIOB_CRH |=  ((0x8U << 0) | (0x8U << 4) | (0x2U << 8) | (0x2U << 24) | (0x2U << 28));
    GPIOB_BSRR =  (1U << BTN1_PIN) | (1U << BTN2_PIN);

    /* PC13 LED: Output PP 2 MHz, start OFF (HIGH) */
    GPIOC_CRH  = (GPIOC_CRH & ~(0xFU << 20)) | (0x2U << 20);
    GPIOC_BSRR = (1U << 13);
}

static void tim1_init(void) {
    RCC_APB2ENR |= (1U << 11);
    (void)RCC_APB2ENR;

    TIM1_PSC   = 0U;
    TIM1_ARR   = PWM_ARR;
    TIM1_CCR1  = 0U;
    TIM1_CCR2  = 0U;
    TIM1_CCMR1 = 0x6868U;
    TIM1_CCER  = 0x0011U;
    TIM1_BDTR  = 0x8000U;
    TIM1_EGR   = 1U;
    TIM1_CR1   = (1U << 7) | (1U << 0);
}

/* --- FAN TACHOMETER (EXTI10 ON PA10, FALLING EDGE) --- */
static volatile uint32_t g_tach_pulses = 0U;
static volatile uint32_t g_tach_last_ms = 0U;

static void tach_init(void) {
    AFIO_EXTICR3 &= ~(0xFU << 8);
    EXTI_RTSR    &= ~(1U << 10);
    EXTI_FTSR    |=  (1U << 10);
    EXTI_PR       =  (1U << 10);
    EXTI_IMR     |=  (1U << 10);
    NVIC_ISER1    =  (1U << 8);     /* EXTI15_10_IRQn (IRQ 40) */
}

void EXTI15_10_IRQHandler(void) {
    if (EXTI_PR & (1U << 10)) {
        EXTI_PR = (1U << 10);
        uint32_t now = g_ms;
        if ((uint32_t)(now - g_tach_last_ms) >= 2U) {
            g_tach_last_ms = now;
            g_tach_pulses++;
        }
    }
}

/* --- ADC1 (PA0..PA6, CLONE-SAFE BOUNDED POLLING) --- */
static void adc1_init(void) {
    RCC_APB2ENR |= (1U << 9);
    ADC1_SMPR2   = 0x001FFFFFU;     /* Ch 0..6: 239.5 cycles */
    ADC1_SQR1    = 0U;
    ADC1_CR2     = (1U << 0);
    delay_us(20U);

    ADC1_CR2 |= (1U << 3);
    for (uint32_t t = 50000U; (ADC1_CR2 & (1U << 3)) && t; t--);
    ADC1_CR2 |= (1U << 2);
    for (uint32_t t = 50000U; (ADC1_CR2 & (1U << 2)) && t; t--);
}

static uint16_t adc1_read_ch(uint8_t ch) {
    ADC1_SQR3 = (uint32_t)(ch & 0x0FU);

    /* Dummy read to settle S&H cap */
    ADC1_CR2 |= (1U << 0);
    for (uint32_t t = 50000U; !(ADC1_SR & (1U << 1)) && t; t--);
    (void)ADC1_DR;

    uint32_t sum = 0U;
    for (uint8_t i = 0U; i < 16U; i++) {
        ADC1_CR2 |= (1U << 0);
        for (uint32_t t = 50000U; !(ADC1_SR & (1U << 1)) && t; t--);
        sum += (ADC1_DR & 0x0FFFU);
    }
    return (uint16_t)(sum >> 4);
}

/* --- NTC LOOKUP: 5k PULL-UP TO 3.3V, 10k NTC (B=3950) TO GND --- */
static const uint16_t NTC_ADC_TBL[12] = {
    3565U, 3282U, 2928U, 2524U, 2107U, 1711U,
    1360U, 1066U,  829U,  645U,  502U,  392U
};

static int16_t ntc_adc_to_dC(uint16_t adc) {
    if (adc > 3950U) return -999;   /* Open / unplugged NTC */
    if (adc < 120U)  return 1250;   /* Shorted NTC -> trip OT safely */
    if (adc >= NTC_ADC_TBL[0])  return 0;
    if (adc <= NTC_ADC_TBL[11]) return 1100;

    for (uint8_t i = 0U; i < 11U; i++) {
        if (adc <= NTC_ADC_TBL[i] && adc >= NTC_ADC_TBL[i + 1U]) {
            int32_t span = (int32_t)NTC_ADC_TBL[i] - (int32_t)NTC_ADC_TBL[i + 1U];
            int32_t off  = (int32_t)NTC_ADC_TBL[i] - (int32_t)adc;
            return (int16_t)((int32_t)i * 100 + (off * 100) / span);
        }
    }
    return 250;
}

/* --- SPIRITO POWER ENVELOPE (210 W @ <=25V, linear to 100 W @ 50V) --- */
static uint32_t spirito_power_cap_mw(uint16_t v_mv) {
    if (v_mv <= V_SPIRITO_START_MV) {
        return P_BURST_CAP_MW;
    }
    if (v_mv >= V_SPIRITO_END_MV) {
        return P_SPIRITO_50V_MW;
    }
    uint32_t dv   = (uint32_t)(v_mv - V_SPIRITO_START_MV);
    uint32_t drop = (dv * (P_BURST_CAP_MW - P_SPIRITO_50V_MW))
                    / (V_SPIRITO_END_MV - V_SPIRITO_START_MV);
    return P_BURST_CAP_MW - drop;
}

/* --- I2C1 SLAVE (ADDR 0x42, PB6/PB7, 18-BYTE READ / 4-BYTE WRITE) --- */
static volatile uint8_t g_i2c_tx_snap[18];
static volatile uint8_t g_i2c_tx_active[18];
static volatile uint8_t g_i2c_tx_idx = 0U;

static volatile uint8_t g_i2c_rx_buf[8];
static volatile uint8_t g_i2c_rx_idx = 0U;
static volatile uint8_t g_i2c_cmd_ready = 0U;
static volatile uint8_t g_i2c_cmd_buf[4];

static void i2c1_set_enabled(uint8_t en) {
    NVIC_ICER0 = (1U << 31);
    NVIC_ICER1 = (1U << 0);

    if (!en) {
        I2C1_CR1 = 0U;
        return;
    }

    RCC_APB1ENR  |=  (1U << 21);
    RCC_APB1RSTR |=  (1U << 21);
    RCC_APB1RSTR &= ~(1U << 21);

    I2C1_CR1   = 0U;
    I2C1_CR2   = 8U | (1U << 8) | (1U << 9) | (1U << 10);
    I2C1_OAR1  = ((uint32_t)I2C_SLAVE_ADDR << 1) | (1U << 14);
    I2C1_CCR   = 40U;
    I2C1_TRISE = 9U;
    I2C1_CR1   = (1U << 10) | (1U << 0);

    g_i2c_rx_idx = 0U;
    g_i2c_tx_idx = 0U;
    g_i2c_cmd_ready = 0U;

    NVIC_ISER0 = (1U << 31);
    NVIC_ISER1 = (1U << 0);
}

void I2C1_EV_IRQHandler(void) {
    uint32_t sr1 = I2C1_SR1;

    if (sr1 & (1U << 1)) {
        uint32_t sr2 = I2C1_SR2;
        if (sr2 & (1U << 2)) {
            for (uint8_t i = 0U; i < 18U; i++) g_i2c_tx_active[i] = g_i2c_tx_snap[i];
            g_i2c_tx_idx = 0U;
            I2C1_DR = g_i2c_tx_active[g_i2c_tx_idx++];
        } else {
            g_i2c_rx_idx = 0U;
        }
        return;
    }

    if (sr1 & (1U << 6)) {
        uint8_t b = (uint8_t)(I2C1_DR & 0xFFU);
        if (g_i2c_rx_idx < 8U) g_i2c_rx_buf[g_i2c_rx_idx++] = b;
    }

    if (sr1 & (1U << 7)) {
        I2C1_DR = (g_i2c_tx_idx < 18U) ? g_i2c_tx_active[g_i2c_tx_idx++] : 0xFFU;
    }

    if (sr1 & (1U << 4)) {
        (void)I2C1_SR1;
        I2C1_CR1 = (1U << 10) | (1U << 0);
        if (g_i2c_rx_idx >= 3U) {
            g_i2c_cmd_buf[0] = g_i2c_rx_buf[0];
            g_i2c_cmd_buf[1] = g_i2c_rx_buf[1];
            g_i2c_cmd_buf[2] = g_i2c_rx_buf[2];
            g_i2c_cmd_buf[3] = (g_i2c_rx_idx >= 4U) ? g_i2c_rx_buf[3] : 0U;
            g_i2c_cmd_ready  = 1U;
        }
        g_i2c_rx_idx = 0U;
    }
}

void I2C1_ER_IRQHandler(void) {
    uint32_t sr1 = I2C1_SR1;
    if (sr1 & (1U << 10)) I2C1_SR1 &= ~(1U << 10);
    if (sr1 & 0x0B00U)    I2C1_SR1 &= ~0x0B00U;
}

/* --- 16x2 HD44780 LCD (ROCK-SOLID TIMING + COMPACT "0.".."6." GLYPHS) --- */
static void lcd_write_nibble(uint8_t nib) {
    GPIOA_BSRR = (nib & 1U) ? (1U << LCD_D4_PIN) : (1U << (LCD_D4_PIN + 16U));
    GPIOB_BSRR = (nib & 2U) ? (1U << LCD_D5_PIN) : (1U << (LCD_D5_PIN + 16U));
    GPIOB_BSRR = (nib & 4U) ? (1U << LCD_D6_PIN) : (1U << (LCD_D6_PIN + 16U));
    GPIOB_BSRR = (nib & 8U) ? (1U << LCD_D7_PIN) : (1U << (LCD_D7_PIN + 16U));

    delay_us(10U);
    GPIOB_BSRR = (1U << LCD_E_PIN);
    delay_us(10U);
    GPIOB_BSRR = (1U << (LCD_E_PIN + 16U));
    delay_us(120U);
}

static void lcd_send(uint8_t val, uint8_t is_data) {
    GPIOB_BSRR = is_data ? (1U << LCD_RS_PIN) : (1U << (LCD_RS_PIN + 16U));
    lcd_write_nibble((uint8_t)(val >> 4));
    lcd_write_nibble((uint8_t)(val & 0x0FU));
}

static void lcd_cmd(uint8_t cmd) {
    lcd_send(cmd, 0U);
    if (cmd <= 0x03U) delay_ms(5U);
}

static void lcd_puts(const char *s) {
    while (*s) lcd_send((uint8_t)(*s++), 1U);
}

static void lcd_goto(uint8_t row, uint8_t col) {
    lcd_cmd((uint8_t)((row ? 0xC0U : 0x80U) + col));
}

/* Custom 1-cell glyphs for "0." through "6." in CGRAM slots 1..7 */
static void lcd_load_cgram(void) {
    static const uint8_t glyphs[7][8] = {
        { 0x1C, 0x14, 0x14, 0x14, 0x14, 0x14, 0x1D, 0x00 }, /* 1: "0." */
        { 0x08, 0x18, 0x08, 0x08, 0x08, 0x08, 0x1D, 0x00 }, /* 2: "1." */
        { 0x1C, 0x04, 0x04, 0x1C, 0x10, 0x10, 0x1D, 0x00 }, /* 3: "2." */
        { 0x1C, 0x04, 0x04, 0x1C, 0x04, 0x04, 0x1D, 0x00 }, /* 4: "3." */
        { 0x14, 0x14, 0x14, 0x1C, 0x04, 0x04, 0x05, 0x00 }, /* 5: "4." */
        { 0x1C, 0x10, 0x10, 0x1C, 0x04, 0x04, 0x1D, 0x00 }, /* 6: "5." */
        { 0x1C, 0x10, 0x10, 0x1C, 0x14, 0x14, 0x1D, 0x00 }  /* 7: "6." */
    };
    lcd_cmd(0x48U);
    for (uint8_t g = 0U; g < 7U; g++) {
        for (uint8_t r = 0U; r < 8U; r++) {
            lcd_send(glyphs[g][r], 1U);
        }
    }
    lcd_cmd(0x80U);
}

static void lcd_init(void) {
    delay_ms(120U);
    GPIOB_BSRR = (1U << (LCD_RS_PIN + 16U));
    lcd_write_nibble(0x03U); delay_ms(6U);
    lcd_write_nibble(0x03U); delay_ms(2U);
    lcd_write_nibble(0x03U); delay_ms(2U);
    lcd_write_nibble(0x02U); delay_ms(2U);

    lcd_cmd(0x28U);
    lcd_cmd(0x0CU);
    lcd_cmd(0x06U);
    lcd_load_cgram();
    lcd_cmd(0x01U);
}

/* --- LCD FORMATTING HELPERS (cols 10..11 ALWAYS blank on BOTH rows) --- */
static void fmt_ch2(char *p, uint16_t ma) {
    uint16_t dA = (uint16_t)((ma + 50U) / 100U); /* 0.0 .. 6.9 A in 2 cells */
    if (dA > 69U) dA = 69U;
    p[0] = (char)(1U + (dA / 10U));
    p[1] = (char)('0' + (dA % 10U));
}

static void fmt_amps4(char *p, uint16_t ma) {
    if (ma < 10000U) {
        uint16_t cA = (uint16_t)((ma + 5U) / 10U); /* 0.00..9.99 */
        if (cA > 999U) cA = 999U;
        p[0] = (char)('0' + (cA / 100U) % 10U);
        p[1] = '.';
        p[2] = (char)('0' + (cA / 10U) % 10U);
        p[3] = (char)('0' + (cA % 10U));
    } else {
        uint16_t dA = (uint16_t)((ma + 50U) / 100U); /* 10.0..99.9 */
        if (dA > 999U) dA = 999U;
        p[0] = (char)('0' + (dA / 100U) % 10U);
        p[1] = (char)('0' + (dA / 10U) % 10U);
        p[2] = '.';
        p[3] = (char)('0' + (dA % 10U));
    }
}

static void fmt_volts5(char *p, uint16_t mv) {
    if (mv < 10000U) {
        uint16_t cV = (uint16_t)((mv + 5U) / 10U); /* 0.00V..9.99V */
        p[0] = (char)('0' + (cV / 100U) % 10U);
        p[1] = '.';
        p[2] = (char)('0' + (cV / 10U) % 10U);
        p[3] = (char)('0' + (cV % 10U));
        p[4] = 'V';
    } else {
        uint16_t dV = (uint16_t)((mv + 50U) / 100U); /* 10.0V..99.9V */
        if (dV > 999U) dV = 999U;
        p[0] = (char)('0' + (dV / 100U) % 10U);
        p[1] = (char)('0' + (dV / 10U) % 10U);
        p[2] = '.';
        p[3] = (char)('0' + (dV % 10U));
        p[4] = 'V';
    }
}

static void fmt_watts4(char *p, uint32_t mw) {
    if (mw < 10000U) {
        uint16_t dW = (uint16_t)((mw + 50U) / 100U); /* 0.0W..9.9W */
        p[0] = (char)('0' + (dW / 10U) % 10U);
        p[1] = '.';
        p[2] = (char)('0' + (dW % 10U));
        p[3] = 'W';
    } else {
        uint16_t w = (uint16_t)((mw + 500U) / 1000U); /* 10W..999W */
        if (w > 999U) w = 999U;
        p[0] = (w >= 100U) ? (char)('0' + (w / 100U) % 10U) : ' ';
        p[1] = (char)('0' + (w / 10U) % 10U);
        p[2] = (char)('0' + (w % 10U));
        p[3] = 'W';
    }
}

static void fmt_temp4(char *p, int16_t temp_dC) {
    if (temp_dC <= -900) {
        p[0] = 'O'; p[1] = 'P'; p[2] = 'E'; p[3] = 'N';
        return;
    }
    int16_t c = (int16_t)((temp_dC + 5) / 10);
    if (c < 0) c = 0;
    if (c > 199) c = 199;
    p[0] = (c >= 100) ? (char)('0' + (c / 100) % 10) : ' ';
    p[1] = (c >=  10) ? (char)('0' + (c /  10) % 10) : ' ';
    p[2] = (char)('0' + (c % 10));
    p[3] = 'C';
}

static void fmt_lim4(char *p, uint8_t lim_reason) {
    if (lim_reason == LIM_VLIM) {
        p[0] = 'V'; p[1] = 'L'; p[2] = 'I'; p[3] = 'M';
    } else if (lim_reason == LIM_THRT) {
        p[0] = 'T'; p[1] = 'H'; p[2] = 'R'; p[3] = 'T';
    } else if (lim_reason == LIM_SPIR) {
        p[0] = 'S'; p[1] = 'P'; p[2] = 'I'; p[3] = 'R';
    } else {
        p[0] = 'P'; p[1] = 'L'; p[2] = 'I'; p[3] = 'M';
    }
}

static void fmt_state4(char *p, uint8_t status, uint8_t lim_reason, uint8_t pwr_warn, uint8_t blink) {
    if (status & FLT_ANY_MASK) {
        p[0] = 'F'; p[1] = 'L'; p[2] = 'T'; p[3] = '!';
    } else if (lim_reason != LIM_NONE && blink) {
        fmt_lim4(p, lim_reason);
    } else if (pwr_warn && blink) {
        p[0] = '!'; p[1] = 'H'; p[2] = 'I'; p[3] = '!';
    } else if (status & ST_I2C_MODE) {
        p[0] = 'I'; p[1] = '2'; p[2] = 'C';
        p[3] = (status & ST_LOAD_ON) ? '*' : '-';
    } else if (status & ST_LOAD_ON) {
        p[0] = ' '; p[1] = 'O'; p[2] = 'N'; p[3] = ' ';
    } else {
        p[0] = ' '; p[1] = 'O'; p[2] = 'F'; p[3] = 'F';
    }
}

/* --- OUTPUT DRIVERS --- */
static void set_vref_output(uint16_t target_mA, uint8_t load_on) {
    if (!load_on || target_mA == 0U) {
        TIM1_CCR1 = 0U;
        return;
    }
    if (target_mA > I_MAX_MA) target_mA = I_MAX_MA;
    uint32_t ccr = ((uint32_t)target_mA * (uint32_t)(PWM_ARR + 1U) + (I_FULLSCALE_MA / 2U))
                   / I_FULLSCALE_MA;
    if (ccr > (PWM_ARR + 1U)) ccr = PWM_ARR + 1U;
    TIM1_CCR1 = ccr;
}

static void set_fan_duty(uint8_t pct) {
    if (pct == 0U) {
        TIM1_CCR2 = 0U;
    } else if (pct >= 100U) {
        TIM1_CCR2 = PWM_ARR + 1U;
    } else {
        TIM1_CCR2 = ((uint32_t)pct * (uint32_t)(PWM_ARR + 1U)) / 100U;
    }
}

/* --- BUTTON DEBOUNCER --- */
typedef struct {
    uint8_t last_raw;
    uint8_t stable;
    uint32_t change_ms;
} Button;

static void btn_update(Button *b, uint8_t raw, uint32_t now) {
    if (raw != b->last_raw) {
        b->last_raw = raw;
        b->change_ms = now;
    } else if ((uint32_t)(now - b->change_ms) >= 20U) {
        b->stable = raw;
    }
}

/* --- MAIN APPLICATION --- */
int main(void) {
    tim2_init();
    gpio_init();
    lcd_init();

    lcd_goto(0U, 0U); lcd_puts("DC LOAD     INIT");
    lcd_goto(1U, 0U); lcd_puts("ZERO CAL    WAIT");

    tim1_init();        /* V_REF = 0, FAN = 0 */
    adc1_init();
    tach_init();
    delay_ms(150U);
    g_last_us = (uint16_t)TIM2_CNT;

    /* Measure zero-current ADC offsets while load is OFF */
    uint16_t i_zero[4];
    for (uint8_t c = 0U; c < 4U; c++) {
        uint16_t z = adc1_read_ch(CH_ADC_MAP[c]);
        i_zero[c] = (z < 60U) ? z : 0U;
    }

    uint8_t  load_on = 0U;
    uint8_t  i2c_mode = 0U;
    uint8_t  faults = 0U;
    uint8_t  page = 0U; /* 0 = Page 1 (CH1-4, V, I, W), 1 = Page 2 (SET/FIN, NTC, FAN) */

    uint16_t target_mA = 0U;
    uint16_t eff_target_mA = 0U;
    uint16_t i2c_target_mA = 0U;
    uint8_t  i2c_fan_ovr = 0U;
    uint8_t  i2c_fan_pct = 0U;

    /* Coarse / Fine pot state */
    uint8_t  fine_mode = 0U;
    uint16_t fine_center_mA = 0U;
    uint16_t fine_center_adc = 0U;
    uint8_t  coarse_wait_move = 0U;
    uint16_t coarse_anchor_adc = 0U;

    /* Live measurements & protection states */
    uint16_t v_load_mV = 0U;
    uint16_t i_ch_mA[4] = {0U, 0U, 0U, 0U};
    uint16_t i_total_mA = 0U;
    uint32_t power_mW = 0U;

    uint8_t  lim_reason = LIM_NONE;
    uint8_t  pwr_warn = 0U;
    uint8_t  pwr_throttled = 0U;
    uint32_t over200_ms = 0U;
    uint32_t throt_cool_ms = 0U;
    uint32_t op_trip_ms = 0U;

    uint8_t  v_throttled = 0U;
    uint32_t v_throt_ms = 0U;
    uint32_t v_trip_ms = 0U;

    uint8_t  banner_mode = BANNER_NONE;
    uint32_t banner_until = 0U;
    uint8_t  lcd_blink_cnt = 0U;

    int16_t  temp_dC = 250;
    uint16_t fan_rpm = 0U;
    uint8_t  fan_pct = 0U;
    uint8_t  prev_fan_pct = 0U;
    uint32_t fan_kick_until = 0U;
    uint32_t pot_preview_until = 0U;
    uint16_t pot_filt = adc1_read_ch(6U);
    uint16_t pot_locked_adc = 65535U;

    /* Button chord & hold state machine */
    Button   b1 = {1U, 1U, 0U}, b2 = {1U, 1U, 0U};
    uint8_t  b1_prev = 0U, b2_prev = 0U;
    uint8_t  b1_pending = 0U, b2_pending = 0U;
    uint32_t b1_down_ms = 0U;
    uint8_t  dual_active = 0U, dual_i2c_latched = 0U;
    uint32_t dual_start_ms = 0U;

    uint32_t last_sample_ms = 0U;
    uint32_t last_lcd_ms = 0U;
    uint32_t last_rpm_ms = 0U;
    uint32_t imb_start_ms = 0U;

    while (1) {
        uint32_t now = millis();

        /* ================================================================
         * 1. BUTTONS: Single BTN1/BTN2, Quick Dual-Click (Coarse/Fine),
         *             7-Second Dual-Hold (I2C Slave Toggle)
         * ================================================================ */
        btn_update(&b1, (GPIOB_IDR & (1U << BTN1_PIN)) ? 1U : 0U, now);
        btn_update(&b2, (GPIOB_IDR & (1U << BTN2_PIN)) ? 1U : 0U, now);
        uint8_t p1 = !b1.stable;
        uint8_t p2 = !b2.stable;

        /* Rising edges */
        if (p1 && !b1_prev && !dual_active) {
            b1_pending = 1U;
            b1_down_ms = now;
        }
        if (p2 && !b2_prev && !dual_active) {
            b2_pending = 1U;
        }

        if (p1 && p2) {
            /* Both pressed simultaneously -> enter chord/hold mode */
            if (!dual_active) {
                dual_active      = 1U;
                dual_i2c_latched = 0U;
                dual_start_ms    = now;
                b1_pending       = 0U;
                b2_pending       = 0U;
            } else if (!dual_i2c_latched && (uint32_t)(now - dual_start_ms) >= I2C_HOLD_MS) {
                dual_i2c_latched = 1U;
                load_on          = 0U;
                set_vref_output(0U, 0U);
                i2c_mode         = (uint8_t)(!i2c_mode);
                fine_mode        = 0U;
                coarse_wait_move = 0U;
                i2c_target_mA    = 0U;
                i2c_fan_ovr      = 0U;
                i2c1_set_enabled(i2c_mode);
            }
        } else if (dual_active) {
            /* Wait until BOTH buttons are released before completing dual-click */
            if (!p1 && !p2) {
                if (!dual_i2c_latched && !i2c_mode &&
                    (uint32_t)(now - dual_start_ms) < DUAL_CLICK_MAX_MS) {
                    /* Quick dual-click: toggle Coarse <-> Fine pot mode */
                    fine_mode = (uint8_t)(!fine_mode);
                    if (fine_mode) {
                        fine_center_mA   = target_mA;
                        fine_center_adc  = pot_filt;
                        pot_locked_adc   = pot_filt;
                        coarse_wait_move = 0U;
                        banner_mode      = BANNER_FINE;
                        banner_until     = now + 900U;
                    } else {
                        /* Hold current target_mA until knob moves >= 25 counts */
                        coarse_wait_move  = 1U;
                        coarse_anchor_adc = pot_filt;
                        banner_mode       = BANNER_CRSE;
                        banner_until      = now + 900U;
                    }
                }
                dual_active      = 0U;
                dual_i2c_latched = 0U;
            }
        } else {
            /* Fast safety shutoff if BTN1 held > 120ms alone while load is ON */
            if (b1_pending && p1 && load_on && !i2c_mode &&
                (uint32_t)(now - b1_down_ms) >= CHORD_WINDOW_MS) {
                load_on    = 0U;
                set_vref_output(0U, 0U);
                b1_pending = 0U;
            }

            /* BTN1 release */
            if (!p1 && b1_prev && b1_pending) {
                b1_pending = 0U;
                if (!i2c_mode) {
                    if (load_on) {
                        load_on = 0U;
                        set_vref_output(0U, 0U);
                    } else if (faults) {
                        if (!(faults & FLT_OT) || (temp_dC > -900 && temp_dC < T_RECOVER_DC)) {
                            faults = 0U;
                        }
                    } else {
                        load_on = 1U;
                    }
                }
            }

            /* BTN2 release */
            if (!p2 && b2_prev && b2_pending) {
                b2_pending = 0U;
                page ^= 1U;
            }
        }
        b1_prev = p1;
        b2_prev = p2;

        /* ================================================================
         * 2. PROCESS PENDING I2C SLAVE COMMAND
         * ================================================================ */
        if (i2c_mode && g_i2c_cmd_ready) {
            uint8_t flags   = g_i2c_cmd_buf[0];
            uint16_t cmd_ma = (uint16_t)g_i2c_cmd_buf[1] | ((uint16_t)g_i2c_cmd_buf[2] << 8);
            uint8_t cmd_fan = g_i2c_cmd_buf[3];
            g_i2c_cmd_ready = 0U;

            if (flags & (1U << 1)) {
                if (!(faults & FLT_OT) || (temp_dC > -900 && temp_dC < T_RECOVER_DC)) {
                    faults = 0U;
                }
            }
            if (cmd_ma > I_MAX_MA) cmd_ma = I_MAX_MA;
            i2c_target_mA = cmd_ma;
            i2c_fan_ovr   = (flags & (1U << 2)) ? 1U : 0U;
            i2c_fan_pct   = (cmd_fan > 100U) ? 100U : cmd_fan;
            load_on       = ((flags & (1U << 0)) && !faults) ? 1U : 0U;
        }

        /* ================================================================
         * 3. ADC SAMPLING, POT (COARSE/FINE), SPIRITO, 45s >200W THROTTLE,
         *    51V+ THROTTLE, PROTECTIONS & FAN CONTROL (every 25 ms)
         * ================================================================ */
        if ((uint32_t)(now - last_sample_ms) >= 25U) {
            last_sample_ms = now;

            /* 4-channel current sensing */
            uint32_t sum_ma = 0U;
            uint16_t ch_min = 65535U, ch_max = 0U;
            for (uint8_t c = 0U; c < 4U; c++) {
                uint16_t raw  = adc1_read_ch(CH_ADC_MAP[c]);
                uint16_t corr = (raw > i_zero[c]) ? (uint16_t)(raw - i_zero[c]) : 0U;
                uint16_t ma   = (uint16_t)(((uint32_t)corr * I_SHUNT_FS_MA + 2047U) / 4095U);
                if (load_on && corr > 0U) {
                    ma = (uint16_t)(ma + I_CH_OFFSET_MA);
                }
                i_ch_mA[c] = ma;
                sum_ma += ma;
                if (ma < ch_min) ch_min = ma;
                if (ma > ch_max) ch_max = ma;
                if (ma >= I_TRIP_CH_MA) faults |= FLT_OC;
            }
            i_total_mA = (sum_ma > 65535U) ? 65535U : (uint16_t)sum_ma;

            /* Voltage & live power */
            uint16_t v_raw = adc1_read_ch(4U);
            v_load_mV = (uint16_t)(((uint32_t)v_raw * VLOAD_FS_MV + 2047U) / 4095U);
            power_mW  = ((uint32_t)v_load_mV * (uint32_t)i_total_mA) / 1000U;

            /* Heatsink NTC */
            temp_dC = ntc_adc_to_dC(adc1_read_ch(5U));

            /* Potentiometer (PA6) with Coarse / Fine scaling */
            uint16_t pot_raw = adc1_read_ch(6U);
            pot_filt = (uint16_t)((pot_filt * 7U + pot_raw + 4U) >> 3);

            if (!i2c_mode) {
                if (fine_mode) {
                    /* Fine mode: ~1 mA per ADC count, 10 mA steps, +/-6 deadband */
                    int32_t diff = (int32_t)pot_filt - (int32_t)pot_locked_adc;
                    if (diff >= 6 || diff <= -6) {
                        pot_locked_adc = pot_filt;
                        int32_t delta = (int32_t)pot_locked_adc - (int32_t)fine_center_adc;
                        int32_t f_ma  = (int32_t)fine_center_mA + delta;
                        if (f_ma < 0) f_ma = 0;
                        if (f_ma > (int32_t)I_MAX_MA) f_ma = (int32_t)I_MAX_MA;
                        uint16_t snapped = (uint16_t)(((uint32_t)f_ma + 5U) / 10U * 10U);
                        if (snapped > I_MAX_MA) snapped = I_MAX_MA;
                        if (snapped != target_mA) {
                            target_mA = snapped;
                            if (now > 400U) pot_preview_until = now + 1000U;
                        }
                    }
                } else {
                    /* Coarse mode: if just exited Fine, wait for deliberate knob move */
                    if (coarse_wait_move) {
                        int32_t move = (int32_t)pot_filt - (int32_t)coarse_anchor_adc;
                        if (move >= 25 || move <= -25) {
                            coarse_wait_move = 0U;
                            pot_locked_adc   = 65535U;
                        }
                    }
                    if (!coarse_wait_move) {
                        int32_t diff = (int32_t)pot_filt - (int32_t)pot_locked_adc;
                        if (pot_locked_adc == 65535U || diff >= 16 || diff <= -16 ||
                            (pot_filt <= POT_ADC_MIN && pot_locked_adc > POT_ADC_MIN)) {
                            pot_locked_adc = pot_filt;
                            uint32_t clamped = 0U;
                            if (pot_locked_adc > POT_ADC_MIN) {
                                clamped = (pot_locked_adc >= POT_ADC_MAX)
                                          ? (POT_ADC_MAX - POT_ADC_MIN)
                                          : (pot_locked_adc - POT_ADC_MIN);
                            }
                            uint16_t pot_ma = (uint16_t)((clamped * I_MAX_MA) / (POT_ADC_MAX - POT_ADC_MIN));
                            pot_ma = (uint16_t)(((pot_ma + 25U) / 50U) * 50U); /* 50 mA steps */
                            if (pot_ma > I_MAX_MA) pot_ma = I_MAX_MA;
                            if (pot_ma != target_mA) {
                                target_mA = pot_ma;
                                if (now > 400U) pot_preview_until = now + 1000U;
                            }
                        }
                    }
                }
            } else {
                target_mA = i2c_target_mA;
            }

            /* --- TIMED >200W THERMAL THROTTLE (45 s -> 150 W cap) --- */
            if (load_on && power_mW >= P_BURST_TRIG_MW) {
                throt_cool_ms = 0U;
                if (over200_ms < P_BURST_TIME_MS) {
                    over200_ms += 25U;
                }
                if (over200_ms >= P_BURST_TIME_MS && !pwr_throttled) {
                    pwr_throttled = 1U;
                    banner_mode   = BANNER_THRT;
                    banner_until  = now + 1500U;
                }
            } else if (!load_on) {
                /* Turning load OFF decays bucket and clears throttle latch */
                over200_ms    = (over200_ms > 100U) ? (over200_ms - 100U) : 0U;
                throt_cool_ms = 0U;
                pwr_throttled = 0U;
            } else if (power_mW <= P_THROTTLE_REL_MW) {
                over200_ms = (over200_ms > 50U) ? (over200_ms - 50U) : 0U;
                if (pwr_throttled) {
                    throt_cool_ms += 25U;
                    if (throt_cool_ms >= P_THROTTLE_COOL_MS) {
                        pwr_throttled = 0U;
                        throt_cool_ms = 0U;
                    }
                }
            } else {
                /* Between 130 W and 198 W: hold throttle state, slowly decay bucket */
                throt_cool_ms = 0U;
                if (!pwr_throttled) {
                    over200_ms = (over200_ms > 10U) ? (over200_ms - 10U) : 0U;
                }
            }

            /* --- DEBOUNCED 51V+ ACTIVE THROTTLE & 54V HARD OV TRIP --- */
            if (v_load_mV >= V_THROT_START_MV) {
                if (v_throt_ms < V_DEBOUNCE_MS) v_throt_ms += 25U;
                if (v_throt_ms >= V_DEBOUNCE_MS) v_throttled = 1U;
            } else if (v_load_mV <= V_THROT_REL_MV) {
                v_throt_ms  = 0U;
                v_throttled = 0U;
            }

            if (v_load_mV >= V_TRIP_MV) {
                if (v_trip_ms < V_DEBOUNCE_MS) v_trip_ms += 25U;
                if (v_trip_ms >= V_DEBOUNCE_MS) faults |= FLT_OV;
            } else {
                v_trip_ms = 0U;
            }

            /* --- LIVE LOADED ENVELOPE (never pre-caps while load is OFF) --- */
            eff_target_mA = target_mA;
            lim_reason    = LIM_NONE;

            if (load_on && v_load_mV > 500U) {
                /* 1. Spirito / burst / 45s-throttled power cap */
                uint32_t spir_mw = spirito_power_cap_mw(v_load_mV);
                uint32_t cap_mw  = spir_mw;
                uint8_t  cap_src = (v_load_mV > V_SPIRITO_START_MV) ? LIM_SPIR : LIM_PLIM;

                if (pwr_throttled && P_THROTTLE_MW < cap_mw) {
                    cap_mw  = P_THROTTLE_MW;
                    cap_src = LIM_THRT;
                }

                uint32_t i_cap = (cap_mw * 1000U) / (uint32_t)v_load_mV;
                if (i_cap < (uint32_t)eff_target_mA) {
                    eff_target_mA = (uint16_t)i_cap;
                    lim_reason    = cap_src;
                }

                /* 2. Active 51V..53V voltage throttle (ramps 2.0A -> 0A) */
                if (v_throttled) {
                    uint16_t v_cap_ma = 0U;
                    if (v_load_mV < V_THROT_ZERO_MV) {
                        uint32_t rem = (uint32_t)(V_THROT_ZERO_MV - v_load_mV);
                        v_cap_ma = (uint16_t)((rem * 2000U) / (V_THROT_ZERO_MV - V_THROT_START_MV));
                    }
                    if (v_cap_ma < eff_target_mA) {
                        eff_target_mA = v_cap_ma;
                        lim_reason    = LIM_VLIM;
                    }
                }
            }

            /* --- >100W HIGH-POWER ALERT (1 s full-screen popup + re-arm <=95W) --- */
            if (load_on && power_mW >= P_WARN_ON_MW) {
                if (!pwr_warn) {
                    pwr_warn = 1U;
                    if (banner_mode != BANNER_THRT) {
                        banner_mode  = BANNER_HI100;
                        banner_until = now + 1000U;
                    }
                }
            } else if (!load_on || power_mW <= P_WARN_OFF_MW) {
                pwr_warn = 0U;
            }

            /* --- HARD FAULT CHECKS --- */
            if (i_total_mA >= I_TRIP_TOTAL_MA) faults |= FLT_OC;
            if (temp_dC    >= T_TRIP_DC)       faults |= FLT_OT;

            if (power_mW >= P_TRIP_MW) {
                if (op_trip_ms < 500U) op_trip_ms += 25U;
                if (op_trip_ms >= 500U) faults |= FLT_OP;
            } else {
                op_trip_ms = 0U;
            }

            if (load_on && i_total_mA >= 1500U && (uint16_t)(ch_max - ch_min) >= I_IMB_DIFF_MA) {
                if (imb_start_ms == 0U) imb_start_ms = now;
                else if ((uint32_t)(now - imb_start_ms) >= 500U) faults |= FLT_IMB;
            } else {
                imb_start_ms = 0U;
            }

            if (faults) load_on = 0U;
            set_vref_output(eff_target_mA, load_on);

            /* --- FAN CONTROLLER --- */
            uint8_t ntc_open    = (temp_dC <= -900) ? 1U : 0U;
            uint8_t desired_fan = 0U;
            if (i2c_mode && i2c_fan_ovr) {
                desired_fan = i2c_fan_pct;
            } else if ((faults & FLT_OT) || ntc_open || temp_dC >= 650 ||
                       power_mW >= 80000U || pwr_warn || pwr_throttled) {
                desired_fan = 100U;
            } else if (temp_dC >= 350) {
                desired_fan = (uint8_t)(30U + ((uint32_t)(temp_dC - 350) * 70U) / 300U);
            } else if (load_on) {
                desired_fan = 30U;
            } else {
                desired_fan = 0U;
            }

            if (prev_fan_pct == 0U && desired_fan > 0U) {
                fan_kick_until = now + 1000U;
            }
            prev_fan_pct = desired_fan;
            fan_pct = (desired_fan > 0U && (int32_t)(now - fan_kick_until) < 0)
                      ? 100U : desired_fan;
            set_fan_duty(fan_pct);

            /* --- UPDATE 18-BYTE I2C TELEMETRY SNAPSHOT --- */
            uint8_t status = (uint8_t)((load_on ? ST_LOAD_ON : 0U) |
                                       (i2c_mode ? ST_I2C_MODE : 0U) |
                                       (ntc_open ? ST_NTC_OPEN : 0U) |
                                       faults);
            uint8_t tmp[18];
            tmp[0]  = (uint8_t)(v_load_mV & 0xFFU);         tmp[1]  = (uint8_t)(v_load_mV >> 8);
            tmp[2]  = (uint8_t)(i_total_mA & 0xFFU);        tmp[3]  = (uint8_t)(i_total_mA >> 8);
            tmp[4]  = (uint8_t)(i_ch_mA[0] & 0xFFU);        tmp[5]  = (uint8_t)(i_ch_mA[0] >> 8);
            tmp[6]  = (uint8_t)(i_ch_mA[1] & 0xFFU);        tmp[7]  = (uint8_t)(i_ch_mA[1] >> 8);
            tmp[8]  = (uint8_t)(i_ch_mA[2] & 0xFFU);        tmp[9]  = (uint8_t)(i_ch_mA[2] >> 8);
            tmp[10] = (uint8_t)(i_ch_mA[3] & 0xFFU);        tmp[11] = (uint8_t)(i_ch_mA[3] >> 8);
            tmp[12] = (uint8_t)((uint16_t)temp_dC & 0xFFU); tmp[13] = (uint8_t)((uint16_t)temp_dC >> 8);
            tmp[14] = (uint8_t)(fan_rpm & 0xFFU);           tmp[15] = (uint8_t)(fan_rpm >> 8);
            tmp[16] = status;
            tmp[17] = fan_pct;

            if (i2c_mode) NVIC_ICER0 = (1U << 31);
            for (uint8_t i = 0U; i < 18U; i++) g_i2c_tx_snap[i] = tmp[i];
            if (i2c_mode) NVIC_ISER0 = (1U << 31);
        }

        /* ================================================================
         * 4. FAN RPM UPDATE (every 1000 ms, 2 pulses/rev -> pulses * 30)
         * ================================================================ */
        if ((uint32_t)(now - last_rpm_ms) >= 1000U) {
            last_rpm_ms = now;
            uint32_t p = g_tach_pulses;
            g_tach_pulses = 0U;
            uint32_t rpm = p * 30U;
            fan_rpm = (rpm > 9999U) ? 9999U : (uint16_t)rpm;
        }

        /* ================================================================
         * 5. PC13 STATUS LED (active-LOW):
         *    Fault = 120ms strobe | Limited/Throttled = triple-flash/1s
         *    >100W = double-flash/1s | Load ON = solid | I2C = 250ms | Idle = 600ms
         * ================================================================ */
        uint8_t led_on = 0U;
        if (faults) {
            led_on = ((now / 120U) & 1U) ? 1U : 0U;
        } else if (load_on) {
            uint32_t ph = now % 1000U;
            if (lim_reason != LIM_NONE || pwr_throttled) {
                led_on = (ph < 70U || (ph >= 150U && ph < 220U) || (ph >= 300U && ph < 370U)) ? 1U : 0U;
            } else if (pwr_warn) {
                led_on = (ph < 80U || (ph >= 180U && ph < 260U)) ? 1U : 0U;
            } else {
                led_on = 1U;
            }
        } else if (i2c_mode) {
            led_on = ((now / 250U) & 1U) ? 1U : 0U;
        } else {
            led_on = ((now / 600U) & 1U) ? 1U : 0U;
        }
        GPIOC_BSRR = led_on ? (1U << (13U + 16U)) : (1U << 13U);

        /* ================================================================
         * 6. LCD REFRESH (every 150 ms; cols 10..11 ALWAYS blank on BOTH rows)
         * ================================================================ */
        if ((uint32_t)(now - last_lcd_ms) >= 150U) {
            last_lcd_ms = now;
            lcd_blink_cnt = (uint8_t)((lcd_blink_cnt + 1U) % 6U);
            uint8_t alert_blink = (lcd_blink_cnt >= 4U) ? 1U : 0U;

            if (banner_mode != BANNER_NONE && (int32_t)(now - banner_until) >= 0) {
                banner_mode = BANNER_NONE;
            }

            char l0[17] = "                ";
            char l1[17] = "                ";
            uint8_t status = (uint8_t)((load_on ? ST_LOAD_ON : 0U) |
                                       (i2c_mode ? ST_I2C_MODE : 0U) | faults);
            uint8_t disp_lim = load_on ? lim_reason : LIM_NONE;
            if (load_on && pwr_throttled && disp_lim == LIM_NONE) {
                disp_lim = LIM_THRT;
            }

            if (!faults && banner_mode == BANNER_THRT) {
                /* 1.5 s full-screen thermal throttle notice (cols 10..11 blank) */
                const char *r0 = "THROTTLED!  150W";
                const char *r1 = "OVER 200W   45s ";
                for (uint8_t i = 0U; i < 16U; i++) { l0[i] = r0[i]; l1[i] = r1[i]; }
            } else if (!faults && banner_mode == BANNER_HI100) {
                /* 1.0 s full-screen >100W high-power alert (cols 10..11 blank) */
                const char *r0 = "HIGH POWER  >100";
                const char *r1 = "WATCH TEMP  ALRT";
                for (uint8_t i = 0U; i < 16U; i++) { l0[i] = r0[i]; l1[i] = r1[i]; }
            } else if (page == 0U) {
                /* PAGE 1:
                 * Row 0: [CH1] [CH2] [CH3]   [CH4]A* (or SET/FIN preview)
                 * Row 1: V_LOAD + I_TOTAL + POWER    (cols 10..11 blank) */
                if (!faults && (banner_mode == BANNER_FINE || banner_mode == BANNER_CRSE)) {
                    const char *r0 = (banner_mode == BANNER_FINE) ? "POT MODE    FINE"
                                                                  : "POT MODE    CRSE";
                    for (uint8_t i = 0U; i < 16U; i++) l0[i] = r0[i];
                } else if (!faults && (int32_t)(now - pot_preview_until) < 0) {
                    l0[0] = fine_mode ? 'F' : 'S';
                    l0[1] = fine_mode ? 'I' : 'E';
                    l0[2] = fine_mode ? 'N' : 'T';
                    l0[3] = ':';
                    fmt_amps4(&l0[5], load_on ? eff_target_mA : target_mA);
                    l0[9] = 'A';
                    fmt_state4(&l0[12], status, disp_lim, pwr_warn, 1U);
                } else {
                    fmt_ch2(&l0[0],  i_ch_mA[0]); /* CH1 (PA3) */
                    fmt_ch2(&l0[3],  i_ch_mA[1]); /* CH2 (PA1) */
                    fmt_ch2(&l0[6],  i_ch_mA[2]); /* CH3 (PA2) */
                    fmt_ch2(&l0[12], i_ch_mA[3]); /* CH4 (PA0) */
                    l0[14] = 'A';
                    if (faults)                        l0[15] = '!';
                    else if (disp_lim == LIM_VLIM)     l0[15] = 'V';
                    else if (disp_lim == LIM_THRT)     l0[15] = 'T';
                    else if (disp_lim == LIM_SPIR)     l0[15] = 'S';
                    else if (disp_lim == LIM_PLIM)     l0[15] = 'P';
                    else if (pwr_warn && load_on)      l0[15] = '!';
                    else if (i2c_mode)                 l0[15] = load_on ? 'I' : 'i';
                    else                               l0[15] = load_on ? '*' : ' ';
                }

                fmt_volts5(&l1[0], v_load_mV);
                fmt_amps4(&l1[5], i_total_mA);
                l1[9] = 'A';
                if (!faults && disp_lim != LIM_NONE && alert_blink) {
                    fmt_lim4(&l1[12], disp_lim);
                } else if (!faults && pwr_warn && alert_blink) {
                    l1[12]='!'; l1[13]='H'; l1[14]='I'; l1[15]='!';
                } else {
                    fmt_watts4(&l1[12], power_mW);
                }
            } else {
                /* PAGE 2:
                 * Row 0: SET/FIN: X.XXA   25C        (cols 10..11 blank)
                 * Row 1: 1850R  30%   OFF            (cols 10..11 blank) */
                if (!faults && (banner_mode == BANNER_FINE || banner_mode == BANNER_CRSE)) {
                    const char *r0 = (banner_mode == BANNER_FINE) ? "POT MODE    FINE"
                                                                  : "POT MODE    CRSE";
                    for (uint8_t i = 0U; i < 16U; i++) l0[i] = r0[i];
                } else {
                    l0[0] = fine_mode ? 'F' : 'S';
                    l0[1] = fine_mode ? 'I' : 'E';
                    l0[2] = fine_mode ? 'N' : 'T';
                    l0[3] = ':';
                    fmt_amps4(&l0[5], load_on ? eff_target_mA : target_mA);
                    l0[9] = 'A';
                    fmt_temp4(&l0[12], temp_dC);
                }

                l1[0] = (fan_rpm >= 1000U) ? (char)('0' + (fan_rpm / 1000U) % 10U) : ' ';
                l1[1] = (fan_rpm >=  100U) ? (char)('0' + (fan_rpm /  100U) % 10U) : ' ';
                l1[2] = (fan_rpm >=   10U) ? (char)('0' + (fan_rpm /   10U) % 10U) : ' ';
                l1[3] = (char)('0' + (fan_rpm % 10U));
                l1[4] = 'R';

                l1[6] = (fan_pct >= 100U) ? '1' : ' ';
                l1[7] = (fan_pct >=  10U) ? (char)('0' + (fan_pct / 10U) % 10U) : ' ';
                l1[8] = (char)('0' + (fan_pct % 10U));
                l1[9] = '%';

                fmt_state4(&l1[12], status, disp_lim, pwr_warn, alert_blink);
            }

            /* Override Row 1 with fault banner or 7-second I2C hold countdown */
            if (dual_active && !dual_i2c_latched && (uint32_t)(now - dual_start_ms) >= DUAL_CLICK_MAX_MS) {
                uint32_t rem = (I2C_HOLD_MS - (now - dual_start_ms) + 999U) / 1000U;
                l1[0]='I'; l1[1]='2'; l1[2]='C'; l1[3]=' '; l1[4]='T'; l1[5]='O';
                l1[6]='G'; l1[7]='G'; l1[8]='L'; l1[9]='E';
                l1[10]=' '; l1[11]=' '; l1[12]=' ';
                l1[13]=(char)('0' + (rem % 10U)); l1[14]='s'; l1[15]=' ';
            } else if (faults) {
                const char *msg = "FLT:FAULT ";
                if      (faults & FLT_OT)  msg = "FLT:OVTEMP";
                else if (faults & FLT_OC)  msg = "FLT:OVCURR";
                else if (faults & FLT_OP)  msg = "FLT:OVPWR ";
                else if (faults & FLT_OV)  msg = "FLT:OVVOLT";
                else if (faults & FLT_IMB) msg = "FLT:CH-IMB";
                for (uint8_t i = 0U; i < 10U; i++) l1[i] = msg[i];
                l1[10]=' '; l1[11]=' ';
                l1[12]='B'; l1[13]='T'; l1[14]='N'; l1[15]='1';
            }

            lcd_goto(0U, 0U); lcd_puts(l0);
            lcd_goto(1U, 0U); lcd_puts(l1);
        }
    }
}
