#ifndef TEST_ISL_STUBS_H
#define TEST_ISL_STUBS_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_TIMEOUT 0x107
typedef void * i2c_master_dev_handle_t;
typedef void * i2c_master_bus_handle_t;
typedef int gpio_num_t;
static inline void test_log(const char * fmt, ...) { (void)fmt; }

#define ESP_LOGI(tag, ...) test_log(__VA_ARGS__)
#define ESP_LOGW(tag, ...) test_log(__VA_ARGS__)
#define ESP_LOGE(tag, ...) test_log(__VA_ARGS__)
#define ESP_RETURN_ON_ERROR(x, tag, ...) do { esp_err_t e_ = (x); if (e_ != ESP_OK) return e_; } while (0)
static inline const char * esp_err_to_name(esp_err_t e) { (void)e; return "error"; }
int64_t esp_timer_get_time(void);
#endif
