#ifndef MLX90614_H_
#define MLX90614_H_

#include <stdbool.h>
#include <stdint.h>
#include "main.h"

/*
 * MLX90614 红外测温（I2C/SMBus，7 位地址 0x5A）
 *
 * 注意：本工程使用 DCC 版本（3V 供电）
 *   - VCC 只能接 3.3V，接 5V 会损坏器件
 *   - SCL/SDA 上拉到 3.3V（4.7k ~ 10k）
 *   - SMBus 最高 100 kHz，总线不要跑 400 kHz
 *
 * 挂在 I2C2（PB10/PB11），与 AHT20(0x38)、MAX30102(0x57) 共用，
 * 三个器件地址不冲突，且都在 StartTask04 里串行访问。
 */
extern I2C_HandleTypeDef hi2c2;

bool mlx90614_init(void);                          /* 读一次 ID/温度验证通信 */
bool mlx90614_read_x10(int16_t *obj_x10, int16_t *amb_x10);  /* 物体/环境温度 ×10 */

#endif /* MLX90614_H_ */
