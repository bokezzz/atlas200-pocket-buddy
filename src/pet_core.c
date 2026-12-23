#define _POSIX_C_SOURCE 200809L

#include "pet_core.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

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

static void clear_output(PetOutputCmd *out) {
    if (out != NULL) {
        out->beep = BEEP_NONE;
        out->mute_now = false;
        out->led1_mode = LED_OFF;
        out->led4_mode = LED_OFF;
    }
}

static bool cooldown_ready(uint64_t last_ms, uint64_t now_ms, uint64_t cooldown_ms) {
    if (last_ms == 0U) {
        return true;
    }
    if (now_ms < last_ms) {
        return false;
    }
    return (now_ms - last_ms) >= cooldown_ms;
}

static uint64_t mark_ts(uint64_t now_ms) {
    return (now_ms == 0U) ? 1U : now_ms;
}

static void set_toast(PetState *pet, const char *msg, uint64_t now_ms) {
    snprintf(pet->toast, sizeof(pet->toast), "%s", msg);
    pet->toast_until_ms = now_ms + TOAST_DURATION_MS;
    pet->ui_dirty = true;
}

static uint8_t compute_level(float affinity) {
    if (affinity >= PET_LV3_AFFINITY) {
        return 3U;
    }
    if (affinity >= PET_LV2_AFFINITY) {
        return 2U;
    }
    return 1U;
}

static float level_decay_mult(uint8_t level) {
    if (level >= 3U) {
        return PET_LV3_DECAY_MULT;
    }
    if (level == 2U) {
        return PET_LV2_DECAY_MULT;
    }
    return PET_LV1_DECAY_MULT;
}

static bool is_abnormal_mood(PetMood mood) {
    return mood == MOOD_SCARED ||
           mood == MOOD_SICK ||
           mood == MOOD_SLEEPY ||
           mood == MOOD_HUNGRY ||
           mood == MOOD_UNCOMFORT;
}

static LedMode led1_for_mood(PetMood mood) {
    switch (mood) {
        case MOOD_HAPPY:
            return LED_BREATHE_HAPPY;
        case MOOD_SLEEPY:
            return LED_BREATHE_SLEEP;
        case MOOD_SICK:
        case MOOD_SCARED:
            return LED_OFF;
        case MOOD_NORMAL:
        case MOOD_HUNGRY:
        case MOOD_UNCOMFORT:
        default:
            return LED_BREATHE_CALM;
    }
}

static LedMode led4_for_mood(PetMood mood) {
    switch (mood) {
        case MOOD_SCARED:
        case MOOD_SICK:
            return LED_BREATHE_URGENT;
        case MOOD_SLEEPY:
        case MOOD_HUNGRY:
            return LED_SOLID;
        case MOOD_UNCOMFORT:
            return LED_BREATHE_WARN;
        default:
            return LED_OFF;
    }
}

static void update_mood_machine(PetState *pet, uint64_t now_ms, PetOutputCmd *out) {
    PetMood prev_mood = pet->mood;

    uint8_t new_level = compute_level(pet->affinity);
    if (new_level != pet->level) {
        pet->level = new_level;
        pet->ui_dirty = true;
    }

    float ci_for_vit = pet->sht20_ok ? pet->comfort_index : 100.0f;
    pet->vitality = clampf(PET_VIT_W_SAT * pet->satiety +
                           PET_VIT_W_ENG * pet->energy +
                           PET_VIT_W_HAP * pet->happiness +
                           PET_VIT_W_CI  * ci_for_vit,
                           PET_STAT_MIN,
                           PET_STAT_MAX);

    /* Hysteresis flags prevent flickering on threshold boundaries */
    pet->is_scared = (pet->scared_until_ms > 0U && now_ms < pet->scared_until_ms);

    if (!pet->is_sick) {
        if (pet->vitality < PET_SICK_ENTER_VIT ||
            (pet->satiety <= PET_SICK_ENTER_SAT && pet->energy <= PET_SICK_ENTER_ENG)) {
            pet->is_sick = true;
        }
    } else {
        if (pet->vitality >= PET_SICK_EXIT_VIT &&
            (pet->satiety > PET_SICK_EXIT_SAT || pet->energy > PET_SICK_EXIT_ENG)) {
            pet->is_sick = false;
        }
    }

    if (!pet->is_sleepy && pet->energy <= PET_SLEEPY_ENTER_ENG) {
        pet->is_sleepy = true;
    } else if (pet->is_sleepy && pet->energy >= PET_SLEEPY_EXIT_ENG) {
        pet->is_sleepy = false;
    }

    if (!pet->is_hungry && pet->satiety <= PET_HUNGRY_ENTER_SAT) {
        pet->is_hungry = true;
    } else if (pet->is_hungry && pet->satiety >= PET_HUNGRY_EXIT_SAT) {
        pet->is_hungry = false;
    }

    if (!pet->sht20_ok) {
        pet->is_uncomfort = false;
    }

    if (!pet->is_happy && pet->happiness >= PET_HAPPY_ENTER_HAP) {
        pet->is_happy = true;
    } else if (pet->is_happy && pet->happiness <= PET_HAPPY_EXIT_HAP) {
        pet->is_happy = false;
    }

    /* Priority: SCARED > SICK > SLEEPY > HUNGRY > UNCOMFORT > HAPPY > NORMAL */
    PetMood next_mood = MOOD_NORMAL;
    if (pet->is_scared) {
        next_mood = MOOD_SCARED;
    } else if (pet->is_sick) {
        next_mood = MOOD_SICK;
    } else if (pet->is_sleepy) {
        next_mood = MOOD_SLEEPY;
    } else if (pet->is_hungry) {
        next_mood = MOOD_HUNGRY;
    } else if (pet->is_uncomfort) {
        next_mood = MOOD_UNCOMFORT;
    } else if (pet->is_happy) {
        next_mood = MOOD_HAPPY;
    }

    pet->mood = next_mood;
    if (next_mood != prev_mood) {
        pet->ui_dirty = true;
        if (next_mood == MOOD_SICK) {
            pet->muted_alert = false;
            pet->last_sick_remind_ms = mark_ts(now_ms);
            if (out != NULL && out->beep == BEEP_NONE) {
                out->beep = BEEP_SICK;
            }
        } else if (next_mood == MOOD_SLEEPY ||
                   next_mood == MOOD_HUNGRY ||
                   next_mood == MOOD_UNCOMFORT) {
            pet->muted_alert = false;
            if (out != NULL && out->beep == BEEP_NONE) {
                out->beep = BEEP_ALERT;
            }
        } else if (!is_abnormal_mood(next_mood)) {
            pet->muted_alert = false;
        }
    } else if (next_mood == MOOD_SICK &&
               !pet->muted_alert &&
               cooldown_ready(pet->last_sick_remind_ms, now_ms, SICK_REMINDER_MS)) {
        pet->last_sick_remind_ms = mark_ts(now_ms);
        if (out != NULL && out->beep == BEEP_NONE) {
            out->beep = BEEP_SICK;
        }
    }

    if (out != NULL) {
        if (out->led1_mode == LED_OFF) {
            out->led1_mode = led1_for_mood(pet->mood);
        }
        out->led4_mode = led4_for_mood(pet->mood);
    }
}

static void add_affinity_with_levelup(PetState *pet,
                                      float delta,
                                      uint64_t now_ms,
                                      PetOutputCmd *out) {
    uint8_t old_level = pet->level;
    pet->affinity = clampf(pet->affinity + delta, PET_STAT_MIN, PET_STAT_MAX);
    pet->level = compute_level(pet->affinity);
    if (pet->level > old_level) {
        set_toast(pet, "LEVEL UP!", now_ms);
        if (out != NULL) {
            out->beep = BEEP_LEVELUP;
            out->led1_mode = LED_PULSE_LEVELUP;
        }
    }
}

void pet_core_init(PetState *pet, uint64_t now_ms) {
    if (pet == NULL) {
        return;
    }
    memset(pet, 0, sizeof(*pet));
    pet->satiety = PET_INIT_SATIETY;
    pet->happiness = PET_INIT_HAPPINESS;
    pet->energy = PET_INIT_ENERGY;
    pet->affinity = PET_INIT_AFFINITY;
    pet->level = compute_level(pet->affinity);
    pet->selected_menu = MENU_FEED;
    pet->sht20_ok = false;
    pet->adxl_ok = false;
    pet->comfort_index = 100.0f;
    pet->env_decay_mult = 1.0f;
    pet->last_tick_ms = now_ms;
    pet->ui_dirty = true;
    update_mood_machine(pet, now_ms, NULL);
}

void pet_core_reset(PetState *pet, uint64_t now_ms, PetOutputCmd *out) {
    if (pet == NULL) {
        return;
    }
    clear_output(out);

    /* Preserve live sensor snapshot while resetting all gameplay state */
    bool  sht20_ok       = pet->sht20_ok;
    bool  adxl_ok        = pet->adxl_ok;
    float temp_c         = pet->temp_c;
    float hum_rh         = pet->hum_rh;
    float comfort_index  = pet->comfort_index;
    float env_decay_mult = pet->env_decay_mult;
    bool  is_uncomfort   = pet->is_uncomfort;

    memset(pet, 0, sizeof(*pet));

    pet->satiety = PET_INIT_SATIETY;
    pet->happiness = PET_INIT_HAPPINESS;
    pet->energy = PET_INIT_ENERGY;
    pet->affinity = PET_INIT_AFFINITY;
    pet->level = compute_level(pet->affinity);
    pet->selected_menu = MENU_FEED;
    pet->menu_scroll_px = 0;

    pet->sht20_ok = sht20_ok;
    pet->adxl_ok = adxl_ok;
    pet->temp_c = temp_c;
    pet->hum_rh = hum_rh;
    pet->comfort_index = comfort_index;
    pet->env_decay_mult = env_decay_mult;
    pet->is_uncomfort = is_uncomfort;

    pet->last_tick_ms = now_ms;
    set_toast(pet, "Reset Done! LV.1", now_ms);
    pet->dirty = true;
    pet->force_save = true;
    pet->ui_dirty = true;

    if (out != NULL) {
        out->mute_now = true;
        out->beep = BEEP_RESET;
        out->led1_mode = LED_PULSE_ACTION;
    }
    update_mood_machine(pet, now_ms, out);
}

void pet_core_tick(PetState *pet, uint64_t now_ms, PetOutputCmd *out) {
    if (pet == NULL) {
        return;
    }
    clear_output(out);

    if (pet->toast[0] != '\0' && now_ms >= pet->toast_until_ms) {
        pet->toast[0] = '\0';
        pet->ui_dirty = true;
    }

    if (pet->reset_confirm_until_ms > 0U && now_ms >= pet->reset_confirm_until_ms) {
        pet->reset_confirm_until_ms = 0U;
    }

    /* Advance smooth flowing slide offset for bottom menu */
    if (pet->menu_scroll_px > 0) {
        if (pet->menu_scroll_px > MENU_SLIDE_STEP_PX) {
            pet->menu_scroll_px = (int16_t)(pet->menu_scroll_px - MENU_SLIDE_STEP_PX);
        } else {
            pet->menu_scroll_px = 0;
        }
        pet->ui_dirty = true;
    } else if (pet->menu_scroll_px < 0) {
        if (pet->menu_scroll_px < -MENU_SLIDE_STEP_PX) {
            pet->menu_scroll_px = (int16_t)(pet->menu_scroll_px + MENU_SLIDE_STEP_PX);
        } else {
            pet->menu_scroll_px = 0;
        }
        pet->ui_dirty = true;
    }

    if (now_ms > pet->last_tick_ms) {
        uint64_t dt_ms = now_ms - pet->last_tick_ms;
        float dt_min = (float)dt_ms / 60000.0f;
        float lvl_mult = level_decay_mult(pet->level);
        float env_mult = pet->sht20_ok ? pet->env_decay_mult : 1.0f;
        float hap_hunger_mult = pet->is_hungry ? 2.0f : 1.0f;
        float eng_env_mult = pet->is_uncomfort ? 1.25f : 1.0f;

        int old_s = (int)pet->satiety;
        int old_h = (int)pet->happiness;
        int old_e = (int)pet->energy;

        pet->satiety = clampf(pet->satiety - PET_DECAY_SAT_PER_MIN * dt_min * lvl_mult,
                              PET_STAT_MIN, PET_STAT_MAX);
        pet->happiness = clampf(pet->happiness - PET_DECAY_HAP_PER_MIN * dt_min * lvl_mult * env_mult * hap_hunger_mult,
                                PET_STAT_MIN, PET_STAT_MAX);
        pet->energy = clampf(pet->energy - PET_DECAY_ENG_PER_MIN * dt_min * lvl_mult * eng_env_mult,
                             PET_STAT_MIN, PET_STAT_MAX);

        if ((int)pet->satiety != old_s ||
            (int)pet->happiness != old_h ||
            (int)pet->energy != old_e) {
            pet->dirty = true;
            pet->ui_dirty = true;
        }
        pet->last_tick_ms = now_ms;
    }

    update_mood_machine(pet, now_ms, out);
}

void pet_core_on_key_s2(PetState *pet, uint64_t now_ms, PetOutputCmd *out) {
    if (pet == NULL) {
        return;
    }
    clear_output(out);

    pet->selected_menu = (PetMenuItem)(((int)pet->selected_menu + 1) % (int)MENU_COUNT);
    pet->menu_scroll_px = MENU_ITEM_STRIDE_PX;
    pet->reset_confirm_until_ms = 0U;
    pet->ui_dirty = true;

    /* Any key press silences active buzzer alert and postpones SICK reminder */
    pet->muted_alert = true;
    pet->last_sick_remind_ms = mark_ts(now_ms);
    if (out != NULL) {
        out->mute_now = true;
        out->led4_mode = led4_for_mood(pet->mood);
    }
}

void pet_core_on_key_s3(PetState *pet, uint64_t now_ms, PetOutputCmd *out) {
    if (pet == NULL) {
        return;
    }
    clear_output(out);

    /* Any key press silences active alert */
    pet->muted_alert = true;
    pet->last_sick_remind_ms = mark_ts(now_ms);
    if (out != NULL) {
        out->mute_now = true;
    }

    /* Two-step Reset bypasses button cooldown once armed for immediate double-tap */
    if (pet->selected_menu == MENU_RESET) {
        if (pet->reset_confirm_until_ms > 0U && now_ms < pet->reset_confirm_until_ms) {
            pet_core_reset(pet, now_ms, out);
            return;
        }
        pet->reset_confirm_until_ms = now_ms + RESET_CONFIRM_MS;
        set_toast(pet, "S3 again to RESET!", now_ms);
        if (out != NULL) {
            out->beep = BEEP_CLICK;
            out->led4_mode = led4_for_mood(pet->mood);
        }
        pet->ui_dirty = true;
        return;
    }

    if (!cooldown_ready(pet->last_btn_action_ms, now_ms, BTN_COOLDOWN_MS)) {
        set_toast(pet, "Wait a moment...", now_ms);
        if (out != NULL) {
            out->led4_mode = led4_for_mood(pet->mood);
        }
        return;
    }

    pet->last_btn_action_ms = mark_ts(now_ms);
    bool action_ok = false;

    switch (pet->selected_menu) {
        case MENU_FEED:
            pet->satiety = clampf(pet->satiety + PET_FEED_SAT, PET_STAT_MIN, PET_STAT_MAX);
            pet->happiness = clampf(pet->happiness + PET_FEED_HAP, PET_STAT_MIN, PET_STAT_MAX);
            set_toast(pet, "Yum! SAT+20 HAP+3", now_ms);
            if (out != NULL) {
                out->led1_mode = LED_PULSE_ACTION;
            }
            add_affinity_with_levelup(pet, PET_FEED_AFF, now_ms, out);
            pet->dirty = true;
            action_ok = true;
            break;

        case MENU_PLAY:
            if (pet->is_sick) {
                set_toast(pet, "Sick! Feed & Rest", now_ms);
            } else if (pet->is_sleepy) {
                set_toast(pet, "Too Tired! Rest!", now_ms);
            } else {
                pet->happiness = clampf(pet->happiness + PET_PLAY_HAP, PET_STAT_MIN, PET_STAT_MAX);
                pet->energy = clampf(pet->energy + PET_PLAY_ENG, PET_STAT_MIN, PET_STAT_MAX);
                set_toast(pet, "Fun! HAP+15 ENG-10", now_ms);
                if (out != NULL) {
                    out->led1_mode = LED_PULSE_ACTION;
                }
                add_affinity_with_levelup(pet, PET_PLAY_AFF, now_ms, out);
                pet->dirty = true;
                action_ok = true;
            }
            break;

        case MENU_REST: {
            float gain = pet->is_hungry ? (PET_REST_ENG * 0.5f) : PET_REST_ENG;
            pet->energy = clampf(pet->energy + gain, PET_STAT_MIN, PET_STAT_MAX);
            if (pet->is_hungry) {
                set_toast(pet, "Nap(Hng) ENG+10", now_ms);
            } else {
                set_toast(pet, "Good Nap! ENG+20", now_ms);
            }
            if (out != NULL) {
                out->led1_mode = LED_PULSE_ACTION;
            }
            add_affinity_with_levelup(pet, PET_REST_AFF, now_ms, out);
            pet->dirty = true;
            action_ok = true;
            break;
        }

        default:
            break;
    }

    pet->ui_dirty = true;
    update_mood_machine(pet, now_ms, out);
    if (action_ok && out != NULL && out->beep == BEEP_NONE) {
        out->beep = BEEP_CLICK;
    }
}

void pet_core_on_motion(PetState *pet, MotionEvent ev, uint64_t now_ms, PetOutputCmd *out) {
    if (pet == NULL) {
        return;
    }
    clear_output(out);

    if (ev == MOTION_NONE) {
        if (out != NULL) {
            out->led4_mode = led4_for_mood(pet->mood);
        }
        return;
    }

    if (ev == MOTION_SCARE) {
        pet->happiness = clampf(pet->happiness + PET_SCARE_HAP, PET_STAT_MIN, PET_STAT_MAX);
        pet->energy = clampf(pet->energy + PET_SCARE_ENG, PET_STAT_MIN, PET_STAT_MAX);
        pet->scared_until_ms = now_ms + SCARED_DURATION_MS;
        pet->muted_alert = false;
        set_toast(pet, "Eek! Startled!", now_ms);
        if (out != NULL) {
            out->beep = BEEP_SCARED;
        }
        pet->dirty = true;
        pet->ui_dirty = true;
        update_mood_machine(pet, now_ms, out);
        return;
    }

    if (!cooldown_ready(pet->last_motion_action_ms, now_ms, MOTION_COOLDOWN_MS)) {
        if (out != NULL) {
            out->led4_mode = led4_for_mood(pet->mood);
        }
        return;
    }

    pet->last_motion_action_ms = mark_ts(now_ms);

    if (ev == MOTION_PET) {
        pet->happiness = clampf(pet->happiness + PET_MOTION_PET_HAP, PET_STAT_MIN, PET_STAT_MAX);
        set_toast(pet, "Petting! HAP+3", now_ms);
        if (out != NULL) {
            out->led1_mode = LED_PULSE_ACTION;
        }
        add_affinity_with_levelup(pet, PET_MOTION_PET_AFF, now_ms, out);
        pet->dirty = true;
        pet->ui_dirty = true;
    } else if (ev == MOTION_PLAY) {
        if (pet->is_sick || pet->is_sleepy) {
            set_toast(pet, "Tired! No Shake!", now_ms);
            pet->ui_dirty = true;
        } else {
            pet->happiness = clampf(pet->happiness + PET_MOTION_PLAY_HAP, PET_STAT_MIN, PET_STAT_MAX);
            pet->energy = clampf(pet->energy + PET_MOTION_PLAY_ENG, PET_STAT_MIN, PET_STAT_MAX);
            set_toast(pet, "Shake! HAP+5 ENG-3", now_ms);
            if (out != NULL) {
                out->led1_mode = LED_PULSE_ACTION;
            }
            add_affinity_with_levelup(pet, PET_MOTION_PLAY_AFF, now_ms, out);
            pet->dirty = true;
            pet->ui_dirty = true;
        }
    }

    update_mood_machine(pet, now_ms, out);
}

void pet_core_on_env(PetState *pet, const EnvAlgoState *env) {
    if (pet == NULL || env == NULL) {
        return;
    }

    if (!env->available) {
        if (pet->sht20_ok) {
            pet->sht20_ok = false;
            pet->is_uncomfort = false;
            pet->comfort_index = 100.0f;
            pet->env_decay_mult = 1.0f;
            pet->ui_dirty = true;
        }
        return;
    }

    if (!pet->sht20_ok ||
        (int)pet->temp_c != (int)env->fast_temp ||
        (int)pet->hum_rh != (int)env->fast_hum ||
        (int)pet->comfort_index != (int)env->comfort_index ||
        pet->is_uncomfort != env->uncomfortable) {
        pet->ui_dirty = true;
    }

    pet->sht20_ok = true;
    pet->temp_c = env->fast_temp;
    pet->hum_rh = env->fast_hum;
    pet->comfort_index = env->comfort_index;
    pet->env_decay_mult = env->decay_mult;
    pet->is_uncomfort = env->uncomfortable;
}

void pet_core_on_adxl_status(PetState *pet, bool ok) {
    if (pet == NULL) {
        return;
    }
    if (pet->adxl_ok != ok) {
        pet->adxl_ok = ok;
        pet->ui_dirty = true;
    }
}

const char *pet_mood_name(PetMood mood) {
    switch (mood) {
        case MOOD_NORMAL:    return "NORMAL";
        case MOOD_HAPPY:     return "HAPPY";
        case MOOD_UNCOMFORT: return "UNCOMF";
        case MOOD_HUNGRY:    return "HUNGRY";
        case MOOD_SLEEPY:    return "SLEEPY";
        case MOOD_SICK:      return "SICK";
        case MOOD_SCARED:    return "SCARED";
        default:             return "NORMAL";
    }
}

int pet_storage_save(const PetState *pet, const char *path) {
    if (pet == NULL || path == NULL || path[0] == '\0') {
        return -1;
    }

    char tmp_path[512];
    int n = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    if (n < 0 || (size_t)n >= sizeof(tmp_path)) {
        return -1;
    }

    FILE *fp = fopen(tmp_path, "w");
    if (fp == NULL) {
        return -1;
    }

    long long epoch_now = (long long)time(NULL);
    int w = fprintf(fp,
                    "version=2\n"
                    "satiety=%.2f\n"
                    "happiness=%.2f\n"
                    "energy=%.2f\n"
                    "affinity=%.2f\n"
                    "saved_epoch=%lld\n",
                    (double)pet->satiety,
                    (double)pet->happiness,
                    (double)pet->energy,
                    (double)pet->affinity,
                    epoch_now);
    if (w < 0) {
        fclose(fp);
        remove(tmp_path);
        return -1;
    }

    if (fflush(fp) != 0) {
        fclose(fp);
        remove(tmp_path);
        return -1;
    }

    int fd = fileno(fp);
    if (fd >= 0) {
        (void)fsync(fd);
    }

    if (fclose(fp) != 0) {
        remove(tmp_path);
        return -1;
    }

    if (rename(tmp_path, path) != 0) {
        remove(tmp_path);
        return -1;
    }

    return 0;
}

static bool parse_float_strict(const char *str, float *out_val) {
    if (str == NULL || str[0] == '\0') {
        return false;
    }
    char *end = NULL;
    errno = 0;
    float val = strtof(str, &end);
    if (errno != 0 || end == str || !isfinite(val)) {
        return false;
    }
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') {
        end++;
    }
    if (*end != '\0') {
        return false;
    }
    *out_val = val;
    return true;
}

int pet_storage_load(PetState *pet, const char *path, uint64_t now_ms) {
    if (pet == NULL) {
        return -1;
    }

    pet_core_init(pet, now_ms);

    if (path == NULL || path[0] == '\0') {
        return -1;
    }

    FILE *fp = fopen(path, "r");
    if (fp == NULL) {
        return -1;
    }

    bool got_sat = false;
    bool got_hap = false;
    bool got_eng = false;
    bool got_aff = false;
    float sat = 0.0f;
    float hap = 0.0f;
    float eng = 0.0f;
    float aff = 0.0f;

    char line[128];
    while (fgets(line, sizeof(line), fp) != NULL) {
        char *eq = strchr(line, '=');
        if (eq == NULL) {
            continue;
        }
        *eq = '\0';
        const char *key = line;
        const char *val = eq + 1;

        float parsed = 0.0f;
        if (strcmp(key, "satiety") == 0 && parse_float_strict(val, &parsed)) {
            if (parsed < PET_STAT_MIN || parsed > PET_STAT_MAX) {
                fclose(fp);
                return -1;
            }
            sat = parsed;
            got_sat = true;
        } else if (strcmp(key, "happiness") == 0 && parse_float_strict(val, &parsed)) {
            if (parsed < PET_STAT_MIN || parsed > PET_STAT_MAX) {
                fclose(fp);
                return -1;
            }
            hap = parsed;
            got_hap = true;
        } else if (strcmp(key, "energy") == 0 && parse_float_strict(val, &parsed)) {
            if (parsed < PET_STAT_MIN || parsed > PET_STAT_MAX) {
                fclose(fp);
                return -1;
            }
            eng = parsed;
            got_eng = true;
        } else if (strcmp(key, "affinity") == 0 && parse_float_strict(val, &parsed)) {
            if (parsed < PET_STAT_MIN || parsed > PET_STAT_MAX) {
                fclose(fp);
                return -1;
            }
            aff = parsed;
            got_aff = true;
        }
    }

    fclose(fp);

    if (!got_sat || !got_hap || !got_eng || !got_aff) {
        return -1;
    }

    pet->satiety = sat;
    pet->happiness = hap;
    pet->energy = eng;
    pet->affinity = aff;
    pet->last_tick_ms = now_ms;
    pet->dirty = false;
    pet->ui_dirty = true;
    update_mood_machine(pet, now_ms, NULL);
    return 0;
}
