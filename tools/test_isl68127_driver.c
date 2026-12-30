#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "ISL68127.h"
#include "i2c_bitaxe.h"

static pthread_mutex_t bus;
static pthread_mutexattr_t attr;
static _Thread_local int depth;
static atomic_int denied;
static atomic_int fail_page;
static atomic_int voltage_writes;
static int reads[256];
static int page;
static uint16_t command;
static int optional_fail[256];
static int optional_reads[256];
static int pin_value = 204;
static int iin_value = 1763;
static bool optional_page_fail;

esp_err_t i2c_bitaxe_transaction_begin(void)
{
    if (atomic_load(&denied)) return ESP_ERR_TIMEOUT;
    assert(pthread_mutex_lock(&bus) == 0);
    depth++;
    return ESP_OK;
}
void i2c_bitaxe_transaction_end(void)
{
    assert(depth > 0);
    depth--;
    assert(pthread_mutex_unlock(&bus) == 0);
}
esp_err_t i2c_bitaxe_add_device(uint8_t addr, i2c_master_dev_handle_t * h, const char * tag)
{
    (void)tag;
    assert(addr == 0x50 && depth > 0);
    *h = (void *)1;
    return ESP_OK;
}
esp_err_t i2c_bitaxe_register_read(i2c_master_dev_handle_t h, uint8_t reg, uint8_t * buf, size_t len)
{
    (void)h;
    assert(depth > 0);
    sched_yield();
    assert(page == 0 || reg == 0xAD);
    reads[reg]++;
    memset(buf, 0, len);
    if (reg == 0xAD) {
        assert(len == 5);
        const uint8_t id[5] = {4, 0x00, 0x28, 0xD2, 0x49};
        memcpy(buf, id, 5);
    } else if (reg == 0x79) {
        assert(len == 2);
        buf[0] = 0x10; buf[1] = 0x40;
    } else if (len == 2) {
        uint16_t v = reg == 0x8D ? 45 : command;
        buf[0] = (uint8_t)v;
        buf[1] = (uint8_t)(v >> 8);
    }
    sched_yield();
    return ESP_OK;
}
esp_err_t i2c_bitaxe_register_read_optional(i2c_master_dev_handle_t h, uint8_t reg, uint8_t * buf, size_t len)
{
    (void)h;
    assert(depth > 0 && page == 0 && len == 2);
    assert(reg == 0x97 || reg == 0x89);
    optional_reads[reg]++;
    sched_yield();
    if (optional_fail[reg]) {
        /* A failed transfer must not expose partial data. */
        buf[0] = 0x34; buf[1] = 0x00;
        return ESP_FAIL;
    }
    uint16_t v = (uint16_t)(reg == 0x97 ? pin_value : iin_value);
    buf[0] = (uint8_t)v;
    buf[1] = (uint8_t)(v >> 8);
    sched_yield();
    return ESP_OK;
}

esp_err_t i2c_bitaxe_register_write_byte_optional(i2c_master_dev_handle_t h, uint8_t reg, uint8_t data)
{
    (void)h;
    assert(depth > 0 && reg == 0 && data == 0);
    if (optional_page_fail) return ESP_FAIL;
    page = data;
    return ESP_OK;
}

esp_err_t i2c_bitaxe_register_write_addr(i2c_master_dev_handle_t h, uint8_t reg)
{
    (void)h; (void)reg;
    assert(depth > 0);
    return ESP_OK;
}
esp_err_t i2c_bitaxe_register_write_byte(i2c_master_dev_handle_t h, uint8_t reg, uint8_t data)
{
    (void)h;
    assert(depth > 0);
    if (atomic_load(&fail_page)) return ESP_FAIL;
    assert(reg == 0);
    page = data;
    sched_yield();
    return ESP_OK;
}
esp_err_t i2c_bitaxe_register_write_word(i2c_master_dev_handle_t h, uint8_t reg, uint16_t data)
{
    (void)h;
    assert(depth > 0 && page == 0 && reg == 0x21);
    atomic_fetch_add(&voltage_writes, 1);
    command = data;
    sched_yield();
    return ESP_OK;
}
int64_t esp_timer_get_time(void)
{
    static _Atomic long long t;
    return atomic_fetch_add(&t, 6000000LL);
}

static void * worker(void * arg)
{
    int kind = (int)(intptr_t)arg;
    for (int i = 0; i < 2000; i++) {
        if (kind == 0) {
            assert(ISL68127_set_voltage(i & 1 ? 0.880f : 0.700f) == ESP_OK);
        } else if (kind == 1) {
            int16_t v = ISL68127_get_voltage_mv();
            assert(v == 700 || v == 880);
        } else {
            assert(ISL68127_get_temperature_c() == 45.0f);
        }
    }
    return NULL;
}

int main(void)
{
    assert(pthread_mutexattr_init(&attr) == 0);
    assert(pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE) == 0);
    assert(pthread_mutex_init(&bus, &attr) == 0);
    assert(ISL68127_init() == ESP_OK);
    assert(ISL68127_set_voltage(0.700f) == ESP_OK);

    pthread_t t[3];
    for (int i = 0; i < 3; i++) assert(pthread_create(&t[i], NULL, worker, (void *)(intptr_t)i) == 0);
    for (int i = 0; i < 3; i++) assert(pthread_join(t[i], NULL) == 0);

    int before = atomic_load(&voltage_writes);
    atomic_store(&denied, 1);
    assert(ISL68127_set_voltage(0.880f) == ESP_ERR_TIMEOUT);
    assert(atomic_load(&voltage_writes) == before);
    atomic_store(&denied, 0);

    atomic_store(&fail_page, 1);
    assert(ISL68127_set_voltage(0.880f) == ESP_FAIL);
    assert(atomic_load(&voltage_writes) == before);
    assert(depth == 0);
    atomic_store(&fail_page, 0);

    uint16_t status = 0;
    assert(ISL68127_read_status_word(&status) == ESP_OK);
    assert(status == 0x4010);
    memset(reads, 0, sizeof(reads));
    ISL68127_log_faults("test");
    assert(reads[0x79] == 1);
    for (int reg = 0x7A; reg <= 0x80; reg++) assert(reads[reg] == 1);
    assert(depth == 0);
    {
        float pin = 0, iin = 0;
        page = 1;
        ISL68127_get_input_telemetry(&pin, &iin);
        assert(page == 0 && pin == 204.0f && iin == 17630.0f && depth == 0);

        optional_fail[0x97] = 1;
        ISL68127_get_input_telemetry(&pin, &iin);
        assert(isnan(pin) && iin == 17630.0f && depth == 0);
        int n = optional_reads[0x97];
        for (int i = 0; i < 9; i++) {
            ISL68127_get_input_telemetry(&pin, &iin);
            assert(isnan(pin) && iin == 17630.0f);
        }
        assert(optional_reads[0x97] == n);
        float output = 0;
        assert(ISL68127_get_pout_w(&output));

        /* The test timer advances six seconds per call. */
        for (int i = 0; i < 20 && isnan(pin); i++) {
            optional_fail[0x97] = 0;
            ISL68127_get_input_telemetry(&pin, &iin);
        }
        assert(pin == 204.0f && optional_reads[0x97] == n + 1);

        optional_fail[0x89] = 1;
        ISL68127_get_input_telemetry(&pin, &iin);
        assert(pin == 204.0f && isnan(iin) && depth == 0);
        optional_fail[0x89] = 0;

        assert(ISL68127_init() == ESP_OK);
        ISL68127_get_input_telemetry(&pin, &iin);
        assert(pin == 204.0f && iin == 17630.0f);

        pin_value = -1;
        iin_value = 0x7FFF;
        ISL68127_get_input_telemetry(&pin, &iin);
        assert(isnan(pin) && isnan(iin));
        pin_value = 204;
        iin_value = 1763;

        atomic_store(&denied, 1);
        pin = 1; iin = 1;
        ISL68127_get_input_telemetry(&pin, &iin);
        assert(isnan(pin) && isnan(iin) && depth == 0);
        atomic_store(&denied, 0);

        optional_page_fail = true;
        ISL68127_get_input_telemetry(&pin, &iin);
        assert(isnan(pin) && isnan(iin) && depth == 0);
        optional_page_fail = false;
        assert(ISL68127_init() == ESP_OK);
        ISL68127_get_input_telemetry(NULL, NULL);
        assert(depth == 0);
    }

    puts("PASS: ISL68127 serialized transactions and fault reads");
    return 0;
}
