/*
 * mlx90614.c  —  MLX90614 红外测温（I2C2，SMBus 100kHz）
 *
 * DCC 版本：VCC 3.3V，SCL/SDA 上拉到 3.3V
 *
 * 温度换算：T(°C) = raw × 0.02 - 273.15
 *   寄存器 0x07 = 物体温度（Tobj1）
 *   寄存器 0x06 = 环境温度（Ta）
 */

#include "mlx90614.h"
#include "log.h"

#define MLX_ADDR7       0x5A
#define MLX_ADDR8       (MLX_ADDR7 << 1)

#define REG_TA          0x06
#define REG_TOBJ1       0x07

/* 读一个 16 位温度寄存器（原样返回 raw） */
static bool read_temp_raw(uint8_t reg, uint16_t *raw)
{
    uint8_t b[2] = { 0, 0 };

    /* SMBus 读字：先发寄存器地址，再读 2 字节（LSB 在前，PEC 省略） */
    if (HAL_I2C_Mem_Read(&hi2c2, MLX_ADDR8, reg,
                         I2C_MEMADD_SIZE_8BIT, b, 2, 100) != HAL_OK) {
        return false;
    }

    *raw = (uint16_t)((uint16_t)b[1] << 8) | b[0];
    return true;
}

static int16_t raw_to_x10(uint16_t raw)
{
    float t = (float)raw * 0.02f - 273.15f;

    /* 温度在 -70 ~ 380 °C，×10 后仍能放进 int16 */
    return (int16_t)(t * 10.0f + (t >= 0 ? 0.5f : -0.5f));
}

bool mlx90614_init(void)
{
    uint16_t raw = 0;

    HAL_Delay(30);                      /* 上电稳定（DCC 需要约 25ms） */

    if (!read_temp_raw(REG_TOBJ1, &raw)) {
        LOG("mlx90614: no ack at 0x%02X\r\n", MLX_ADDR7);
        return false;
    }

    /* 全 0 或全 1 说明没读到有效数据 */
    if (raw == 0x0000 || raw == 0xFFFF) {
        LOG("mlx90614: no valid data (raw=0x%04X)\r\n", raw);
        return false;
    }

    int16_t t10 = raw_to_x10(raw);

    LOG("mlx90614: ready (obj=%d.%d C)\r\n",
        t10 / 10, (t10 < 0 ? -t10 : t10) % 10);

    return true;
}

bool mlx90614_read_x10(int16_t *obj_x10, int16_t *amb_x10)
{
    uint16_t raw = 0;

    if (obj_x10) {
        if (!read_temp_raw(REG_TOBJ1, &raw)) return false;
        *obj_x10 = raw_to_x10(raw);
    }

    if (amb_x10) {
        if (!read_temp_raw(REG_TA, &raw)) return false;
        *amb_x10 = raw_to_x10(raw);
    }

    return true;
}
