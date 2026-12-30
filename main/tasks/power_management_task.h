#ifndef POWER_MANAGEMENT_TASK_H_
#define POWER_MANAGEMENT_TASK_H_

typedef struct GlobalState GlobalState;

typedef struct
{
    float fan_perc;
    uint16_t fan_rpm;
    uint16_t fan2_rpm;
    float chip_temp_avg;
    float chip_temp2_avg;
    float vr_temp;
    float voltage;
    float frequency_value;
    float actual_frequency;    
    float expected_hashrate;
    float power;
    float current;
    float core_voltage;
    float input_power;   /* Z1 Mini regulator input power in W; NAN if unavailable */
    float input_current; /* Z1 Mini regulator input current in mA; NAN if unavailable */
} PowerManagementModule;

void POWER_MANAGEMENT_init_frequency(GlobalState * GLOBAL_STATE);

float POWER_MANAGEMENT_get_nominal_hashrate(const GlobalState * GLOBAL_STATE);

void POWER_MANAGEMENT_task(void * pvParameters);

#endif
