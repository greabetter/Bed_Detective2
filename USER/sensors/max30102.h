#ifndef MAX30102_H_
#define MAX30102_H_

#include <stdbool.h>
#include <stdint.h>
#include "main.h"

/*
 * MAX30102 心率/血氧传感器（I2C，7 位地址 0x57）
 *
 * 模块 8 针里只有 4 根要接：
 *   VIN -> 3.3V
 *   GND -> GND
 *   SCL -> PB10 (I2C2_SCL)
 *   SDA -> PB11 (I2C2_SDA)
 *   INT -> 可悬空（本驱动用软件轮询 FIFO）
 *   RD / IRD -> 悬空（LED 测试点，正常不接）
 *
 * 注意：与 AHT20(0x38)、FT6336U(0x38) 地址不冲突，可和 AHT20 共用 I2C2。
 */
extern I2C_HandleTypeDef hi2c2;

bool max30102_init(void);                       /* 上电复位 + 配置 SpO2 模式 */
bool max30102_read_fifo(int32_t *red, int32_t *ir, uint8_t *count);
                                                /* 读 FIFO，返回本批样本数 */
int16_t max30102_read_temp_x10(void);           /* 芯片温度（不是体温），×10 */
bool max30102_flush_fifo(void);                 /* 复位 FIFO 读写指针 */
void max30102_dump(void);                       /* 打印关键寄存器，排查用 */
void max30102_test_consume(void);               /* 诊断：读 FIFO 后指针是否前进 */

#endif /* MAX30102_H_ */
