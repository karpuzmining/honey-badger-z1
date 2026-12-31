#include "z1_power_seq.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef enum {
    EV_BUCK_OFF = 1,
    EV_BUCK_ON,
    EV_RESET_LOW,
    EV_RESET_HIGH,
    EV_PREP_REG,
    EV_WRITE_VOUT,
    EV_READ_VOUT,
    EV_DELAY,
} event_kind_t;

typedef struct {
    event_kind_t kind;
    uint32_t arg;
} event_t;

typedef struct {
    event_t events[256];
    size_t count;

    bool buck_enabled;
    bool reset_high;
    bool reg_prepared;
    uint16_t last_written_mv;
    size_t write_vout_calls;
    size_t reset_high_calls;

    bool fail_prep_reg;
    bool fail_write_vout;

    const int16_t * read_seq;
    size_t read_seq_len;
    size_t read_idx;
} mock_hw_t;

static void record(mock_hw_t * m, event_kind_t kind, uint32_t arg)
{
    assert(m->count < (sizeof(m->events) / sizeof(m->events[0])));
    m->events[m->count].kind = kind;
    m->events[m->count].arg = arg;
    m->count++;
}

static bool mock_set_buck(bool enable, void * ctx)
{
    mock_hw_t * m = (mock_hw_t *)ctx;
    m->buck_enabled = enable;
    record(m, enable ? EV_BUCK_ON : EV_BUCK_OFF, enable ? 1u : 0u);
    return true;
}

static bool mock_set_reset(bool release_high, void * ctx)
{
    mock_hw_t * m = (mock_hw_t *)ctx;
    m->reset_high = release_high;
    if (release_high) {
        m->reset_high_calls++;
    }
    record(m, release_high ? EV_RESET_HIGH : EV_RESET_LOW, release_high ? 1u : 0u);
    return true;
}

static bool mock_prep_reg(void * ctx)
{
    mock_hw_t * m = (mock_hw_t *)ctx;
    record(m, EV_PREP_REG, 0u);
    if (m->fail_prep_reg) {
        return false;
    }
    m->reg_prepared = true;
    return true;
}

static bool mock_write_vout(uint16_t mv, void * ctx)
{
    mock_hw_t * m = (mock_hw_t *)ctx;
    m->write_vout_calls++;
    m->last_written_mv = mv;
    record(m, EV_WRITE_VOUT, mv);
    return !m->fail_write_vout;
}

static int16_t mock_read_vout(void * ctx)
{
    mock_hw_t * m = (mock_hw_t *)ctx;
    int16_t v = 0;
    if (m->read_seq != NULL && m->read_seq_len > 0u) {
        size_t idx = (m->read_idx < m->read_seq_len) ? m->read_idx : (m->read_seq_len - 1u);
        v = m->read_seq[idx];
    }
    m->read_idx++;
    record(m, EV_READ_VOUT, (uint32_t)(uint16_t)v);
    return v;
}

static void mock_delay(uint32_t ms, void * ctx)
{
    mock_hw_t * m = (mock_hw_t *)ctx;
    record(m, EV_DELAY, ms);
}

static const z1_power_ops_t MOCK_OPS = {
    .set_buck_enable = mock_set_buck,
    .set_asic_reset = mock_set_reset,
    .prepare_regulator = mock_prep_reg,
    .write_vout_mv = mock_write_vout,
    .read_vout_mv = mock_read_vout,
    .delay_ms = mock_delay,
};

static void test_helpers(void)
{
    /* Voltage resolution matches stock 0x42016cb1: [700, 1200] mV, fallback 880 mV. */
    assert(z1_power_resolve_target_mv(780) == 780);
    assert(z1_power_resolve_target_mv(700) == 700);
    assert(z1_power_resolve_target_mv(1200) == 1200);
    assert(z1_power_resolve_target_mv(699) == 880);
    assert(z1_power_resolve_target_mv(1201) == 880);
    assert(z1_power_resolve_target_mv(1400) == 880); /* inherited Bitaxe Kconfig default */
    assert(z1_power_resolve_target_mv(0) == 880);

    /* Tolerance matches stock 0x42016d26: vout > 0 and |vout - target| <= 30 mV. */
    assert(z1_power_vout_within_tolerance(780, 780));
    assert(z1_power_vout_within_tolerance(750, 780));
    assert(z1_power_vout_within_tolerance(810, 780));
    assert(!z1_power_vout_within_tolerance(749, 780));
    assert(!z1_power_vout_within_tolerance(811, 780));
    assert(!z1_power_vout_within_tolerance(0, 780));
    assert(!z1_power_vout_within_tolerance(-5, 780));
    assert(!z1_power_vout_within_tolerance(780, 0));
}

#ifndef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING

static void test_disabled_safe_off(void)
{
    mock_hw_t m;
    memset(&m, 0, sizeof(m));
    m.buck_enabled = true;
    m.reset_high = true;

    uint16_t target_mv = 999;
    int16_t last_vout = 999;
    z1_power_seq_result_t r = z1_power_up_sequence(&MOCK_OPS, &m, 780, &target_mv, &last_vout);

    assert(r == Z1_POWER_SEQ_DISABLED);
    assert(!m.buck_enabled);
    assert(!m.reset_high);
    assert(m.write_vout_calls == 0u);
    assert(m.reset_high_calls == 0u);
    assert(target_mv == 0u);
    assert(last_vout == 0);
    assert(m.count == 2u);
    assert(m.events[0].kind == EV_BUCK_OFF);
    assert(m.events[1].kind == EV_RESET_LOW);
}

#else

static void test_enabled_stock_sequence(void)
{
    /* Ramp with a dip that resets consecutive count, then 3 consecutive within +/-30 mV. */
    const int16_t samples[] = { 0, 500, 850, 880, 840, 850, 880, 910 };
    mock_hw_t m;
    memset(&m, 0, sizeof(m));
    m.read_seq = samples;
    m.read_seq_len = sizeof(samples) / sizeof(samples[0]);

    uint16_t target_mv = 0;
    int16_t last_vout = 0;
    /* Request 1400 mV (Bitaxe default) -> must resolve to stock 880 mV. */
    z1_power_seq_result_t r = z1_power_up_sequence(&MOCK_OPS, &m, 1400, &target_mv, &last_vout);

    assert(r == Z1_POWER_SEQ_OK);
    assert(target_mv == 880u);
    assert(last_vout == 910);
    assert(m.buck_enabled);
    assert(m.reset_high);
    assert(m.reg_prepared);
    assert(m.last_written_mv == 880u);
    assert(m.read_idx == 8u);

    /* Verify exact prefix order and delays recovered from stock 0x42016c10. */
    assert(m.events[0].kind == EV_BUCK_OFF);
    assert(m.events[1].kind == EV_RESET_LOW);
    assert(m.events[2].kind == EV_DELAY && m.events[2].arg == 25u);
    assert(m.events[3].kind == EV_DELAY && m.events[3].arg == 5u);
    assert(m.events[4].kind == EV_BUCK_ON);
    assert(m.events[5].kind == EV_DELAY && m.events[5].arg == 5u);
    assert(m.events[6].kind == EV_PREP_REG);
    assert(m.events[7].kind == EV_WRITE_VOUT && m.events[7].arg == 880u);

    /* 8 polls: each is delay(5) + read_vout */
    size_t idx = 8u;
    for (size_t p = 0; p < 8u; p++) {
        assert(m.events[idx].kind == EV_DELAY && m.events[idx].arg == 5u);
        assert(m.events[idx + 1u].kind == EV_READ_VOUT);
        idx += 2u;
    }

    /* Reset release + 310 ms post-reset settle */
    assert(m.events[idx].kind == EV_RESET_HIGH);
    assert(m.events[idx + 1u].kind == EV_DELAY && m.events[idx + 1u].arg == 310u);
    assert(idx + 2u == m.count);
}

static void test_enabled_timeout_aborts_safely(void)
{
    /* Never settles within +/-30 mV of 800 mV. */
    const int16_t samples[] = { 700 };
    mock_hw_t m;
    memset(&m, 0, sizeof(m));
    m.read_seq = samples;
    m.read_seq_len = 1u;

    uint16_t target_mv = 0;
    int16_t last_vout = 0;
    z1_power_seq_result_t r = z1_power_up_sequence(&MOCK_OPS, &m, 800, &target_mv, &last_vout);

    assert(r == Z1_POWER_SEQ_ERR_VOUT_TIMEOUT);
    assert(target_mv == 800u);
    assert(last_vout == 700);
    assert(m.read_idx == Z1_POWER_VOUT_MAX_POLLS);
    assert(!m.buck_enabled);
    assert(!m.reset_high);
    assert(m.reset_high_calls == 0u);
}

static void test_enabled_regulator_and_write_failures(void)
{
    mock_hw_t m;
    memset(&m, 0, sizeof(m));
    m.fail_prep_reg = true;

    z1_power_seq_result_t r = z1_power_up_sequence(&MOCK_OPS, &m, 780, NULL, NULL);
    assert(r == Z1_POWER_SEQ_ERR_REGULATOR);
    assert(!m.buck_enabled);
    assert(!m.reset_high);
    assert(m.write_vout_calls == 0u);

    memset(&m, 0, sizeof(m));
    m.fail_write_vout = true;
    r = z1_power_up_sequence(&MOCK_OPS, &m, 850, NULL, NULL);
    assert(r == Z1_POWER_SEQ_ERR_VOUT_WRITE);
    assert(!m.buck_enabled);
    assert(!m.reset_high);
    assert(m.last_written_mv == 850u);
    assert(m.reset_high_calls == 0u);
}

#endif

int main(void)
{
    test_helpers();
    assert(z1_power_up_sequence(NULL, NULL, 780, NULL, NULL) == Z1_POWER_SEQ_ERR_ARGS);
#ifndef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
    test_disabled_safe_off();
    printf("test_z1_power_seq (MINING=OFF): PASS\n");
#else
    test_enabled_stock_sequence();
    test_enabled_timeout_aborts_safely();
    test_enabled_regulator_and_write_failures();
    printf("test_z1_power_seq (MINING=ON): PASS\n");
#endif
    return 0;
}
