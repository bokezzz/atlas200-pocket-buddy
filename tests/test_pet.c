#define _POSIX_C_SOURCE 200809L

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "pet_config.h"
#include "pet_core.h"
#include "pet_hal.h"
#include "pet_ui.h"
#include "sensor_algo.h"

static void test_kalman1d_noise_reduction(void) {
    Kalman1D kf;
    kalman1d_init(&kf, ADXL_KF_Q, ADXL_KF_R, 0.0f, 1.0f);

    /* Feed synthetic +/-4.0 deg jitter around true angle 15.0 deg */
    const float truth = 15.0f;
    float raw_sse = 0.0f;
    float filt_sse = 0.0f;
    for (int i = 0; i < 60; i++) {
        float noise = (i % 2 == 0) ? 4.0f : -4.0f;
        float meas = truth + noise;
        float est = kalman1d_update(&kf, meas);
        if (i >= 20) {
            raw_sse += (meas - truth) * (meas - truth);
            filt_sse += (est - truth) * (est - truth);
        }
    }
    assert(kf.k > 0.05f && kf.k < 0.6f);
    assert(filt_sse < raw_sse * 0.15f); /* >85% MSE reduction */
    assert(fabsf(kf.x - truth) < 1.5f);

    printf("[PASS] test_kalman1d_noise_reduction (K=%.3f, raw_mse=%.2f -> kf_mse=%.2f)\n",
           (double)kf.k, (double)(raw_sse / 40.0f), (double)(filt_sse / 40.0f));
}

static void test_adxl_algo(void) {
    AdxlAlgoState st;
    adxl_algo_init(&st);

    uint64_t t = 1000U;
    /* 10-sample calibration with slight static board bias (2 deg, -1 deg) */
    for (uint32_t i = 0; i < ADXL_CAL_SAMPLES; i++) {
        assert(adxl_algo_update(&st, 2.0f, -1.0f, 1.0f, t) == MOTION_NONE);
        t += ADXL_POLL_MS;
    }
    assert(st.calibrated);
    assert(fabsf(st.base_ax - 2.0f) < 0.01f);
    assert(fabsf(st.base_ay + 1.0f) < 0.01f);

    /* Gentle tilt to +22 deg -> should emit MOTION_PET once after settling */
    int pet_count = 0;
    for (int i = 0; i < 20; i++) {
        MotionEvent ev = adxl_algo_update(&st, 22.0f, -1.0f, 1.0f, t);
        if (ev == MOTION_PET) {
            pet_count++;
        } else {
            assert(ev == MOTION_NONE);
        }
        t += ADXL_POLL_MS;
    }
    assert(pet_count == 1);
    assert(st.locked);

    /* Keeping tilted even past cooldown must NOT re-trigger (Schmitt lock) */
    t += MOTION_COOLDOWN_MS + 1000U;
    for (int i = 0; i < 10; i++) {
        assert(adxl_algo_update(&st, 22.0f, -1.0f, 1.0f, t) == MOTION_NONE);
        t += ADXL_POLL_MS;
    }
    assert(st.locked);

    /* Return to flat baseline -> unlock after decay & unlock ticks */
    for (int i = 0; i < 20; i++) {
        assert(adxl_algo_update(&st, 2.0f, -1.0f, 1.0f, t) == MOTION_NONE);
        t += ADXL_POLL_MS;
    }
    assert(!st.locked);

    /* Rhythmic shake (+/-15 deg alternating) -> should emit MOTION_PLAY */
    int play_count = 0;
    for (int i = 0; i < 15; i++) {
        float ax = (i % 2 == 0) ? 17.0f : -13.0f;
        MotionEvent ev = adxl_algo_update(&st, ax, -1.0f, 1.05f, t);
        if (ev == MOTION_PLAY) {
            play_count++;
        }
        t += ADXL_POLL_MS;
    }
    assert(play_count == 1);
    assert(st.locked);

    /* Knock / shock (high g_shock) interrupts lock and emits MOTION_SCARE */
    t += SCARE_COOLDOWN_MS + 1000U;
    assert(adxl_algo_update(&st, 2.0f, -1.0f, 2.1f, t) == MOTION_SCARE);

    /* Immediate second knock blocked by scare cooldown */
    t += 500U;
    assert(adxl_algo_update(&st, 55.0f, -1.0f, 2.3f, t) == MOTION_NONE);

    printf("[PASS] test_adxl_algo\n");
}

static void test_env_algo(void) {
    EnvAlgoState env;
    env_algo_init(&env);

    /* Simulate slow on-board Ascend 310 warm-up: 30 C -> 48 C gradually */
    float temp = 30.0f;
    for (int i = 0; i < 1200; i++) {
        env_algo_update(&env, temp, 32.0f);
        if (temp < 48.0f) {
            temp += 0.015f;
        }
    }
    assert(env.available);
    assert(!env.uncomfortable);
    assert(env.comfort_index > 85.0f);
    assert(fabsf(env.decay_mult - 1.0f) < 0.05f);

    float baseline_before_spike = env.base_hum;

    /* Sudden breath humidity spike (+35% RH) drops CI < 40 and freezes baseline */
    for (int i = 0; i < 12; i++) {
        env_algo_update(&env, 48.5f, 67.0f);
    }
    assert(env.comfort_index < SHT20_CI_ENTER_UNCOMFORT);
    assert(env.uncomfortable);
    assert(env.decay_mult > 1.5f);
    assert(fabsf(env.base_hum - baseline_before_spike) < 0.8f);

    /* Partial recovery inside hysteresis band (CI around 46) stays uncomfortable */
    env_algo_update(&env, 48.0f, 32.0f);
    while (env.comfort_index < 43.0f) {
        env_algo_update(&env, 48.0f, 32.0f);
    }
    if (env.comfort_index <= SHT20_CI_EXIT_UNCOMFORT) {
        assert(env.uncomfortable);
    }

    /* Full recovery back to normal clears uncomfortable flag */
    for (int i = 0; i < 30; i++) {
        env_algo_update(&env, 48.0f, 32.0f);
    }
    assert(env.comfort_index > 85.0f);
    assert(!env.uncomfortable);
    assert(fabsf(env.decay_mult - 1.0f) < 0.05f);

    /* Unavailable sensor does not trigger fake discomfort */
    env_algo_mark_unavailable(&env);
    assert(!env.available);
    assert(!env.uncomfortable);
    assert(fabsf(env.decay_mult - 1.0f) < 0.001f);

    printf("[PASS] test_env_algo\n");
}

static void test_pet_core_rules_and_hysteresis(void) {
    PetState pet;
    PetOutputCmd out;
    uint64_t t = 10000U;

    pet_core_init(&pet, t);
    assert(pet.level == 1U);
    assert(pet.mood == MOOD_HAPPY);

    /* S2 cycles 4-item circular menu Feed -> Play -> Rest -> Reset -> Feed and triggers slide */
    assert(pet.selected_menu == MENU_FEED);
    assert(pet.menu_scroll_px == 0);
    pet_core_on_key_s2(&pet, t, &out);
    assert(pet.selected_menu == MENU_PLAY);
    assert(pet.menu_scroll_px == MENU_ITEM_STRIDE_PX);
    assert(out.mute_now);
    /* Tick advances smooth slide offset down to 0 */
    for (int i = 0; i < 6; i++) {
        pet_core_tick(&pet, t + (uint64_t)(i + 1) * MAIN_LOOP_TICK_MS, &out);
    }
    assert(pet.menu_scroll_px == 0);

    pet_core_on_key_s2(&pet, t + 200U, &out);
    assert(pet.selected_menu == MENU_REST);
    pet_core_on_key_s2(&pet, t + 225U, &out);
    assert(pet.selected_menu == MENU_RESET);
    pet_core_on_key_s2(&pet, t + 250U, &out);
    assert(pet.selected_menu == MENU_FEED);

    /* S3 Feed action increases SAT/HAP/AFF, emits click beep, and respects 1 s cooldown */
    float sat_before = pet.satiety;
    float aff_before = pet.affinity;
    pet_core_on_key_s3(&pet, t + 300U, &out);
    assert(pet.satiety == sat_before + PET_FEED_SAT);
    assert(pet.affinity == aff_before + PET_FEED_AFF);
    assert(out.led1_mode == LED_PULSE_ACTION);
    assert(out.beep == BEEP_CLICK);

    float sat_after_first = pet.satiety;
    pet_core_on_key_s3(&pet, t + 700U, &out); /* within 1 s cooldown */
    assert(pet.satiety == sat_after_first);

    /* Hunger couples happiness decay (2x) and halves REST gain */
    pet.satiety = 20.0f;
    pet.happiness = 60.0f;
    pet.energy = 50.0f;
    pet_core_tick(&pet, t + 1000U, &out);
    assert(pet.is_hungry);
    assert(pet.mood == MOOD_HUNGRY);
    assert(out.beep == BEEP_ALERT);
    assert(out.led4_mode == LED_SOLID);

    /* Hysteresis: raising SAT to 30 stays hungry (exit threshold is 33) */
    pet.satiety = 30.0f;
    pet_core_tick(&pet, t + 1025U, &out);
    assert(pet.is_hungry);
    assert(pet.mood == MOOD_HUNGRY);

    /* Happiness decays at 2x when hungry vs normal */
    float h_hungry_start = pet.happiness;
    pet_core_tick(&pet, t + 61025U, &out); /* +1 minute */
    float drop_hungry = h_hungry_start - pet.happiness;

    PetState pet_norm;
    pet_core_init(&pet_norm, t);
    pet_norm.satiety = 80.0f;
    pet_norm.happiness = 60.0f;
    pet_norm.energy = 50.0f;
    pet_core_tick(&pet_norm, t + 1000U, &out);
    float h_norm_start = pet_norm.happiness;
    pet_core_tick(&pet_norm, t + 61000U, &out); /* +1 minute */
    float drop_norm = h_norm_start - pet_norm.happiness;
    assert(drop_hungry > drop_norm * 1.8f);

    /* Halved rest gain when hungry */
    pet.selected_menu = MENU_REST;
    pet.energy = 40.0f;
    pet_core_on_key_s3(&pet, t + 65000U, &out);
    assert(fabsf(pet.energy - 50.0f) < 0.1f); /* +10 instead of +20 */

    /* SLEEPY blocks Play and switches LED1 to slow sleep breathing */
    pet.satiety = 80.0f;
    pet.energy = 20.0f;
    pet.happiness = 70.0f;
    pet_core_tick(&pet, t + 66000U, &out);
    assert(pet.is_sleepy);
    assert(pet.mood == MOOD_SLEEPY);
    assert(out.led1_mode == LED_BREATHE_SLEEP);
    pet.selected_menu = MENU_PLAY;
    float e_before_play = pet.energy;
    pet_core_on_key_s3(&pet, t + 70000U, &out);
    assert(pet.energy == e_before_play);

    /* SICK triggers at low stats, emits BEEP_SICK, urgent LED4 breathing, never dies */
    pet.satiety = 0.0f;
    pet.energy = 0.0f;
    pet.happiness = 0.0f;
    pet_core_tick(&pet, t + 71000U, &out);
    assert(pet.is_sick);
    assert(pet.mood == MOOD_SICK);
    assert(out.beep == BEEP_SICK);
    assert(out.led1_mode == LED_OFF);
    assert(out.led4_mode == LED_BREATHE_URGENT);
    assert(pet.satiety >= 0.0f && pet.energy >= 0.0f && pet.happiness >= 0.0f);

    pet_core_tick(&pet, t + 71000U + SICK_REMINDER_MS + 100U, &out);
    assert(out.beep == BEEP_SICK);

    /* Pressing S2 mutes alert and postpones reminder */
    pet_core_on_key_s2(&pet, t + 71000U + SICK_REMINDER_MS + 200U, &out);
    assert(out.mute_now);
    assert(pet.muted_alert);
    pet_core_tick(&pet, t + 71000U + 2U * SICK_REMINDER_MS + 500U, &out);
    assert(out.beep == BEEP_NONE);

    /* SCARED overrides SICK priority temporarily */
    pet_core_on_motion(&pet, MOTION_SCARE, t + 130000U, &out);
    assert(pet.mood == MOOD_SCARED);
    assert(out.beep == BEEP_SCARED);
    pet_core_tick(&pet, t + 130000U + SCARED_DURATION_MS + 100U, &out);
    assert(pet.mood == MOOD_SICK);

    /* Faster leveling: 3 Play actions (+8 affinity each => 24) reach LV.2 (threshold 20) */
    pet_core_init(&pet, t);
    pet.selected_menu = MENU_PLAY;
    pet_core_on_key_s3(&pet, t + 2000U, &out); /* AFF=8  */
    assert(pet.level == 1U && out.beep == BEEP_CLICK);
    pet_core_on_key_s3(&pet, t + 4000U, &out); /* AFF=16 */
    assert(pet.level == 1U && out.beep == BEEP_CLICK);
    pet_core_on_key_s3(&pet, t + 6000U, &out); /* AFF=24 => LV.2! */
    assert(pet.level == 2U);
    assert(out.beep == BEEP_LEVELUP);
    assert(out.led1_mode == LED_PULSE_LEVELUP);

    pet.affinity = 45.0f;
    pet_core_tick(&pet, t + 6100U, &out);
    pet_core_on_motion(&pet, MOTION_PET, t + 15000U, &out); /* +6 => 51 => LV.3! */
    assert(pet.level == 3U);
    assert(out.beep == BEEP_LEVELUP);

    /* Two-step Reset confirmation: first S3 arms, S2 cancels; double S3 resets cleanly */
    pet.satiety = 10.0f;
    pet.energy = 10.0f;
    pet.happiness = 10.0f;
    pet.sht20_ok = true;
    pet.temp_c = 47.0f;
    pet_core_tick(&pet, t + 15100U, &out);
    assert(pet.is_sick);

    pet.selected_menu = MENU_RESET;
    pet_core_on_key_s3(&pet, t + 15200U, &out);
    assert(pet.reset_confirm_until_ms > t + 15200U);
    assert(out.beep == BEEP_CLICK);
    assert(pet.level == 3U); /* Not reset yet */

    pet_core_on_key_s2(&pet, t + 15300U, &out);
    assert(pet.reset_confirm_until_ms == 0U); /* Moving away cancels Reset */

    pet.selected_menu = MENU_RESET;
    pet_core_on_key_s3(&pet, t + 15400U, &out); /* Arm */
    pet_core_on_key_s3(&pet, t + 15500U, &out); /* Confirm immediately (bypasses cooldown) */
    assert(pet.level == 1U);
    assert(fabsf(pet.satiety - PET_INIT_SATIETY) < 0.01f);
    assert(fabsf(pet.happiness - PET_INIT_HAPPINESS) < 0.01f);
    assert(fabsf(pet.energy - PET_INIT_ENERGY) < 0.01f);
    assert(fabsf(pet.affinity - PET_INIT_AFFINITY) < 0.01f);
    assert(!pet.is_sick && !pet.is_sleepy && !pet.is_hungry && !pet.is_scared);
    assert(pet.selected_menu == MENU_FEED);
    assert(pet.force_save);
    assert(pet.sht20_ok && fabsf(pet.temp_c - 47.0f) < 0.01f);
    assert(out.beep == BEEP_RESET);

    /* Compare LV.3 decay vs LV.1 decay over 10 minutes */
    PetState lv1, lv3;
    pet_core_init(&lv1, t);
    pet_core_init(&lv3, t);
    lv3.affinity = 60.0f;
    pet_core_tick(&lv3, t + 100U, &out);
    assert(lv3.level == 3U);
    pet_core_tick(&lv1, t + 600000U, &out);
    pet_core_tick(&lv3, t + 600100U, &out);
    assert(lv3.satiety > lv1.satiety);

    /* Sensor fault degrades gracefully (no false UNCOMF) */
    EnvAlgoState env;
    env_algo_init(&env);
    for (int i = 0; i < 12; i++) {
        env_algo_update(&env, 62.0f, 85.0f);
    }
    pet_core_on_env(&pet, &env);
    assert(pet.sht20_ok && pet.is_uncomfort);
    env_algo_mark_unavailable(&env);
    pet_core_on_env(&pet, &env);
    assert(!pet.sht20_ok && !pet.is_uncomfort);

    printf("[PASS] test_pet_core_rules_and_hysteresis\n");
}

static void test_storage_roundtrip_and_corrupt(void) {
    const char *path = "/tmp/test_pocket_buddy_save.txt";
    unlink(path);

    PetState saved;
    pet_core_init(&saved, 5000U);
    saved.satiety = 42.5f;
    saved.happiness = 66.25f;
    saved.energy = 19.0f;
    saved.affinity = 55.5f;
    assert(pet_storage_save(&saved, path) == 0);

    PetState loaded;
    assert(pet_storage_load(&loaded, path, 9000U) == 0);
    assert(fabsf(loaded.satiety - 42.5f) < 0.05f);
    assert(fabsf(loaded.happiness - 66.25f) < 0.05f);
    assert(fabsf(loaded.energy - 19.0f) < 0.05f);
    assert(fabsf(loaded.affinity - 55.5f) < 0.05f);
    assert(loaded.level == 3U);
    assert(loaded.mood == MOOD_SLEEPY);

    /* Corrupt file falls back cleanly to defaults */
    FILE *fp = fopen(path, "w");
    assert(fp != NULL);
    fputs("satiety=999\nhappiness=abc\nenergy=-5\naffinity=10\n", fp);
    fclose(fp);
    assert(pet_storage_load(&loaded, path, 12000U) != 0);
    assert(fabsf(loaded.satiety - PET_INIT_SATIETY) < 0.01f);
    assert(fabsf(loaded.affinity - PET_INIT_AFFINITY) < 0.01f);

    /* Missing file falls back cleanly */
    unlink(path);
    assert(pet_storage_load(&loaded, path, 12000U) != 0);
    assert(fabsf(loaded.energy - PET_INIT_ENERGY) < 0.01f);

    printf("[PASS] test_storage_roundtrip_and_corrupt\n");
}

static bool canvas_has_ink(const OledCanvas *c) {
    for (uint8_t p = 0; p < OLED_PAGES; p++) {
        for (uint32_t x = 0; x < OLED_WIDTH; x++) {
            if (c->buf[p][x] != 0U) {
                return true;
            }
        }
    }
    return false;
}

static void test_oled_ui_render(void) {
    OledCanvas canvas;
    pet_ui_init(&canvas);

    PetState pet;
    PetOutputCmd out;
    pet_core_init(&pet, 1000U);
    pet.sht20_ok = true;
    pet.temp_c = 47.6f;
    pet.hum_rh = 32.0f;
    pet.comfort_index = 98.0f;

    /* Verify all 7 moods render non-empty frames and dirty_pages tracks changes */
    const PetMood moods[7] = {
        MOOD_NORMAL, MOOD_HAPPY, MOOD_HUNGRY, MOOD_SLEEPY,
        MOOD_UNCOMFORT, MOOD_SICK, MOOD_SCARED
    };
    for (int i = 0; i < 7; i++) {
        pet.mood = moods[i];
        pet.level = (uint8_t)((i % 3) + 1);
        canvas.dirty_pages = 0U;
        pet_ui_render(&canvas, &pet, (uint8_t)i);
        assert(canvas_has_ink(&canvas));
        assert(canvas.dirty_pages != 0U);
    }

    /* Preview 1: Centered on Feed (LV.3 HAPPY) */
    pet_core_init(&pet, 1000U);
    pet.sht20_ok = true;
    pet.temp_c = 18.0f;
    pet.hum_rh = 58.0f;
    pet.comfort_index = 100.0f;
    pet.affinity = 58.0f;
    pet.selected_menu = MENU_FEED;
    pet.menu_scroll_px = 0;
    pet_core_tick(&pet, 1100U, &out);
    pet_ui_render(&canvas, &pet, 0U);
    printf("\n--- OLED Preview 1: LV.3 HAPPY (Carousel centered on Feed) ---\n");
    pet_ui_dump_ascii(&canvas, stdout);

    /* Preview 2: Mid-slide animation toward Play (menu_scroll_px = 18) */
    pet.selected_menu = MENU_PLAY;
    pet.menu_scroll_px = 18;
    pet_ui_render(&canvas, &pet, 0U);
    printf("\n--- OLED Preview 2: Mid-slide (scroll_px=18 toward Play) ---\n");
    pet_ui_dump_ascii(&canvas, stdout);

    /* Preview 3: Centered on Reset with confirmation toast */
    pet.selected_menu = MENU_RESET;
    pet.menu_scroll_px = 0;
    snprintf(pet.toast, sizeof(pet.toast), "S3 again to RESET!");
    pet.toast_until_ms = 5000U;
    pet_ui_render(&canvas, &pet, 1U);
    printf("\n--- OLED Preview 3: Carousel centered on Reset (confirm toast) ---\n");
    pet_ui_dump_ascii(&canvas, stdout);

    printf("[PASS] test_oled_ui_render\n");
}

static void test_pwm_breathing_curves(void) {
    /* Peak at half-period, trough at 0 and full period */
    uint8_t sleep_min = pet_hal_calc_pwm_duty(LED_BREATHE_SLEEP, 0U);
    uint8_t sleep_mid = pet_hal_calc_pwm_duty(LED_BREATHE_SLEEP, LED_BREATHE_SLEEP_MS / 4U);
    uint8_t sleep_max = pet_hal_calc_pwm_duty(LED_BREATHE_SLEEP, LED_BREATHE_SLEEP_MS / 2U);
    assert(sleep_min <= 5U);
    assert(sleep_max >= 78U && sleep_max <= 80U);
    assert(sleep_mid > sleep_min && sleep_mid < sleep_max);

    uint8_t happy_max = pet_hal_calc_pwm_duty(LED_BREATHE_HAPPY, LED_BREATHE_HAPPY_MS / 2U);
    assert(happy_max == 100U);

    uint8_t urgent_min = pet_hal_calc_pwm_duty(LED_BREATHE_URGENT, 0U);
    uint8_t urgent_max = pet_hal_calc_pwm_duty(LED_BREATHE_URGENT, LED_BREATHE_URGENT_MS / 2U);
    assert(urgent_min == 0U && urgent_max == 100U);

    /* Action pulse overlay restores base breathing mode after 300 ms */
    PetHal hal;
    HalConfig cfg = {true, false, NULL, NULL};
    assert(pet_hal_init(&hal, &cfg) == 0);
    PetOutputCmd cmd = {BEEP_NONE, false, LED_BREATHE_SLEEP, LED_OFF};
    pet_hal_apply_output(&hal, &cmd, 1000U);
    assert(hal.led1.base_mode == LED_BREATHE_SLEEP);

    cmd.led1_mode = LED_PULSE_ACTION;
    pet_hal_apply_output(&hal, &cmd, 1000U);
    pet_hal_update_leds(&hal, 1050U);
    assert(hal.led1.mode == LED_PULSE_ACTION && hal.led1.duty_pct == 100U);

    pet_hal_update_leds(&hal, 1350U);
    assert(hal.led1.mode == LED_BREATHE_SLEEP);
    pet_hal_deinit(&hal);

    printf("[PASS] test_pwm_breathing_curves\n");
}

int main(void) {
    test_kalman1d_noise_reduction();
    test_adxl_algo();
    test_env_algo();
    test_pet_core_rules_and_hysteresis();
    test_pwm_breathing_curves();
    test_storage_roundtrip_and_corrupt();
    test_oled_ui_render();
    printf("ALL TESTS PASSED\n");
    return 0;
}
