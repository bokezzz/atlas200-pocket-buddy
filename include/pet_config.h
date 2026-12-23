#ifndef PET_CONFIG_H
#define PET_CONFIG_H

/*
 * Atlas200DevBoard hardware parameters (verified against lab manual):
 *   LED1:   GPIO2  -> gpio0: 498 + 2 = 500  (active high)
 *   LED4:   GPIO81 -> gpio2: 435 + 81 - 64 = 452 (active high)
 *           (LED2 GPIO59 & LED3 GPIO60 are unavailable on default image)
 *   KEY S2: GPIO86 -> gpio2: 435 + 86 - 64 = 457 (active low)
 *   KEY S3: GPIO85 -> gpio2: 435 + 85 - 64 = 456 (active low)
 *           (KEY S4 GPIO58 is unavailable on default image)
 *   BUZZER: GPIO57 -> gpio1: 467 + 57 - 32 = 492 (passive, NPN Q4, rest LOW)
 */
#define GPIO_LED1       500
#define GPIO_LED4       452
#define GPIO_KEY_S2     457
#define GPIO_KEY_S3     456
#define GPIO_BUZZER     492

/* I2C2 devices (shared bus: OLED SSD1306 + SHT20) */
#define DEFAULT_I2C_DEV  "/dev/i2c-2"
#define FALLBACK_I2C_DEV "/dev/i2c-1"
#define OLED_I2C_ADDR    0x3C
#define SHT20_I2C_ADDR   0x40

/* SPI device for ADXL345 (verify DEVID == 0xE5) */
#define DEFAULT_SPI_DEV  "/dev/spidev0.1"
#define FALLBACK_SPI_DEV "/dev/spidev1.1"
#define ADXL345_DEVID    0xE5

/* Default persistence file */
#define DEFAULT_SAVE_PATH "pet_save.txt"

/* Non-blocking main loop & peripheral scheduling periods (ms) */
#define MAIN_LOOP_TICK_MS 25U
#define ADXL_POLL_MS      100U
#define SHT20_POLL_MS     2000U
#define OLED_REFRESH_MS   250U
#define AUTOSAVE_MS       30000U

/* SHT20 no-hold measurement wait times (ms) */
#define SHT20_TEMP_WAIT_MS 100U
#define SHT20_HUM_WAIT_MS  50U

/* Key debounce: 2 consecutive low samples at 25 ms tick (25..50 ms > 20 ms bounce) */
#define KEY_DEBOUNCE_SAMPLES 2U

/* ADXL345 zero-point calibration, 1D Kalman filtering, and motion grading */
#define ADXL_CAL_SAMPLES      10U
#define ADXL_KF_Q             0.25f /* process noise covariance */
#define ADXL_KF_R             2.50f /* measurement noise covariance */
#define ADXL_ENERGY_ALPHA     0.35f
#define ADXL_PET_MIN_DEG      12.0f
#define ADXL_PET_MAX_DEG      38.0f
#define ADXL_PLAY_ENERGY_MIN  8.0f
#define ADXL_PLAY_ENERGY_MAX  35.0f
#define ADXL_HOLD_TICKS       4U    /* 4 * 100 ms = 400 ms */
#define ADXL_SCARE_DANGLE     40.0f /* deg/frame jump */
#define ADXL_SCARE_GSHOCK     0.85f /* |mag_g - 1.0f| shock */
#define ADXL_UNLOCK_TILT      6.0f
#define ADXL_UNLOCK_ENERGY    3.0f
#define ADXL_UNLOCK_TICKS     3U

/*
 * SHT20 dual-scale adaptive comfort index (CI in [0, 100]):
 * Fast channel uses 1D Kalman filter; slow baseline absorbs ~47-48 C board heat.
 */
#define SHT20_KF_Q                0.08f
#define SHT20_KF_R                0.80f
#define SHT20_BASE_ALPHA          0.01f
#define SHT20_BASE_FREEZE_DT      2.5f
#define SHT20_BASE_FREEZE_DH      6.0f
#define SHT20_TEMP_ABS_LIMIT      55.0f
#define SHT20_TEMP_REL_DEADZONE   4.0f
#define SHT20_TEMP_PENALTY_SCALE  8.0f  /* points per C over threshold */
#define SHT20_HUM_ABS_LIMIT       70.0f
#define SHT20_HUM_REL_DEADZONE    8.0f
#define SHT20_HUM_PENALTY_SCALE   4.0f  /* points per %RH over threshold */
#define SHT20_CI_ENTER_UNCOMFORT  40.0f
#define SHT20_CI_EXIT_UNCOMFORT   52.0f
#define SHT20_CI_COMFORT_HIGH     75.0f
#define SHT20_MAX_DECAY_MULT      2.5f

/* Software PWM breathing LED parameters (100 Hz carrier = 10 ms period) */
#define LED_PWM_PERIOD_US         10000U
#define LED_BREATHE_SLEEP_MS      3200U
#define LED_BREATHE_CALM_MS       2400U
#define LED_BREATHE_HAPPY_MS      1600U
#define LED_BREATHE_WARN_MS       1400U
#define LED_BREATHE_URGENT_MS     500U

/* Pet attributes & growth thresholds */
#define PET_STAT_MIN          0.0f
#define PET_STAT_MAX          100.0f
#define PET_INIT_SATIETY      80.0f
#define PET_INIT_HAPPINESS    70.0f
#define PET_INIT_ENERGY       80.0f
#define PET_INIT_AFFINITY     0.0f

#define PET_LV2_AFFINITY      20.0f
#define PET_LV3_AFFINITY      50.0f
#define PET_LV1_DECAY_MULT    1.0f
#define PET_LV2_DECAY_MULT    0.9f
#define PET_LV3_DECAY_MULT    0.8f

/* Base natural decay per minute */
#define PET_DECAY_SAT_PER_MIN 1.5f
#define PET_DECAY_HAP_PER_MIN 1.2f
#define PET_DECAY_ENG_PER_MIN 1.0f

/* Vitality fusion weights (sum = 1.0) */
#define PET_VIT_W_SAT         0.35f
#define PET_VIT_W_ENG         0.35f
#define PET_VIT_W_HAP         0.20f
#define PET_VIT_W_CI          0.10f

/* Mood hysteresis thresholds */
#define PET_SICK_ENTER_VIT    25.0f
#define PET_SICK_EXIT_VIT     33.0f
#define PET_SICK_ENTER_SAT    15.0f
#define PET_SICK_ENTER_ENG    15.0f
#define PET_SICK_EXIT_SAT     22.0f
#define PET_SICK_EXIT_ENG     22.0f

#define PET_SLEEPY_ENTER_ENG  25.0f
#define PET_SLEEPY_EXIT_ENG   33.0f

#define PET_HUNGRY_ENTER_SAT  25.0f
#define PET_HUNGRY_EXIT_SAT   33.0f

#define PET_HAPPY_ENTER_HAP   70.0f
#define PET_HAPPY_EXIT_HAP    62.0f

/* Interaction deltas */
#define PET_FEED_SAT          20.0f
#define PET_FEED_HAP          3.0f
#define PET_FEED_AFF          5.0f

#define PET_PLAY_HAP          15.0f
#define PET_PLAY_ENG          -10.0f
#define PET_PLAY_AFF          8.0f

#define PET_REST_ENG          20.0f
#define PET_REST_AFF          4.0f

#define PET_MOTION_PET_HAP    3.0f
#define PET_MOTION_PET_AFF    6.0f

#define PET_MOTION_PLAY_HAP   5.0f
#define PET_MOTION_PLAY_ENG   -3.0f
#define PET_MOTION_PLAY_AFF   8.0f

#define PET_SCARE_HAP         -5.0f
#define PET_SCARE_ENG         -4.0f

/* Durations, cooldowns & reminders (ms) */
#define SCARED_DURATION_MS    6000U
#define BTN_COOLDOWN_MS       1000U
#define RESET_CONFIRM_MS      4000U
#define MOTION_COOLDOWN_MS    4000U
#define SCARE_COOLDOWN_MS     5000U
#define SICK_REMINDER_MS      25000U
#define TOAST_DURATION_MS     2500U

/* Flowing circular bottom menu animation (px) */
#define MENU_ITEM_STRIDE_PX   38
#define MENU_SLIDE_STEP_PX    10

/* OLED framebuffer geometry */
#define OLED_WIDTH            128U
#define OLED_HEIGHT           64U
#define OLED_PAGES            8U
#define OLED_CHUNK_BYTES      16U

/* Passive buzzer frequencies (Hz) tuned for 5 mm SMD piezo sweet spot (2-3.5 kHz) */
#define BUZZER_CLICK_HZ       2700U
#define BUZZER_ALERT_HZ       2600U
#define BUZZER_SICK_HZ        2400U
#define BUZZER_SCARE_HZ       3200U
#define BUZZER_LVL_N1_HZ      2093U /* C7 */
#define BUZZER_LVL_N2_HZ      2637U /* E7 */
#define BUZZER_LVL_N3_HZ      3136U /* G7 */
#define BUZZER_RESET_HZ       2200U

#endif /* PET_CONFIG_H */
