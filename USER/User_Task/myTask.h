/*
 * Task.h
 *
 *  Created on: Nov 25, 2026
 *      Author: 31204
 */

#ifndef USER_TASK_MYTASK_H_
#define USER_TASK_MYTASK_H_

#include "lvgl.h"

/* 一条体征数据 */
typedef struct {
    uint16_t hr;      /* 心率 bpm */
    uint8_t  spo2;    /* 血氧 % */
    float    temp;    /* 体表温度 ℃ */
    uint16_t rr;      /* 呼吸 次/分，没有就填 0 */
    uint16_t humi_x10;/* 湿度 %RH × 10，如 583 = 58.3% */
    uint8_t  level;   /* 0=正常 1=注意 2=报警 */
} vitals_t;

void ui_init(void);
void ui_env_set(int16_t temp_x10, uint16_t humi_x10);   /* 其他任务写环境温湿度，LVGL 任务负责刷新 */
void ui_vitals_set(uint8_t hr, uint8_t spo2);
void ui_temp_set(int16_t temp_x10);              /* 体表温度 ×10，如 365 = 36.5℃ */   /* 其他任务写心率血氧，LVGL 任务刷新 */
void ui_update(const vitals_t *v);


#endif /* USER_TASK_MYTASK_H_ */
