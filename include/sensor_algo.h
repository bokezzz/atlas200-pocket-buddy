#ifndef SENSOR_ALGO_H
#define SENSOR_ALGO_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    float x; /* posterior state estimate */
    float p; /* posterior error covariance */
    float q; /* process noise covariance */
    float r; /* measurement noise covariance */
    float k; /* latest Kalman gain */
} Kalman1D;

typedef enum {
    MOTION_NONE = 0,
    MOTION_PET,
    MOTION_PLAY,
    MOTION_SCARE
} MotionEvent;

typedef struct {
    bool     calibrated;
    uint32_t cal_count;
    float    cal_sum_x;
    float    cal_sum_y;
    float    base_ax;
    float    base_ay;

    bool     filt_init;
    Kalman1D kf_ax;
    Kalman1D kf_ay;
    float    filt_ax;
    float    filt_ay;
    float    prev_raw_ax;
    float    prev_raw_ay;

    float    tilt_deg;
    float    innovation_deg;
    float    motion_energy;

    uint32_t pet_hold_ticks;
    uint32_t play_hold_ticks;

    /* Schmitt-trigger return-to-level lock */
    bool     locked;
    uint32_t unlock_ticks;

    uint64_t last_motion_ms;
    uint64_t last_scare_ms;
} AdxlAlgoState;

typedef struct {
    bool     available;
    bool     initialized;
    Kalman1D kf_temp;
    Kalman1D kf_hum;
    float    fast_temp;
    float    fast_hum;
    float    base_temp;
    float    base_hum;
    float    comfort_index;
    bool     uncomfortable;
    float    decay_mult;
} EnvAlgoState;

void        kalman1d_init(Kalman1D *kf, float q, float r, float init_x, float init_p);
float       kalman1d_update(Kalman1D *kf, float measurement);

void        adxl_algo_init(AdxlAlgoState *st);
MotionEvent adxl_algo_update(AdxlAlgoState *st,
                             float raw_ax_deg,
                             float raw_ay_deg,
                             float mag_g,
                             uint64_t now_ms);

void env_algo_init(EnvAlgoState *st);
void env_algo_update(EnvAlgoState *st, float temp_c, float hum_rh);
void env_algo_mark_unavailable(EnvAlgoState *st);

#endif /* SENSOR_ALGO_H */
