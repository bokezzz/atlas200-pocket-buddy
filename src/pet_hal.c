#define _POSIX_C_SOURCE 200809L

#include "pet_hal.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <linux/spi/spidev.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "pet_config.h"

/* ADXL345 registers */
#define ADXL_REG_DEVID       0x00
#define ADXL_REG_BW_RATE     0x2C
#define ADXL_REG_POWER_CTL   0x2D
#define ADXL_REG_DATA_FORMAT 0x31
#define ADXL_REG_DATAX0      0x32
#define ADXL_RAD_TO_DEG      57.2957795f

/* SHT20 commands (no-hold master) */
#define SHT20_CMD_TRIG_T     0xF3
#define SHT20_CMD_TRIG_RH    0xF5

uint64_t pet_monotonic_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0U;
    }
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
}

void pet_sleep_ms(uint32_t ms) {
    struct timespec req;
    req.tv_sec = (time_t)(ms / 1000U);
    req.tv_nsec = (long)(ms % 1000U) * 1000000L;
    while (nanosleep(&req, &req) == -1 && errno == EINTR) {
    }
}

static uint64_t monotonic_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0U;
    }
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static int write_str_file(const char *path, const char *val) {
    int fd = open(path, O_WRONLY);
    if (fd < 0) {
        return -1;
    }
    size_t len = strlen(val);
    ssize_t n = write(fd, val, len);
    int saved_err = errno;
    close(fd);
    errno = saved_err;
    return (n == (ssize_t)len) ? 0 : -1;
}

static int gpio_export_and_open(int gpio_num, bool output, int initial_val) {
    char dir_path[64];
    char node_path[80];
    snprintf(dir_path, sizeof(dir_path), "/sys/class/gpio/gpio%d", gpio_num);

    if (access(dir_path, F_OK) != 0) {
        char num_str[16];
        snprintf(num_str, sizeof(num_str), "%d", gpio_num);
        if (write_str_file("/sys/class/gpio/export", num_str) != 0 &&
            access(dir_path, F_OK) != 0) {
            fprintf(stderr, "[HAL] gpio%d export failed: %s\n", gpio_num, strerror(errno));
            return -1;
        }
        pet_sleep_ms(20U);
    }

    snprintf(node_path, sizeof(node_path), "%s/direction", dir_path);
    if (write_str_file(node_path, output ? "out" : "in") != 0) {
        fprintf(stderr, "[HAL] gpio%d direction failed: %s\n", gpio_num, strerror(errno));
        return -1;
    }

    snprintf(node_path, sizeof(node_path), "%s/value", dir_path);
    int fd = open(node_path, output ? O_RDWR : O_RDONLY);
    if (fd < 0) {
        fprintf(stderr, "[HAL] gpio%d open value failed: %s\n", gpio_num, strerror(errno));
        return -1;
    }

    if (output) {
        char bit = initial_val ? '1' : '0';
        (void)pwrite(fd, &bit, 1, 0);
    }

    return fd;
}

static void gpio_set_value(int fd, bool high) {
    if (fd < 0) {
        return;
    }
    char bit = high ? '1' : '0';
    (void)pwrite(fd, &bit, 1, 0);
}

static bool gpio_read_low(int fd) {
    if (fd < 0) {
        return false;
    }
    char ch = '1';
    ssize_t n = pread(fd, &ch, 1, 0);
    if (n <= 0) {
        return false;
    }
    return ch == '0';
}

/* ---- Software PWM breathing LED worker (100 Hz carrier) ---- */

static void sleep_us(uint32_t us) {
    if (us == 0U) {
        return;
    }
    struct timespec req;
    req.tv_sec = (time_t)(us / 1000000U);
    req.tv_nsec = (long)(us % 1000000U) * 1000L;
    while (nanosleep(&req, &req) == -1 && errno == EINTR) {
    }
}

static void *led_pwm_worker(void *arg) {
    PetHal *hal = (PetHal *)arg;
    const uint32_t period = LED_PWM_PERIOD_US; /* 10000 us = 100 Hz */

    while (!atomic_load(&hal->pwm_shutdown)) {
        int d1 = atomic_load(&hal->led1.pwm_duty);
        int d4 = atomic_load(&hal->led4.pwm_duty);
        if (d1 < 0) d1 = 0;
        if (d1 > 100) d1 = 100;
        if (d4 < 0) d4 = 0;
        if (d4 > 100) d4 = 100;

        uint32_t on1 = (hal->led1.fd >= 0) ? ((uint32_t)d1 * period / 100U) : 0U;
        uint32_t on4 = (hal->led4.fd >= 0) ? ((uint32_t)d4 * period / 100U) : 0U;

        if (hal->led1.fd >= 0) {
            gpio_set_value(hal->led1.fd, on1 > 0U);
        }
        if (hal->led4.fd >= 0) {
            gpio_set_value(hal->led4.fd, on4 > 0U);
        }

        /* Fast path when both LEDs are fully OFF or fully ON */
        if ((on1 == 0U || on1 >= period) && (on4 == 0U || on4 >= period)) {
            sleep_us(period);
            continue;
        }

        uint32_t elapsed = 0U;
        if (on1 > 0U && on1 < period && on4 > 0U && on4 < period) {
            if (on1 <= on4) {
                sleep_us(on1);
                gpio_set_value(hal->led1.fd, false);
                elapsed = on1;
                if (on4 > elapsed) {
                    sleep_us(on4 - elapsed);
                    elapsed = on4;
                }
                gpio_set_value(hal->led4.fd, false);
            } else {
                sleep_us(on4);
                gpio_set_value(hal->led4.fd, false);
                elapsed = on4;
                if (on1 > elapsed) {
                    sleep_us(on1 - elapsed);
                    elapsed = on1;
                }
                gpio_set_value(hal->led1.fd, false);
            }
        } else if (on1 > 0U && on1 < period) {
            sleep_us(on1);
            gpio_set_value(hal->led1.fd, false);
            elapsed = on1;
        } else if (on4 > 0U && on4 < period) {
            sleep_us(on4);
            gpio_set_value(hal->led4.fd, false);
            elapsed = on4;
        }

        if (period > elapsed) {
            sleep_us(period - elapsed);
        }
    }

    gpio_set_value(hal->led1.fd, false);
    gpio_set_value(hal->led4.fd, false);
    return NULL;
}

/* ---- Passive Buzzer background tone worker ---- */

static void buzzer_play_tone(BuzzerState *buz, uint32_t freq_hz, uint32_t dur_ms) {
    if (buz->fd < 0 || freq_hz == 0U || dur_ms == 0U) {
        return;
    }

    uint64_t half_ns = 500000000ULL / (uint64_t)freq_hz;
    uint64_t now_ns = monotonic_ns();
    uint64_t end_ns = now_ns + (uint64_t)dur_ms * 1000000ULL;
    uint64_t next_edge_ns = now_ns + half_ns;
    bool high = false;

    while (now_ns < end_ns && !atomic_load(&buz->cancel_flag)) {
        high = !high;
        char bit = high ? '1' : '0';
        (void)lseek(buz->fd, 0, SEEK_SET);
        (void)write(buz->fd, &bit, 1);

        do {
            now_ns = monotonic_ns();
            if (atomic_load(&buz->cancel_flag)) {
                break;
            }
        } while (now_ns < next_edge_ns);

        if (now_ns >= next_edge_ns + half_ns) {
            next_edge_ns = now_ns + half_ns;
        } else {
            next_edge_ns += half_ns;
        }
    }
    /* Passive buzzer coil must always rest LOW */
    gpio_set_value(buz->fd, false);
}

static void buzzer_gap_ms(BuzzerState *buz, uint32_t gap_ms) {
    uint64_t end_ms = pet_monotonic_ms() + gap_ms;
    while (pet_monotonic_ms() < end_ms && !atomic_load(&buz->cancel_flag)) {
        pet_sleep_ms(5U);
    }
}

static void *buzzer_worker(void *arg) {
    BuzzerState *buz = (BuzzerState *)arg;

    for (;;) {
        pthread_mutex_lock(&buz->lock);
        while (!buz->has_pending && !buz->shutdown) {
            pthread_cond_wait(&buz->cond, &buz->lock);
        }
        if (buz->shutdown) {
            pthread_mutex_unlock(&buz->lock);
            break;
        }
        BuzzerPattern pat = buz->pending;
        buz->has_pending = false;
        atomic_store(&buz->cancel_flag, 0);
        pthread_mutex_unlock(&buz->lock);

        switch (pat) {
            case BEEP_STARTUP:
                buzzer_play_tone(buz, BUZZER_SICK_HZ, 100U);
                if (!atomic_load(&buz->cancel_flag)) {
                    buzzer_gap_ms(buz, 40U);
                }
                if (!atomic_load(&buz->cancel_flag)) {
                    buzzer_play_tone(buz, BUZZER_LVL_N3_HZ, 140U);
                }
                break;
            case BEEP_CLICK:
                buzzer_play_tone(buz, BUZZER_CLICK_HZ, 45U);
                break;
            case BEEP_ALERT:
                buzzer_play_tone(buz, BUZZER_ALERT_HZ, 200U);
                break;
            case BEEP_SICK:
                for (int i = 0; i < 3 && !atomic_load(&buz->cancel_flag); i++) {
                    buzzer_play_tone(buz, BUZZER_SICK_HZ, 180U);
                    if (i < 2) {
                        buzzer_gap_ms(buz, 80U);
                    }
                }
                break;
            case BEEP_SCARED:
                buzzer_play_tone(buz, BUZZER_SCARE_HZ, 120U);
                if (!atomic_load(&buz->cancel_flag)) {
                    buzzer_gap_ms(buz, 60U);
                }
                if (!atomic_load(&buz->cancel_flag)) {
                    buzzer_play_tone(buz, BUZZER_SCARE_HZ, 120U);
                }
                break;
            case BEEP_LEVELUP:
                buzzer_play_tone(buz, BUZZER_LVL_N1_HZ, 130U);
                if (!atomic_load(&buz->cancel_flag)) {
                    buzzer_gap_ms(buz, 35U);
                }
                if (!atomic_load(&buz->cancel_flag)) {
                    buzzer_play_tone(buz, BUZZER_LVL_N2_HZ, 130U);
                }
                if (!atomic_load(&buz->cancel_flag)) {
                    buzzer_gap_ms(buz, 35U);
                }
                if (!atomic_load(&buz->cancel_flag)) {
                    buzzer_play_tone(buz, BUZZER_LVL_N3_HZ, 240U);
                }
                break;
            case BEEP_RESET:
                buzzer_play_tone(buz, 2800U, 110U);
                if (!atomic_load(&buz->cancel_flag)) {
                    buzzer_gap_ms(buz, 40U);
                }
                if (!atomic_load(&buz->cancel_flag)) {
                    buzzer_play_tone(buz, BUZZER_RESET_HZ, 160U);
                }
                break;
            case BEEP_NONE:
            default:
                break;
        }

        gpio_set_value(buz->fd, false);
    }

    gpio_set_value(buz->fd, false);
    return NULL;
}

static void buzzer_trigger(PetHal *hal, BuzzerPattern pat, uint64_t now_ms) {
    if (pat == BEEP_NONE) {
        return;
    }
    if (hal->sim_mode) {
        if (hal->buzzer.enabled) {
            hal->sim_last_beep = pat;
            hal->sim_beep_until_ms = now_ms + 1200U;
        }
        return;
    }
    BuzzerState *buz = &hal->buzzer;
    if (!buz->enabled || !buz->available || !buz->thread_started) {
        return;
    }
    pthread_mutex_lock(&buz->lock);
    atomic_store(&buz->cancel_flag, 1);
    buz->pending = pat;
    buz->has_pending = true;
    pthread_cond_signal(&buz->cond);
    pthread_mutex_unlock(&buz->lock);
}

static void buzzer_mute(PetHal *hal) {
    if (hal->sim_mode) {
        hal->sim_last_beep = BEEP_NONE;
        hal->sim_beep_until_ms = 0U;
        return;
    }
    BuzzerState *buz = &hal->buzzer;
    if (!buz->available || !buz->thread_started) {
        return;
    }
    pthread_mutex_lock(&buz->lock);
    atomic_store(&buz->cancel_flag, 1);
    buz->has_pending = false;
    pthread_mutex_unlock(&buz->lock);
    gpio_set_value(buz->fd, false);
}

void pet_hal_trigger_beep(PetHal *hal, BuzzerPattern pat, uint64_t now_ms) {
    if (hal == NULL) {
        return;
    }
    buzzer_trigger(hal, pat, now_ms);
}

void pet_hal_test_buzzer(PetHal *hal) {
    static const uint32_t freqs[] = {1500U, 2000U, 2400U, 2700U, 3200U, 4000U};
    if (hal == NULL) {
        return;
    }
    if (hal->sim_mode) {
        for (size_t i = 0; i < sizeof(freqs) / sizeof(freqs[0]); i++) {
            printf("[BUZZER TEST] (sim) %u Hz for 350 ms\n", freqs[i]);
        }
        return;
    }
    if (hal->buzzer.fd < 0) {
        fprintf(stderr, "[BUZZER TEST] gpio%d unavailable (run as root and check J3 DIP switch ON)\n",
                GPIO_BUZZER);
        return;
    }
    atomic_store(&hal->buzzer.cancel_flag, 0);
    for (size_t i = 0; i < sizeof(freqs) / sizeof(freqs[0]); i++) {
        printf("[BUZZER TEST] %u Hz (gpio%d, 350 ms)...\n", freqs[i], GPIO_BUZZER);
        fflush(stdout);
        buzzer_play_tone(&hal->buzzer, freqs[i], 350U);
        pet_sleep_ms(150U);
    }
    gpio_set_value(hal->buzzer.fd, false);
    printf("[BUZZER TEST] Done.\n");
}

/* ---- I2C helpers (OLED SSD1306 + SHT20) ---- */

static int i2c_write_bytes(int fd, uint8_t addr, const uint8_t *buf, uint16_t len) {
    if (fd < 0 || buf == NULL || len == 0U) {
        return -1;
    }
    struct i2c_msg msg;
    memset(&msg, 0, sizeof(msg));
    msg.addr = addr;
    msg.flags = 0U;
    msg.len = len;
    msg.buf = (uint8_t *)buf;

    struct i2c_rdwr_ioctl_data packets;
    packets.msgs = &msg;
    packets.nmsgs = 1U;
    return (ioctl(fd, I2C_RDWR, &packets) < 0) ? -1 : 0;
}

static int i2c_read_bytes(int fd, uint8_t addr, uint8_t *buf, uint16_t len) {
    if (fd < 0 || buf == NULL || len == 0U) {
        return -1;
    }
    struct i2c_msg msg;
    memset(&msg, 0, sizeof(msg));
    msg.addr = addr;
    msg.flags = I2C_M_RD;
    msg.len = len;
    msg.buf = buf;

    struct i2c_rdwr_ioctl_data packets;
    packets.msgs = &msg;
    packets.nmsgs = 1U;
    return (ioctl(fd, I2C_RDWR, &packets) < 0) ? -1 : 0;
}

static int oled_write_cmds(int i2c_fd, const uint8_t *cmds, size_t count) {
    if (count > 31U) {
        return -1;
    }
    uint8_t pkt[32];
    pkt[0] = 0x00; /* Co=0, D/C#=0 (command stream) */
    memcpy(&pkt[1], cmds, count);
    return i2c_write_bytes(i2c_fd, OLED_I2C_ADDR, pkt, (uint16_t)(count + 1U));
}

static bool oled_init_device(int i2c_fd) {
    static const uint8_t init_seq[] = {
        0xAE,       /* Display OFF */
        0xD5, 0x80, /* Set display clock divide ratio */
        0xA8, 0x3F, /* Set multiplex ratio (64) */
        0xD3, 0x00, /* Set display offset */
        0x40,       /* Set start line = 0 */
        0x8D, 0x14, /* Enable charge pump */
        0x20, 0x02, /* Page addressing mode */
        0xA1,       /* Segment remap */
        0xC8,       /* COM scan direction remapped */
        0xDA, 0x12, /* COM pins hardware config */
        0x81, 0xCF, /* Contrast */
        0xD9, 0xF1, /* Pre-charge period */
        0xDB, 0x40, /* VCOMH deselect level */
        0xA4,       /* Output follows RAM content */
        0xA6,       /* Normal display (not inverted) */
        0xAF        /* Display ON */
    };
    return oled_write_cmds(i2c_fd, init_seq, sizeof(init_seq)) == 0;
}

static bool sht20_check_crc(uint8_t msb, uint8_t lsb, uint8_t checksum) {
    uint8_t crc = 0x00;
    uint8_t data[2] = {msb, lsb};
    for (int i = 0; i < 2; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            if ((crc & 0x80U) != 0U) {
                crc = (uint8_t)((crc << 1) ^ 0x31U);
            } else {
                crc = (uint8_t)(crc << 1);
            }
        }
    }
    return crc == checksum;
}

/* ---- SPI helpers (ADXL345) ---- */

static int spi_transfer(int fd, const uint8_t *tx, uint8_t *rx, uint32_t len) {
    struct spi_ioc_transfer tr;
    memset(&tr, 0, sizeof(tr));
    tr.tx_buf = (unsigned long)(uintptr_t)tx;
    tr.rx_buf = (unsigned long)(uintptr_t)rx;
    tr.len = len;
    tr.speed_hz = 1000000U;
    tr.bits_per_word = 8U;
    return (ioctl(fd, SPI_IOC_MESSAGE(1), &tr) < 0) ? -1 : 0;
}

static int adxl_write_reg(int fd, uint8_t reg, uint8_t val) {
    uint8_t tx[2] = {(uint8_t)(reg & 0x3FU), val};
    uint8_t rx[2] = {0, 0};
    return spi_transfer(fd, tx, rx, 2U);
}

static int adxl_read_reg(int fd, uint8_t reg, uint8_t *val) {
    uint8_t tx[2] = {(uint8_t)(0x80U | (reg & 0x3FU)), 0xFFU};
    uint8_t rx[2] = {0, 0};
    if (spi_transfer(fd, tx, rx, 2U) != 0) {
        return -1;
    }
    *val = rx[1];
    return 0;
}

static int open_and_init_adxl(const char *spi_path) {
    int fd = open(spi_path, O_RDWR);
    if (fd < 0) {
        return -1;
    }

    uint8_t mode = SPI_MODE_3;
    uint8_t bits = 8U;
    uint32_t speed = 1000000U;
    if (ioctl(fd, SPI_IOC_WR_MODE, &mode) < 0 ||
        ioctl(fd, SPI_IOC_WR_BITS_PER_WORD, &bits) < 0 ||
        ioctl(fd, SPI_IOC_WR_MAX_SPEED_HZ, &speed) < 0) {
        close(fd);
        return -1;
    }

    uint8_t devid = 0;
    if (adxl_read_reg(fd, ADXL_REG_DEVID, &devid) != 0 || devid != ADXL345_DEVID) {
        close(fd);
        return -1;
    }

    if (adxl_write_reg(fd, ADXL_REG_DATA_FORMAT, 0x0BU) != 0 || /* +/-16g full-res */
        adxl_write_reg(fd, ADXL_REG_BW_RATE, 0x0AU) != 0 ||     /* 100 Hz */
        adxl_write_reg(fd, ADXL_REG_POWER_CTL, 0x08U) != 0) {   /* Measure mode */
        close(fd);
        return -1;
    }

    return fd;
}

/* ---- Public HAL lifecycle ---- */

int pet_hal_init(PetHal *hal, const HalConfig *cfg) {
    if (hal == NULL || cfg == NULL) {
        return -1;
    }
    memset(hal, 0, sizeof(*hal));

    hal->sim_mode = cfg->sim_mode;
    hal->key_s2.fd = -1;
    hal->key_s3.fd = -1;
    hal->led1.fd = -1;
    hal->led1.gpio_num = GPIO_LED1;
    hal->led4.fd = -1;
    hal->led4.gpio_num = GPIO_LED4;
    hal->buzzer.fd = -1;
    hal->buzzer.enabled = cfg->buzzer_enabled;
    hal->i2c_fd = -1;
    hal->spi_fd = -1;

    if (cfg->sim_mode) {
        hal->oled_ok = true;
        hal->sht20_ok = true;
        hal->adxl_ok = true;
        hal->buzzer.available = cfg->buzzer_enabled;
        return 0;
    }

    /* GPIO inputs/outputs (degrade individually if unavailable) */
    hal->key_s2.fd = gpio_export_and_open(GPIO_KEY_S2, false, 0);
    hal->key_s3.fd = gpio_export_and_open(GPIO_KEY_S3, false, 0);
    hal->led1.fd = gpio_export_and_open(GPIO_LED1, true, 0);
    hal->led4.fd = gpio_export_and_open(GPIO_LED4, true, 0);
    atomic_init(&hal->led1.pwm_duty, 0);
    atomic_init(&hal->led4.pwm_duty, 0);
    atomic_init(&hal->pwm_shutdown, 0);
    if (hal->led1.fd >= 0 || hal->led4.fd >= 0) {
        if (pthread_create(&hal->pwm_thread, NULL, led_pwm_worker, hal) == 0) {
            hal->pwm_thread_started = true;
        }
    }
    fprintf(stderr, "[HAL] GPIO S2(%d)=%s S3(%d)=%s LED1(%d)=%s LED4(%d)=%s PWM=%s\n",
            GPIO_KEY_S2, hal->key_s2.fd >= 0 ? "OK" : "ERR",
            GPIO_KEY_S3, hal->key_s3.fd >= 0 ? "OK" : "ERR",
            GPIO_LED1, hal->led1.fd >= 0 ? "OK" : "ERR",
            GPIO_LED4, hal->led4.fd >= 0 ? "OK" : "ERR",
            hal->pwm_thread_started ? "100Hz" : "OFF");

    atomic_init(&hal->buzzer.cancel_flag, 0);
    if (cfg->buzzer_enabled) {
        hal->buzzer.fd = gpio_export_and_open(GPIO_BUZZER, true, 0);
        if (hal->buzzer.fd >= 0) {
            gpio_set_value(hal->buzzer.fd, false);
            pthread_mutex_init(&hal->buzzer.lock, NULL);
            pthread_cond_init(&hal->buzzer.cond, NULL);
            if (pthread_create(&hal->buzzer.thread, NULL, buzzer_worker, &hal->buzzer) == 0) {
                hal->buzzer.thread_started = true;
                hal->buzzer.available = true;
            } else {
                pthread_cond_destroy(&hal->buzzer.cond);
                pthread_mutex_destroy(&hal->buzzer.lock);
                close(hal->buzzer.fd);
                hal->buzzer.fd = -1;
            }
        }
        fprintf(stderr, "[HAL] BUZZER(%d)=%s\n",
                GPIO_BUZZER, hal->buzzer.available ? "OK" : "ERR");
    } else {
        fprintf(stderr, "[HAL] BUZZER(%d)=DISABLED\n", GPIO_BUZZER);
    }

    /* I2C2 bus (with fallback to /dev/i2c-1) */
    const char *i2c_candidates[2] = {
        (cfg->i2c_dev != NULL) ? cfg->i2c_dev : DEFAULT_I2C_DEV,
        FALLBACK_I2C_DEV
    };
    int i2c_tries = (cfg->i2c_dev != NULL) ? 1 : 2;
    for (int i = 0; i < i2c_tries; i++) {
        int fd = open(i2c_candidates[i], O_RDWR);
        if (fd >= 0) {
            hal->i2c_fd = fd;
            (void)ioctl(hal->i2c_fd, I2C_RETRIES, 3);
            (void)ioctl(hal->i2c_fd, I2C_TIMEOUT, 2);
            fprintf(stderr, "[HAL] opened I2C %s\n", i2c_candidates[i]);
            break;
        }
    }

    if (hal->i2c_fd >= 0) {
        hal->oled_ok = oled_init_device(hal->i2c_fd);
        fprintf(stderr, "[HAL] OLED 0x%02X: %s\n",
                OLED_I2C_ADDR, hal->oled_ok ? "OK" : "UNAVAILABLE");
        hal->sht20_ok = true; /* Verified dynamically on first measurement */
    } else {
        fprintf(stderr, "[HAL] I2C unavailable (OLED & SHT20 disabled)\n");
    }

    /* SPI bus for ADXL345 (with fallback to /dev/spidev1.1) */
    const char *spi_candidates[2] = {
        (cfg->spi_dev != NULL) ? cfg->spi_dev : DEFAULT_SPI_DEV,
        FALLBACK_SPI_DEV
    };
    int spi_tries = (cfg->spi_dev != NULL) ? 1 : 2;
    for (int i = 0; i < spi_tries; i++) {
        int fd = open_and_init_adxl(spi_candidates[i]);
        if (fd >= 0) {
            hal->spi_fd = fd;
            hal->adxl_ok = true;
            fprintf(stderr, "[HAL] ADXL345 on %s: OK\n", spi_candidates[i]);
            break;
        }
    }
    if (!hal->adxl_ok) {
        fprintf(stderr, "[HAL] ADXL345 unavailable (motion disabled)\n");
    }

    return 0;
}

void pet_hal_deinit(PetHal *hal) {
    if (hal == NULL) {
        return;
    }

    if (!hal->sim_mode) {
        /* Stop PWM worker before closing LED fds */
        if (hal->pwm_thread_started) {
            atomic_store(&hal->pwm_shutdown, 1);
            pthread_join(hal->pwm_thread, NULL);
            hal->pwm_thread_started = false;
        }

        /* Stop buzzer worker and force GPIO LOW */
        if (hal->buzzer.thread_started) {
            pthread_mutex_lock(&hal->buzzer.lock);
            atomic_store(&hal->buzzer.cancel_flag, 1);
            hal->buzzer.shutdown = true;
            pthread_cond_signal(&hal->buzzer.cond);
            pthread_mutex_unlock(&hal->buzzer.lock);
            pthread_join(hal->buzzer.thread, NULL);
            pthread_cond_destroy(&hal->buzzer.cond);
            pthread_mutex_destroy(&hal->buzzer.lock);
            hal->buzzer.thread_started = false;
        }
        if (hal->buzzer.fd >= 0) {
            gpio_set_value(hal->buzzer.fd, false);
            close(hal->buzzer.fd);
            hal->buzzer.fd = -1;
        }

        if (hal->led1.fd >= 0) {
            gpio_set_value(hal->led1.fd, false);
            close(hal->led1.fd);
            hal->led1.fd = -1;
        }
        if (hal->led4.fd >= 0) {
            gpio_set_value(hal->led4.fd, false);
            close(hal->led4.fd);
            hal->led4.fd = -1;
        }
        if (hal->key_s2.fd >= 0) {
            close(hal->key_s2.fd);
            hal->key_s2.fd = -1;
        }
        if (hal->key_s3.fd >= 0) {
            close(hal->key_s3.fd);
            hal->key_s3.fd = -1;
        }
        if (hal->i2c_fd >= 0) {
            close(hal->i2c_fd);
            hal->i2c_fd = -1;
        }
        if (hal->spi_fd >= 0) {
            close(hal->spi_fd);
            hal->spi_fd = -1;
        }
    }
}

static bool poll_debounced_key(DebouncedKey *key) {
    if (key->fd < 0) {
        return false;
    }
    bool low = gpio_read_low(key->fd);
    key->raw_low = low;
    if (low) {
        if (key->low_streak < 1000U) {
            key->low_streak++;
        }
        if (key->low_streak >= KEY_DEBOUNCE_SAMPLES && !key->latched_down) {
            key->latched_down = true;
            return true; /* Falling edge single trigger */
        }
    } else {
        key->low_streak = 0U;
        key->latched_down = false;
    }
    return false;
}

void pet_hal_poll_keys(PetHal *hal, KeyEvent *ev) {
    if (ev == NULL) {
        return;
    }
    ev->s2_pressed = false;
    ev->s3_pressed = false;
    if (hal == NULL || hal->sim_mode) {
        return;
    }
    ev->s2_pressed = poll_debounced_key(&hal->key_s2);
    ev->s3_pressed = poll_debounced_key(&hal->key_s3);
}

void pet_hal_poll_sim_stdin(PetHal *hal, SimInput *in) {
    if (in == NULL) {
        return;
    }
    memset(in, 0, sizeof(*in));
    if (hal == NULL || !hal->sim_mode) {
        return;
    }

    struct pollfd pfd;
    pfd.fd = STDIN_FILENO;
    pfd.events = POLLIN;
    pfd.revents = 0;

    while (poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN) != 0) {
        char ch = '\0';
        ssize_t n = read(STDIN_FILENO, &ch, 1);
        if (n <= 0) {
            break;
        }
        switch (ch) {
            case '2': in->s2_sim = true; return;
            case '3': in->s3_sim = true; return;
            case 'p': case 'P': in->sim_pet = true; return;
            case 'w': case 'W': in->sim_play = true; return;
            case 'k': case 'K': in->sim_scare = true; return;
            case 'h': case 'H': in->sim_toggle_humid = true; return;
            case 'e': case 'E': in->sim_toggle_sht_err = true; return;
            case 't': case 'T': in->sim_fast_forward = true; return;
            case 'q': case 'Q': in->sim_quit = true; return;
            default:
                /* Ignore whitespace/newlines and keep scanning */
                break;
        }
    }
}

static uint8_t breathe_curve_duty(uint64_t now_ms,
                                  uint32_t period_ms,
                                  uint8_t min_duty,
                                  uint8_t max_duty) {
    if (period_ms == 0U || max_duty <= min_duty) {
        return min_duty;
    }
    const float two_pi = 6.2831853f;
    float phase = (float)(now_ms % period_ms) / (float)period_ms;
    float wave = 0.5f * (1.0f - cosf(two_pi * phase)); /* smooth 0 -> 1 -> 0 */
    float gamma = wave * wave;                         /* quadratic gamma for human eye */
    int val = (int)((float)min_duty + gamma * (float)(max_duty - min_duty) + 0.5f);
    if (val < 0) val = 0;
    if (val > 100) val = 100;
    return (uint8_t)val;
}

uint8_t pet_hal_calc_pwm_duty(LedMode mode, uint64_t now_ms) {
    switch (mode) {
        case LED_SOLID:
            return 100U;
        case LED_BLINK_SLOW:
            return ((now_ms / 500U) % 2U == 0U) ? 100U : 0U;
        case LED_BLINK_FAST:
            return ((now_ms / 150U) % 2U == 0U) ? 100U : 0U;
        case LED_BREATHE_SLEEP:
            return breathe_curve_duty(now_ms, LED_BREATHE_SLEEP_MS, 3U, 80U);
        case LED_BREATHE_CALM:
            return breathe_curve_duty(now_ms, LED_BREATHE_CALM_MS, 5U, 65U);
        case LED_BREATHE_HAPPY:
            return breathe_curve_duty(now_ms, LED_BREATHE_HAPPY_MS, 8U, 100U);
        case LED_BREATHE_WARN:
            return breathe_curve_duty(now_ms, LED_BREATHE_WARN_MS, 0U, 95U);
        case LED_BREATHE_URGENT:
            return breathe_curve_duty(now_ms, LED_BREATHE_URGENT_MS, 0U, 100U);
        case LED_OFF:
        default:
            return 0U;
    }
}

void pet_hal_apply_output(PetHal *hal, const PetOutputCmd *cmd, uint64_t now_ms) {
    if (hal == NULL || cmd == NULL) {
        return;
    }

    if (cmd->mute_now) {
        buzzer_mute(hal);
    }
    if (cmd->beep != BEEP_NONE) {
        buzzer_trigger(hal, cmd->beep, now_ms);
    }

    hal->led4.mode = cmd->led4_mode;

    if (cmd->led1_mode == LED_PULSE_ACTION) {
        hal->led1.mode = LED_PULSE_ACTION;
        hal->led1.pulse_until_ms = now_ms + 300U;
        hal->led1.last_toggle_ms = now_ms;
    } else if (cmd->led1_mode == LED_PULSE_LEVELUP) {
        hal->led1.mode = LED_PULSE_LEVELUP;
        hal->led1.pulse_until_ms = now_ms + 900U;
        hal->led1.last_toggle_ms = now_ms;
    } else {
        hal->led1.base_mode = cmd->led1_mode;
        if (hal->led1.mode != LED_PULSE_ACTION && hal->led1.mode != LED_PULSE_LEVELUP) {
            hal->led1.mode = cmd->led1_mode;
        }
    }
}

void pet_hal_update_leds(PetHal *hal, uint64_t now_ms) {
    if (hal == NULL) {
        return;
    }

    /* LED1: transient action/level-up pulse overlay on top of smooth mood breathing */
    uint8_t duty1 = 0U;
    if (hal->led1.mode == LED_PULSE_ACTION) {
        if (now_ms < hal->led1.pulse_until_ms) {
            duty1 = (((now_ms - hal->led1.last_toggle_ms) / 100U) % 2U == 0U) ? 100U : 0U;
        } else {
            hal->led1.mode = hal->led1.base_mode;
            duty1 = pet_hal_calc_pwm_duty(hal->led1.mode, now_ms);
        }
    } else if (hal->led1.mode == LED_PULSE_LEVELUP) {
        if (now_ms < hal->led1.pulse_until_ms) {
            duty1 = (((now_ms - hal->led1.last_toggle_ms) / 150U) % 2U == 0U) ? 100U : 0U;
        } else {
            hal->led1.mode = hal->led1.base_mode;
            duty1 = pet_hal_calc_pwm_duty(hal->led1.mode, now_ms);
        }
    } else {
        duty1 = pet_hal_calc_pwm_duty(hal->led1.mode, now_ms);
    }

    hal->led1.duty_pct = duty1;
    hal->led1.physical_on = (duty1 > 0U);
    if (!hal->sim_mode) {
        atomic_store(&hal->led1.pwm_duty, (int)duty1);
        if (!hal->pwm_thread_started) {
            gpio_set_value(hal->led1.fd, duty1 >= 50U);
        }
    }

    /* LED4: abnormal status breathing/solid indicator */
    uint8_t duty4 = pet_hal_calc_pwm_duty(hal->led4.mode, now_ms);
    hal->led4.duty_pct = duty4;
    hal->led4.physical_on = (duty4 > 0U);
    if (!hal->sim_mode) {
        atomic_store(&hal->led4.pwm_duty, (int)duty4);
        if (!hal->pwm_thread_started) {
            gpio_set_value(hal->led4.fd, duty4 >= 50U);
        }
    }

    if (hal->sim_mode && hal->sim_last_beep != BEEP_NONE && now_ms >= hal->sim_beep_until_ms) {
        hal->sim_last_beep = BEEP_NONE;
    }
}

bool pet_hal_read_adxl(PetHal *hal, float *ax_deg, float *ay_deg, float *mag_g) {
    if (hal == NULL || ax_deg == NULL || ay_deg == NULL || mag_g == NULL) {
        return false;
    }
    if (hal->sim_mode) {
        *ax_deg = 0.0f;
        *ay_deg = 0.0f;
        *mag_g = 1.0f;
        return true;
    }
    if (!hal->adxl_ok || hal->spi_fd < 0) {
        return false;
    }

    uint8_t tx[7] = {(uint8_t)(0x80U | 0x40U | ADXL_REG_DATAX0), 0, 0, 0, 0, 0, 0};
    uint8_t rx[7] = {0};
    if (spi_transfer(hal->spi_fd, tx, rx, 7U) != 0) {
        return false;
    }

    int16_t raw_x = (int16_t)((uint16_t)rx[1] | ((uint16_t)rx[2] << 8));
    int16_t raw_y = (int16_t)((uint16_t)rx[3] | ((uint16_t)rx[4] << 8));
    int16_t raw_z = (int16_t)((uint16_t)rx[5] | ((uint16_t)rx[6] << 8));

    /* Full-resolution mode scale factor: 4 mg / LSB */
    float gx = (float)raw_x * 0.004f;
    float gy = (float)raw_y * 0.004f;
    float gz = (float)raw_z * 0.004f;

    float yz = sqrtf(gy * gy + gz * gz);
    float xz = sqrtf(gx * gx + gz * gz);
    *ax_deg = atan2f(gx, yz) * ADXL_RAD_TO_DEG;
    *ay_deg = atan2f(gy, xz) * ADXL_RAD_TO_DEG;
    *mag_g = sqrtf(gx * gx + gy * gy + gz * gz);
    return true;
}

void pet_hal_sht20_step(PetHal *hal,
                        uint64_t now_ms,
                        bool start_cycle,
                        bool *sample_ready,
                        float *temp_c,
                        float *hum_rh,
                        bool *sensor_ok) {
    if (sample_ready != NULL) {
        *sample_ready = false;
    }
    if (sensor_ok != NULL) {
        *sensor_ok = (hal != NULL) ? hal->sht20_ok : false;
    }
    if (hal == NULL) {
        return;
    }

    if (hal->sim_mode) {
        if (start_cycle) {
            if (hal->sim_sht_err) {
                hal->sht20_ok = false;
                if (sensor_ok != NULL) {
                    *sensor_ok = false;
                }
            } else {
                hal->sht20_ok = true;
                if (sensor_ok != NULL) {
                    *sensor_ok = true;
                }
                if (temp_c != NULL) {
                    *temp_c = hal->sim_humid_spike ? 49.0f : 47.5f;
                }
                if (hum_rh != NULL) {
                    *hum_rh = hal->sim_humid_spike ? 68.0f : 33.0f;
                }
                if (sample_ready != NULL) {
                    *sample_ready = true;
                }
            }
        }
        return;
    }

    if (hal->i2c_fd < 0) {
        hal->sht20_ok = false;
        if (sensor_ok != NULL) {
            *sensor_ok = false;
        }
        return;
    }

    switch (hal->sht_phase) {
        case SHT_PHASE_IDLE:
            if (start_cycle) {
                uint8_t cmd = SHT20_CMD_TRIG_T;
                if (i2c_write_bytes(hal->i2c_fd, SHT20_I2C_ADDR, &cmd, 1U) == 0) {
                    hal->sht_phase = SHT_PHASE_WAIT_TEMP;
                    hal->sht_phase_start_ms = now_ms;
                } else {
                    hal->sht_fail_streak++;
                    if (hal->sht_fail_streak >= 3U) {
                        hal->sht20_ok = false;
                    }
                }
            }
            break;

        case SHT_PHASE_WAIT_TEMP:
            if (now_ms >= hal->sht_phase_start_ms + SHT20_TEMP_WAIT_MS) {
                uint8_t buf[3] = {0, 0, 0};
                if (i2c_read_bytes(hal->i2c_fd, SHT20_I2C_ADDR, buf, 3U) == 0 &&
                    sht20_check_crc(buf[0], buf[1], buf[2])) {
                    uint16_t raw = (uint16_t)(((uint16_t)buf[0] << 8) | (uint16_t)(buf[1] & 0xFCU));
                    hal->sht_pending_temp = -46.85f + 175.72f * ((float)raw / 65536.0f);

                    uint8_t cmd = SHT20_CMD_TRIG_RH;
                    if (i2c_write_bytes(hal->i2c_fd, SHT20_I2C_ADDR, &cmd, 1U) == 0) {
                        hal->sht_phase = SHT_PHASE_WAIT_HUM;
                        hal->sht_phase_start_ms = now_ms;
                    } else {
                        hal->sht_phase = SHT_PHASE_IDLE;
                        hal->sht_fail_streak++;
                        if (hal->sht_fail_streak >= 3U) {
                            hal->sht20_ok = false;
                        }
                    }
                } else {
                    hal->sht_phase = SHT_PHASE_IDLE;
                    hal->sht_fail_streak++;
                    if (hal->sht_fail_streak >= 3U) {
                        hal->sht20_ok = false;
                    }
                }
            }
            break;

        case SHT_PHASE_WAIT_HUM:
            if (now_ms >= hal->sht_phase_start_ms + SHT20_HUM_WAIT_MS) {
                uint8_t buf[3] = {0, 0, 0};
                hal->sht_phase = SHT_PHASE_IDLE;
                if (i2c_read_bytes(hal->i2c_fd, SHT20_I2C_ADDR, buf, 3U) == 0 &&
                    sht20_check_crc(buf[0], buf[1], buf[2])) {
                    uint16_t raw = (uint16_t)(((uint16_t)buf[0] << 8) | (uint16_t)(buf[1] & 0xFCU));
                    float hum = -6.0f + 125.0f * ((float)raw / 65536.0f);
                    if (hum < 0.0f) {
                        hum = 0.0f;
                    }
                    if (hum > 100.0f) {
                        hum = 100.0f;
                    }
                    hal->sht_fail_streak = 0U;
                    hal->sht20_ok = true;
                    if (temp_c != NULL) {
                        *temp_c = hal->sht_pending_temp;
                    }
                    if (hum_rh != NULL) {
                        *hum_rh = hum;
                    }
                    if (sample_ready != NULL) {
                        *sample_ready = true;
                    }
                } else {
                    hal->sht_fail_streak++;
                    if (hal->sht_fail_streak >= 3U) {
                        hal->sht20_ok = false;
                    }
                }
            }
            break;

        default:
            hal->sht_phase = SHT_PHASE_IDLE;
            break;
    }

    if (sensor_ok != NULL) {
        *sensor_ok = hal->sht20_ok;
    }
}

int pet_hal_oled_flush(PetHal *hal, OledCanvas *canvas) {
    if (hal == NULL || canvas == NULL) {
        return -1;
    }
    if (hal->sim_mode) {
        canvas->dirty_pages = 0U;
        return 0;
    }
    if (!hal->oled_ok || hal->i2c_fd < 0) {
        return -1;
    }

    int rc = 0;
    for (uint8_t p = 0; p < OLED_PAGES; p++) {
        if ((canvas->dirty_pages & (uint8_t)(1U << p)) == 0U) {
            continue;
        }
        uint8_t addr_cmds[3] = {(uint8_t)(0xB0U | p), 0x00U, 0x10U};
        if (oled_write_cmds(hal->i2c_fd, addr_cmds, 3U) != 0) {
            rc = -1;
            continue;
        }

        bool page_ok = true;
        for (uint32_t offset = 0; offset < OLED_WIDTH; offset += OLED_CHUNK_BYTES) {
            uint8_t pkt[1 + OLED_CHUNK_BYTES];
            pkt[0] = 0x40U; /* Data stream */
            memcpy(&pkt[1], &canvas->buf[p][offset], OLED_CHUNK_BYTES);
            if (i2c_write_bytes(hal->i2c_fd, OLED_I2C_ADDR, pkt, (uint16_t)sizeof(pkt)) != 0) {
                page_ok = false;
                rc = -1;
                break;
            }
        }
        if (page_ok) {
            canvas->dirty_pages &= (uint8_t)(~(1U << p));
        }
    }

    return rc;
}
