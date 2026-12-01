#ifndef AHT20_H_
#define AHT20_H_

#include <stdbool.h>
#include <stdint.h>
#include "main.h"

/*
 * AHT20 温湿度传感器（I2C，7 位地址 0x38）
 *
 * 注意：地址与 FT6336U 触摸相同，不能挂在同一条 I2C 上。
 * 本工程挂在 I2C2（PB10=SCL, PB11=SDA）。
 */
extern I2C_HandleTypeDef hi2c2;

bool aht20_init(void);                        /* 上电校准，返回是否就绪 */
bool aht20_read(float *temp_c, float *humi_rh);/* 温度 ℃ / 湿度 %RH */
bool aht20_read_x10(int16_t *temp_x10, uint16_t *humi_x10);  /* 整数版：365 = 36.5 */

#endif /* AHT20_H_ */