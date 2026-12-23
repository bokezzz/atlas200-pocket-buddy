#ifndef PET_HAL_H
#define PET_HAL_H

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "pet_core.h"
#include "pet_ui.h"

typedef struct {
    bool s2_pressed;
    bool s3_pressed;
} KeyEvent;

typedef struct {
    bool s2_sim;
    bool s3_sim;
    bool sim_pet;
    bool sim_play;
    bool sim_scare;
    bool sim_toggle_humid;
    bool sim_toggle_sht_err;
    bool sim_fast_forward;
    bool sim_quit;
} SimInput;

typedef struct {
    bool        sim_mode;
    bool        buzzer_enabled;
    const char *i2c_dev;
    const char *spi_dev;
} HalConfig;

typedef struct {
    bool      initialized;
    bool      raw_low;
    uint32_t  low_streak;
    bool      latched_down;
    int       fd;
} DebouncedKey;

typedef struct {
    int        gpio_num;
    int        fd;
    LedMode    mode;
    LedMode    base_mode;
    bool       physical_on;
    uint8_t    duty_pct;    /* 0..100 for sim/UI inspection */
    atomic_int pwm_duty;    /* 0..100 read by software PWM thread */
    uint64_t   pulse_until_ms;
    uint64_t   last_toggle_ms;
} LedState;

typedef struct {
    bool            available;
    bool            enabled;
    int             fd;
    pthread_t       thread;
    bool            thread_started;
    pthread_mutex_t lock;
    pthread_cond_t  cond;
    bool            shutdown;
    bool            has_pending;
    BuzzerPattern   pending;
    atomic_int      cancel_flag;
} BuzzerState;

typedef enum {
    SHT_PHASE_IDLE = 0,
    SHT_PHASE_WAIT_TEMP,
    SHT_PHASE_WAIT_HUM
} ShtPhase;

typedef struct {
    bool     sim_mode;

    /* GPIO inputs/outputs */
    DebouncedKey key_s2;
    DebouncedKey key_s3;
    LedState     led1;
    LedState     led4;
    pthread_t    pwm_thread;
    bool         pwm_thread_started;
    atomic_int   pwm_shutdown;
    BuzzerState  buzzer;

    /* I2C bus (shared by OLED and SHT20) */
    int      i2c_fd;
    bool     oled_ok;
    bool     sht20_ok;
    ShtPhase sht_phase;
    uint64_t sht_phase_start_ms;
    float    sht_pending_temp;
    uint32_t sht_fail_streak;

    /* SPI bus (ADXL345) */
    int      spi_fd;
    bool     adxl_ok;

    /* Simulation state */
    bool          sim_humid_spike;
    bool          sim_sht_err;
    BuzzerPattern sim_last_beep;
    uint64_t      sim_beep_until_ms;
} PetHal;

int  pet_hal_init(PetHal *hal, const HalConfig *cfg);
void pet_hal_deinit(PetHal *hal);

void pet_hal_poll_keys(PetHal *hal, KeyEvent *ev);
void pet_hal_poll_sim_stdin(PetHal *hal, SimInput *in);

void    pet_hal_apply_output(PetHal *hal, const PetOutputCmd *cmd, uint64_t now_ms);
void    pet_hal_trigger_beep(PetHal *hal, BuzzerPattern pat, uint64_t now_ms);
void    pet_hal_test_buzzer(PetHal *hal);
uint8_t pet_hal_calc_pwm_duty(LedMode mode, uint64_t now_ms);
void    pet_hal_update_leds(PetHal *hal, uint64_t now_ms);

bool pet_hal_read_adxl(PetHal *hal, float *ax_deg, float *ay_deg, float *mag_g);
void pet_hal_sht20_step(PetHal *hal,
                        uint64_t now_ms,
                        bool start_cycle,
                        bool *sample_ready,
                        float *temp_c,
                        float *hum_rh,
                        bool *sensor_ok);

int  pet_hal_oled_flush(PetHal *hal, OledCanvas *canvas);

uint64_t pet_monotonic_ms(void);
void     pet_sleep_ms(uint32_t ms);

#endif /* PET_HAL_H */
