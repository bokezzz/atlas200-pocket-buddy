#include "sensor_algo.h"

#include <math.h>
#include <string.h>

#include "pet_config.h"

static float clampf(float val, float lo, float hi) {
    if (val < lo) {
        return lo;
    }
    if (val > hi) {
        return hi;
    }
    return val;
}

static bool cooldown_elapsed(uint64_t last_ms, uint64_t now_ms, uint64_t cooldown_ms) {
    if (last_ms == 0U) {
        return true;
    }
    if (now_ms < last_ms) {
        return false;
    }
    return (now_ms - last_ms) >= cooldown_ms;
}

void kalman1d_init(Kalman1D *kf, float q, float r, float init_x, float init_p) {
    if (kf == NULL) {
        return;
    }
    kf->x = init_x;
    kf->p = (init_p > 0.0f) ? init_p : 1.0f;
    kf->q = (q > 0.0f) ? q : 0.01f;
    kf->r = (r > 0.0f) ? r : 0.1f;
    kf->k = 0.0f;
}

float kalman1d_update(Kalman1D *kf, float measurement) {
    if (kf == NULL) {
        return measurement;
    }
    /* Predict */
    float p_pred = kf->p + kf->q;
    /* Update */
    float denom = p_pred + kf->r;
    float k = (denom > 1e-9f) ? (p_pred / denom) : 1.0f;
    kf->x = kf->x + k * (measurement - kf->x);
    kf->p = (1.0f - k) * p_pred;
    kf->k = k;
    return kf->x;
}

void adxl_algo_init(AdxlAlgoState *st) {
    if (st == NULL) {
        return;
    }
    memset(st, 0, sizeof(*st));
}

MotionEvent adxl_algo_update(AdxlAlgoState *st,
                             float raw_ax_deg,
                             float raw_ay_deg,
                             float mag_g,
                             uint64_t now_ms) {
    if (st == NULL) {
        return MOTION_NONE;
    }

    /* Phase 1: zero-point calibration while board sits flat at startup */
    if (!st->calibrated) {
        st->cal_sum_x += raw_ax_deg;
        st->cal_sum_y += raw_ay_deg;
        st->cal_count++;
        st->prev_raw_ax = raw_ax_deg;
        st->prev_raw_ay = raw_ay_deg;

        if (st->cal_count >= ADXL_CAL_SAMPLES) {
            st->base_ax = st->cal_sum_x / (float)st->cal_count;
            st->base_ay = st->cal_sum_y / (float)st->cal_count;
            kalman1d_init(&st->kf_ax, ADXL_KF_Q, ADXL_KF_R, st->base_ax, 1.0f);
            kalman1d_init(&st->kf_ay, ADXL_KF_Q, ADXL_KF_R, st->base_ay, 1.0f);
            st->filt_ax = st->base_ax;
            st->filt_ay = st->base_ay;
            st->filt_init = true;
            st->calibrated = true;
        }
        return MOTION_NONE;
    }

    if (!st->filt_init) {
        kalman1d_init(&st->kf_ax, ADXL_KF_Q, ADXL_KF_R, raw_ax_deg, 1.0f);
        kalman1d_init(&st->kf_ay, ADXL_KF_Q, ADXL_KF_R, raw_ay_deg, 1.0f);
        st->filt_ax = raw_ax_deg;
        st->filt_ay = raw_ay_deg;
        st->prev_raw_ax = raw_ax_deg;
        st->prev_raw_ay = raw_ay_deg;
        st->filt_init = true;
    }

    /* Dynamic step (deg/sample), Kalman innovation, and linear g-shock */
    float raw_dx = raw_ax_deg - st->prev_raw_ax;
    float raw_dy = raw_ay_deg - st->prev_raw_ay;
    float frame_step = sqrtf(raw_dx * raw_dx + raw_dy * raw_dy);
    float g_shock = fabsf(mag_g - 1.0f);

    float innov_x = raw_ax_deg - st->kf_ax.x;
    float innov_y = raw_ay_deg - st->kf_ay.x;
    st->innovation_deg = sqrtf(innov_x * innov_x + innov_y * innov_y);

    st->prev_raw_ax = raw_ax_deg;
    st->prev_raw_ay = raw_ay_deg;

    /* 1D Kalman filtering for static tilt angle */
    st->filt_ax = kalman1d_update(&st->kf_ax, raw_ax_deg);
    st->filt_ay = kalman1d_update(&st->kf_ay, raw_ay_deg);

    float d_base_x = st->filt_ax - st->base_ax;
    float d_base_y = st->filt_ay - st->base_ay;
    st->tilt_deg = sqrtf(d_base_x * d_base_x + d_base_y * d_base_y);

    st->motion_energy = ADXL_ENERGY_ALPHA * frame_step
                      + (1.0f - ADXL_ENERGY_ALPHA) * st->motion_energy;

    /* Shock / knock detection interrupts tilt or play locks */
    if ((frame_step >= ADXL_SCARE_DANGLE || g_shock >= ADXL_SCARE_GSHOCK) &&
        cooldown_elapsed(st->last_scare_ms, now_ms, SCARE_COOLDOWN_MS)) {
        st->last_scare_ms = (now_ms == 0U) ? 1U : now_ms;
        st->last_motion_ms = st->last_scare_ms;
        st->pet_hold_ticks = 0U;
        st->play_hold_ticks = 0U;
        st->locked = true;
        st->unlock_ticks = 0U;
        return MOTION_SCARE;
    }

    /* Schmitt-trigger return-to-level lock prevents repeat firing while tilted */
    if (st->locked) {
        if (st->tilt_deg < ADXL_UNLOCK_TILT && st->motion_energy < ADXL_UNLOCK_ENERGY) {
            st->unlock_ticks++;
            if (st->unlock_ticks >= ADXL_UNLOCK_TICKS) {
                st->locked = false;
                st->unlock_ticks = 0U;
            }
        } else {
            st->unlock_ticks = 0U;
        }
        st->pet_hold_ticks = 0U;
        st->play_hold_ticks = 0U;
        return MOTION_NONE;
    }

    if (!cooldown_elapsed(st->last_motion_ms, now_ms, MOTION_COOLDOWN_MS)) {
        st->pet_hold_ticks = 0U;
        st->play_hold_ticks = 0U;
        return MOTION_NONE;
    }

    /* Grade motion: rhythmic shake -> PLAY, gentle sustained tilt -> PET */
    if (st->motion_energy >= ADXL_PLAY_ENERGY_MIN &&
        st->motion_energy <= ADXL_PLAY_ENERGY_MAX) {
        st->play_hold_ticks++;
        st->pet_hold_ticks = 0U;
        if (st->play_hold_ticks >= ADXL_HOLD_TICKS) {
            st->play_hold_ticks = 0U;
            st->locked = true;
            st->unlock_ticks = 0U;
            st->last_motion_ms = (now_ms == 0U) ? 1U : now_ms;
            return MOTION_PLAY;
        }
    } else if (st->tilt_deg >= ADXL_PET_MIN_DEG &&
               st->tilt_deg <= ADXL_PET_MAX_DEG &&
               st->motion_energy < ADXL_PLAY_ENERGY_MIN) {
        st->pet_hold_ticks++;
        st->play_hold_ticks = 0U;
        if (st->pet_hold_ticks >= ADXL_HOLD_TICKS) {
            st->pet_hold_ticks = 0U;
            st->locked = true;
            st->unlock_ticks = 0U;
            st->last_motion_ms = (now_ms == 0U) ? 1U : now_ms;
            return MOTION_PET;
        }
    } else {
        st->pet_hold_ticks = 0U;
        st->play_hold_ticks = 0U;
    }

    return MOTION_NONE;
}

void env_algo_init(EnvAlgoState *st) {
    if (st == NULL) {
        return;
    }
    memset(st, 0, sizeof(*st));
    st->comfort_index = 100.0f;
    st->decay_mult = 1.0f;
}

void env_algo_mark_unavailable(EnvAlgoState *st) {
    if (st == NULL) {
        return;
    }
    st->available = false;
    st->uncomfortable = false;
    st->comfort_index = 100.0f;
    st->decay_mult = 1.0f;
}

void env_algo_update(EnvAlgoState *st, float temp_c, float hum_rh) {
    if (st == NULL) {
        return;
    }

    st->available = true;

    if (!st->initialized) {
        kalman1d_init(&st->kf_temp, SHT20_KF_Q, SHT20_KF_R, temp_c, 1.0f);
        kalman1d_init(&st->kf_hum, SHT20_KF_Q, SHT20_KF_R, hum_rh, 1.0f);
        st->fast_temp = temp_c;
        st->fast_hum = hum_rh;
        st->base_temp = temp_c;
        st->base_hum = hum_rh;
        st->initialized = true;
    } else {
        st->fast_temp = kalman1d_update(&st->kf_temp, temp_c);
        st->fast_hum = kalman1d_update(&st->kf_hum, hum_rh);

        /*
         * Conditional baseline tracking:
         * Absorb slow board self-heating while freezing baseline during sharp
         * external events (hand cover / breathing onto sensor).
         */
        float dt_abs = fabsf(st->fast_temp - st->base_temp);
        float dh_abs = fabsf(st->fast_hum - st->base_hum);
        if (dt_abs < SHT20_BASE_FREEZE_DT && dh_abs < SHT20_BASE_FREEZE_DH) {
            st->base_temp = SHT20_BASE_ALPHA * st->fast_temp
                          + (1.0f - SHT20_BASE_ALPHA) * st->base_temp;
            st->base_hum = SHT20_BASE_ALPHA * st->fast_hum
                         + (1.0f - SHT20_BASE_ALPHA) * st->base_hum;
        }
    }

    /* Dead-zone linear penalties combining absolute & relative thresholds */
    float t_over_abs = fmaxf(0.0f, st->fast_temp - SHT20_TEMP_ABS_LIMIT);
    float t_over_rel = fmaxf(0.0f, (st->fast_temp - st->base_temp) - SHT20_TEMP_REL_DEADZONE);
    float p_temp = fmaxf(t_over_abs, t_over_rel) * SHT20_TEMP_PENALTY_SCALE;

    float h_over_abs = fmaxf(0.0f, st->fast_hum - SHT20_HUM_ABS_LIMIT);
    float h_over_rel = fmaxf(0.0f, (st->fast_hum - st->base_hum) - SHT20_HUM_REL_DEADZONE);
    float p_hum = fmaxf(h_over_abs, h_over_rel) * SHT20_HUM_PENALTY_SCALE;

    float ci = clampf(100.0f - p_temp - p_hum, 0.0f, 100.0f);
    st->comfort_index = ci;

    /* Hysteresis prevents flapping around the comfort boundary */
    if (!st->uncomfortable && ci < SHT20_CI_ENTER_UNCOMFORT) {
        st->uncomfortable = true;
    } else if (st->uncomfortable && ci > SHT20_CI_EXIT_UNCOMFORT) {
        st->uncomfortable = false;
    }

    /* Map comfort index continuously to pet decay multiplier */
    if (ci >= SHT20_CI_COMFORT_HIGH) {
        st->decay_mult = 1.0f;
    } else if (ci >= SHT20_CI_ENTER_UNCOMFORT) {
        float span = SHT20_CI_COMFORT_HIGH - SHT20_CI_ENTER_UNCOMFORT;
        st->decay_mult = 1.0f + 0.5f * ((SHT20_CI_COMFORT_HIGH - ci) / span);
    } else {
        float ratio = (SHT20_CI_ENTER_UNCOMFORT - ci) / SHT20_CI_ENTER_UNCOMFORT;
        st->decay_mult = 1.5f + (SHT20_MAX_DECAY_MULT - 1.5f) * ratio;
    }
}
