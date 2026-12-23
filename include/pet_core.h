#ifndef PET_CORE_H
#define PET_CORE_H

#include <stdbool.h>
#include <stdint.h>

#include "sensor_algo.h"

typedef enum {
    MOOD_NORMAL = 0,
    MOOD_HAPPY,
    MOOD_UNCOMFORT,
    MOOD_HUNGRY,
    MOOD_SLEEPY,
    MOOD_SICK,
    MOOD_SCARED
} PetMood;

typedef enum {
    MENU_FEED = 0,
    MENU_PLAY = 1,
    MENU_REST = 2,
    MENU_RESET = 3,
    MENU_COUNT = 4
} PetMenuItem;

typedef enum {
    BEEP_NONE = 0,
    BEEP_CLICK,
    BEEP_ALERT,
    BEEP_SICK,
    BEEP_SCARED,
    BEEP_LEVELUP,
    BEEP_RESET,
    BEEP_STARTUP
} BuzzerPattern;

typedef enum {
    LED_OFF = 0,
    LED_SOLID,
    LED_BLINK_SLOW,
    LED_BLINK_FAST,
    LED_BREATHE_SLEEP,
    LED_BREATHE_CALM,
    LED_BREATHE_HAPPY,
    LED_BREATHE_WARN,
    LED_BREATHE_URGENT,
    LED_PULSE_ACTION,
    LED_PULSE_LEVELUP
} LedMode;

typedef struct {
    BuzzerPattern beep;
    bool          mute_now;
    LedMode       led1_mode;
    LedMode       led4_mode;
} PetOutputCmd;

typedef struct {
    /* Core 4 attributes [0..100] */
    float    satiety;
    float    happiness;
    float    energy;
    float    affinity;

    /* Derived metrics */
    uint8_t  level;    /* 1..3 */
    float    vitality; /* 0..100 */
    PetMood  mood;

    /* Hysteresis flags */
    bool     is_scared;
    bool     is_sick;
    bool     is_sleepy;
    bool     is_hungry;
    bool     is_uncomfort;
    bool     is_happy;

    /* Menu selection & smooth slide animation */
    PetMenuItem selected_menu;
    int16_t     menu_scroll_px;

    /* Sensor snapshot */
    bool     sht20_ok;
    bool     adxl_ok;
    float    temp_c;
    float    hum_rh;
    float    comfort_index;
    float    env_decay_mult;

    /* Timing & cooldowns (monotonic ms) */
    uint64_t last_tick_ms;
    uint64_t scared_until_ms;
    uint64_t reset_confirm_until_ms;
    uint64_t last_btn_action_ms;
    uint64_t last_motion_action_ms;
    uint64_t last_sick_remind_ms;
    bool     muted_alert;

    /* Transient OLED toast */
    char     toast[24];
    uint64_t toast_until_ms;

    /* Persistence & rendering dirty flags */
    bool     dirty;
    bool     force_save;
    bool     ui_dirty;
} PetState;

void        pet_core_init(PetState *pet, uint64_t now_ms);
void        pet_core_reset(PetState *pet, uint64_t now_ms, PetOutputCmd *out);
void        pet_core_tick(PetState *pet, uint64_t now_ms, PetOutputCmd *out);
void        pet_core_on_key_s2(PetState *pet, uint64_t now_ms, PetOutputCmd *out);
void        pet_core_on_key_s3(PetState *pet, uint64_t now_ms, PetOutputCmd *out);
void        pet_core_on_motion(PetState *pet, MotionEvent ev, uint64_t now_ms, PetOutputCmd *out);
void        pet_core_on_env(PetState *pet, const EnvAlgoState *env);
void        pet_core_on_adxl_status(PetState *pet, bool ok);
const char *pet_mood_name(PetMood mood);

int         pet_storage_save(const PetState *pet, const char *path);
int         pet_storage_load(PetState *pet, const char *path, uint64_t now_ms);

#endif /* PET_CORE_H */
