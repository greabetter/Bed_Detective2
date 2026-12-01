/*
 * aht20.c  —  AHT20 温湿度传感器驱动（I2C2）
 */

#include "aht20.h"
#include "log.h"

#define AHT20_ADDR7      0x38
#define AHT20_ADDR8      (AHT20_ADDR7 << 1)

#define AHT20_CMD_INIT   0xBE      /* 校准 */
#define AHT20_CMD_TRIG   0xAC      /* 触发测量 */
#define AHT20_CMD_SOFT   0xBA      /* 软复位 */

#define AHT20_T_INIT_MS  40
#define AHT20_T_TRIG_MS  80
static bool aht20_write(const uint8_t *buf, uint16_t len)
{
    return HAL_I2C_Master_Transmit(&hi2c2, AHT20_ADDR8,
                                   (uint8_t *)buf, len, 100) == HAL_OK;
}

static bool aht20_read_raw(uint8_t *buf, uint16_t len)
{
    return HAL_I2C_Master_Receive(&hi2c2, AHT20_ADDR8, buf, len, 100) == HAL_OK;
}

bool aht20_init(void)
{
    uint8_t st = 0;
    uint8_t init_cmd[3] = { AHT20_CMD_INIT, 0x08, 0x00 };

    HAL_Delay(AHT20_T_INIT_MS);         /* 上电后等 40 ms */

    if (!aht20_read_raw(&st, 1)) {
        LOG("aht20: no ack at 0x%02X\r\n", AHT20_ADDR7);
        return false;
    }

    /* bit3 = 校准使能。未校准时发初始化命令 */
    if ((st & 0x08) == 0) {
        if (!aht20_write(init_cmd, sizeof(init_cmd))) {
            LOG("aht20: init cmd fail\r\n");
            return false;
        }
        HAL_Delay(10);
    }

    if (!aht20_read_raw(&st, 1)) return false;
    LOG("aht20: status=0x%02X %s\r\n", st, (st & 0x08) ? "calibrated" : "NOT calibrated");

    return (st & 0x08) != 0;
}

bool aht20_read(float *temp_c, float *humi_rh)
{
    uint8_t trig[3] = { AHT20_CMD_TRIG, 0x33, 0x00 };
    uint8_t buf[7];

    if (!aht20_write(trig, sizeof(trig))) return false;

    HAL_Delay(AHT20_T_TRIG_MS);         /* 测量需要约 75~80 ms */

    if (!aht20_read_raw(buf, sizeof(buf))) return false;

    if (buf[0] & 0x80) {                /* bit7 = busy */
        return false;
    }

    uint32_t raw_h = ((uint32_t)buf[1] << 12) | ((uint32_t)buf[2] << 4) | (buf[3] >> 4);
    uint32_t raw_t = (((uint32_t)buf[3] & 0x0F) << 16) | ((uint32_t)buf[4] << 8) | buf[5];

    if (humi_rh) *humi_rh = (float)raw_h * 100.0f / 1048576.0f;
    if (temp_c)  *temp_c  = (float)raw_t * 200.0f / 1048576.0f - 50.0f;

    return true;
}

bool aht20_read_x10(int16_t *temp_x10, uint16_t *humi_x10)
{
    float t, h;

    if (!aht20_read(&t, &h)) return false;

    if (temp_x10) *temp_x10 = (int16_t)(t * 10.0f + (t >= 0 ? 0.5f : -0.5f));
    if (humi_x10) *humi_x10 = (uint16_t)(h * 10.0f + 0.5f);

    return true;
}