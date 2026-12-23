#define _POSIX_C_SOURCE 200809L

#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "pet_config.h"
#include "pet_core.h"
#include "pet_hal.h"
#include "pet_ui.h"
#include "sensor_algo.h"

static volatile sig_atomic_t g_running = 1;

static void handle_signal(int sig) {
    (void)sig;
    g_running = 0;
}

static const char *beep_name(BuzzerPattern pat) {
    switch (pat) {
        case BEEP_CLICK:   return "CLICK";
        case BEEP_ALERT:   return "ALERT";
        case BEEP_SICK:    return "SICK";
        case BEEP_SCARED:  return "SCARED";
        case BEEP_LEVELUP: return "LEVELUP";
        case BEEP_RESET:   return "RESET";
        case BEEP_STARTUP: return "STARTUP";
        default:           return "OFF";
    }
}

static void print_usage(const char *prog) {
    printf("Usage: %s [options]\n"
           "  --sim            Run in terminal simulation mode (no board hardware)\n"
           "  --test-buzzer    Run passive buzzer frequency sweep (gpio492) and exit\n"
           "  --save <path>    Save file path (default: %s)\n"
           "  --i2c <dev>      Override I2C device (default: %s)\n"
           "  --spi <dev>      Override SPI device (default: %s)\n"
           "  --no-buzzer      Disable passive buzzer output\n"
           "  --help           Show this help message\n"
           "\n"
           "Simulation keys (--sim): 2=S2(Next) 3=S3(OK) p=Pet w=Shake k=Scare\n"
           "                         h=ToggleHumid e=ToggleSHTErr t=+5min q=Quit\n",
           prog, DEFAULT_SAVE_PATH, DEFAULT_I2C_DEV, DEFAULT_SPI_DEV);
}

static void print_sim_frame(const OledCanvas *canvas, const PetHal *hal, const PetState *pet) {
    printf("\n[SIM] Mood=%-6s LV.%u SAT=%.1f HAP=%.1f ENG=%.1f AFF=%.1f VIT=%.1f "
           "| LED1=%s LED4=%s BUZ=%s\n",
           pet_mood_name(pet->mood),
           (unsigned)pet->level,
           (double)pet->satiety,
           (double)pet->happiness,
           (double)pet->energy,
           (double)pet->affinity,
           (double)pet->vitality,
           hal->led1.physical_on ? "ON" : "off",
           hal->led4.physical_on ? "ON" : "off",
           beep_name(hal->sim_last_beep));
    pet_ui_dump_ascii(canvas, stdout);
    fflush(stdout);
}

int main(int argc, char **argv) {
    HalConfig cfg;
    cfg.sim_mode = false;
    cfg.buzzer_enabled = true;
    cfg.i2c_dev = NULL;
    cfg.spi_dev = NULL;

    bool test_buzzer = false;
    const char *save_path = DEFAULT_SAVE_PATH;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--sim") == 0) {
            cfg.sim_mode = true;
        } else if (strcmp(argv[i], "--test-buzzer") == 0) {
            test_buzzer = true;
        } else if (strcmp(argv[i], "--no-buzzer") == 0) {
            cfg.buzzer_enabled = false;
        } else if (strcmp(argv[i], "--save") == 0 && i + 1 < argc) {
            save_path = argv[++i];
        } else if (strcmp(argv[i], "--i2c") == 0 && i + 1 < argc) {
            cfg.i2c_dev = argv[++i];
        } else if (strcmp(argv[i], "--spi") == 0 && i + 1 < argc) {
            cfg.spi_dev = argv[++i];
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            print_usage(argv[0]);
            return 1;
        }
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    PetHal hal;
    if (pet_hal_init(&hal, &cfg) != 0) {
        fprintf(stderr, "[MAIN] HAL init failed\n");
        return 1;
    }

    if (test_buzzer) {
        pet_hal_test_buzzer(&hal);
        pet_hal_deinit(&hal);
        return 0;
    }

    uint64_t now_ms = pet_monotonic_ms();
    PetState pet;
    if (pet_storage_load(&pet, save_path, now_ms) == 0) {
        fprintf(stderr, "[MAIN] Loaded save from %s (LV.%u)\n", save_path, (unsigned)pet.level);
    } else {
        fprintf(stderr, "[MAIN] Starting fresh pet state (%s not loaded)\n", save_path);
    }

    AdxlAlgoState adxl_algo;
    adxl_algo_init(&adxl_algo);

    EnvAlgoState env_algo;
    env_algo_init(&env_algo);

    OledCanvas canvas;
    pet_ui_init(&canvas);

    uint64_t last_adxl_ms = 0U;
    uint64_t last_sht_ms = 0U;
    uint64_t last_oled_ms = 0U;
    uint64_t last_save_ms = now_ms;
    uint8_t  anim_frame = 0U;

    /* Initial screen draw and startup chime */
    pet_core_on_adxl_status(&pet, hal.adxl_ok);
    pet_ui_render(&canvas, &pet, anim_frame);
    (void)pet_hal_oled_flush(&hal, &canvas);
    pet.ui_dirty = false;
    pet_hal_trigger_beep(&hal, BEEP_STARTUP, now_ms);
    if (cfg.sim_mode) {
        printf("Atlas200 Pocket Buddy V2.1 (--sim mode)\n"
               "Keys: 2=S2(Next) 3=S3(OK) p=Pet w=Shake k=Scare h=Humid e=SHTErr t=+5m q=Quit\n");
        print_sim_frame(&canvas, &hal, &pet);
    }

    while (g_running) {
        now_ms = pet_monotonic_ms();
        PetOutputCmd out;
        bool sim_event = false;

        /* 1. Hardware keys or sim stdin commands */
        if (cfg.sim_mode) {
            SimInput sim;
            pet_hal_poll_sim_stdin(&hal, &sim);
            if (sim.s2_sim) {
                pet_core_on_key_s2(&pet, now_ms, &out);
                pet_hal_apply_output(&hal, &out, now_ms);
                sim_event = true;
            } else if (sim.s3_sim) {
                pet_core_on_key_s3(&pet, now_ms, &out);
                pet_hal_apply_output(&hal, &out, now_ms);
                sim_event = true;
            } else if (sim.sim_pet) {
                pet_core_on_motion(&pet, MOTION_PET, now_ms, &out);
                pet_hal_apply_output(&hal, &out, now_ms);
                sim_event = true;
            } else if (sim.sim_play) {
                pet_core_on_motion(&pet, MOTION_PLAY, now_ms, &out);
                pet_hal_apply_output(&hal, &out, now_ms);
                sim_event = true;
            } else if (sim.sim_scare) {
                pet_core_on_motion(&pet, MOTION_SCARE, now_ms, &out);
                pet_hal_apply_output(&hal, &out, now_ms);
                sim_event = true;
            } else if (sim.sim_toggle_humid) {
                hal.sim_humid_spike = !hal.sim_humid_spike;
                last_sht_ms = 0U; /* Trigger immediate SHT20 update */
                sim_event = true;
            } else if (sim.sim_toggle_sht_err) {
                hal.sim_sht_err = !hal.sim_sht_err;
                last_sht_ms = 0U;
                sim_event = true;
            } else if (sim.sim_fast_forward) {
                if (pet.last_tick_ms >= 300000ULL) {
                    pet.last_tick_ms -= 300000ULL;
                } else {
                    pet.last_tick_ms = 0U;
                }
                sim_event = true;
            } else if (sim.sim_quit) {
                g_running = 0;
                break;
            }
        } else {
            KeyEvent key;
            pet_hal_poll_keys(&hal, &key);
            if (key.s2_pressed) {
                pet_core_on_key_s2(&pet, now_ms, &out);
                pet_hal_apply_output(&hal, &out, now_ms);
            }
            if (key.s3_pressed) {
                pet_core_on_key_s3(&pet, now_ms, &out);
                pet_hal_apply_output(&hal, &out, now_ms);
            }
        }

        /* 2. ADXL345 motion polling (100 ms) */
        if (!cfg.sim_mode && (last_adxl_ms == 0U || now_ms - last_adxl_ms >= ADXL_POLL_MS)) {
            last_adxl_ms = now_ms;
            float ax = 0.0f;
            float ay = 0.0f;
            float mag_g = 1.0f;
            if (pet_hal_read_adxl(&hal, &ax, &ay, &mag_g)) {
                pet_core_on_adxl_status(&pet, true);
                MotionEvent ev = adxl_algo_update(&adxl_algo, ax, ay, mag_g, now_ms);
                if (ev != MOTION_NONE) {
                    pet_core_on_motion(&pet, ev, now_ms, &out);
                    pet_hal_apply_output(&hal, &out, now_ms);
                }
            } else {
                pet_core_on_adxl_status(&pet, false);
            }
        }

        /* 3. SHT20 non-blocking 3-phase measurement (2 s cycle) */
        bool start_sht = (last_sht_ms == 0U || now_ms - last_sht_ms >= SHT20_POLL_MS);
        bool sht_ready = false;
        bool sht_ok = false;
        float temp_c = 0.0f;
        float hum_rh = 0.0f;
        pet_hal_sht20_step(&hal, now_ms, start_sht, &sht_ready, &temp_c, &hum_rh, &sht_ok);
        if (start_sht) {
            last_sht_ms = now_ms;
        }
        if (sht_ready) {
            env_algo_update(&env_algo, temp_c, hum_rh);
            pet_core_on_env(&pet, &env_algo);
        } else if (!sht_ok) {
            env_algo_mark_unavailable(&env_algo);
            pet_core_on_env(&pet, &env_algo);
        }

        /* 4. Pet state machine tick + LED updates */
        pet_core_tick(&pet, now_ms, &out);
        pet_hal_apply_output(&hal, &out, now_ms);
        pet_hal_update_leds(&hal, now_ms);

        /* 5. OLED refresh (250 ms or immediate on UI change) */
        bool oled_due = (now_ms - last_oled_ms >= OLED_REFRESH_MS);
        if (pet.ui_dirty || oled_due) {
            if (oled_due) {
                anim_frame++;
                last_oled_ms = now_ms;
            }
            pet_ui_render(&canvas, &pet, anim_frame);
            if (!cfg.sim_mode && canvas.dirty_pages != 0U) {
                (void)pet_hal_oled_flush(&hal, &canvas);
            } else if (cfg.sim_mode && sim_event) {
                print_sim_frame(&canvas, &hal, &pet);
            }
            pet.ui_dirty = false;
        }

        /* 6. Immediate save on reset or periodic autosave when dirty */
        if (pet.force_save || (pet.dirty && now_ms - last_save_ms >= AUTOSAVE_MS)) {
            if (pet_storage_save(&pet, save_path) == 0) {
                pet.dirty = false;
                pet.force_save = false;
            }
            last_save_ms = now_ms;
        }

        pet_sleep_ms(MAIN_LOOP_TICK_MS);
    }

    if (pet_storage_save(&pet, save_path) == 0) {
        fprintf(stderr, "[MAIN] Saved state to %s\n", save_path);
    } else {
        fprintf(stderr, "[MAIN] Warning: failed to save state to %s\n", save_path);
    }

    pet_hal_deinit(&hal);
    return 0;
}
