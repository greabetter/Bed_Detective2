/*
 * max30102.c  —  MAX30102 心率/血氧传感器驱动（I2C2）
 */

#include "max30102.h"
#include "log.h"

#define MAX30102_ADDR7      0x57
#define MAX30102_ADDR8      (MAX30102_ADDR7 << 1)

/* ---- 寄存器 ---- */
#define REG_INTR_STATUS_1   0x00
#define REG_INTR_ENABLE_1   0x02
#define REG_FIFO_WR_PTR     0x04
#define REG_OVF_COUNTER     0x05
#define REG_FIFO_RD_PTR     0x06
#define REG_FIFO_DATA       0x07
#define REG_FIFO_CONFIG     0x08
#define REG_MODE_CONFIG     0x09
#define REG_SPO2_CONFIG     0x0A
#define REG_LED1_PA         0x0C      /* 红光 LED 电流 */
#define REG_LED2_PA         0x0D      /* 红外 LED 电流 */
#define REG_TEMP_INTR       0x1F
#define REG_TEMP_FRAC       0x20
#define REG_TEMP_CONFIG     0x21
#define REG_PART_ID         0xFF

#define PART_ID_VAL         0x15
#define FIFO_DEPTH          32        /* 32 个样本 × 6 字节 */

static uint8_t s_fifo_buf[FIFO_DEPTH * 6];

/* ---------------- 底层读写 ---------------- */
static bool reg_read(uint8_t reg, uint8_t *buf, uint16_t len)
{
    return HAL_I2C_Mem_Read(&hi2c2, MAX30102_ADDR8, reg,
                            I2C_MEMADD_SIZE_8BIT, buf, len, 100) == HAL_OK;
}

static bool reg_write(uint8_t reg, uint8_t val)
{
    return HAL_I2C_Mem_Write(&hi2c2, MAX30102_ADDR8, reg,
                             I2C_MEMADD_SIZE_8BIT, &val, 1, 100) == HAL_OK;
}

/* 写后回读校验：发现总线数据被破坏时能立刻定位 */
static bool reg_write_check(uint8_t reg, uint8_t val)
{
    uint8_t got = 0;

    if (!reg_write(reg, val)) {
        LOG("max: W %02X=%02X NACK\r\n", reg, val);
        return false;
    }
    if (!reg_read(reg, &got, 1)) {
        LOG("max: W %02X=%02X readback fail\r\n", reg, val);
        return false;
    }
    if (got != val) {
        LOG("max: W %02X=%02X got %02X  <-- BUS ERROR\r\n", reg, val, got);
        return false;
    }
    return true;
}

/* ---------------- 初始化 ---------------- */
bool max30102_init(void)
{
    uint8_t id = 0, mode = 0;
    int fails = 0;

    HAL_Delay(100);                 /* 等模块电源稳定 */

    if (!reg_read(REG_PART_ID, &id, 1)) {
        LOG("max30102: no ack at 0x%02X\r\n", MAX30102_ADDR7);
        return false;
    }
    LOG("max30102: part id = 0x%02X\r\n", id);
    if (id != PART_ID_VAL) return false;

    /* 复位 */
    if (!reg_write(REG_MODE_CONFIG, 0x40)) return false;
    HAL_Delay(100);

    /* 清 FIFO 指针 */
    fails += !reg_write_check(REG_FIFO_WR_PTR, 0x00);
    fails += !reg_write_check(REG_OVF_COUNTER, 0x00);
    fails += !reg_write_check(REG_FIFO_RD_PTR, 0x00);

    /* FIFO：4 样本平均 + ROLLOVER 开 + 几乎满 15 触发 */
    fails += !reg_write_check(REG_FIFO_CONFIG, 0x5F);

    /* LED 电流先设好 */
    fails += !reg_write_check(REG_LED1_PA, 0x24);
    fails += !reg_write_check(REG_LED2_PA, 0x24);
    fails += !reg_write_check(REG_SPO2_CONFIG, 0x27);

    /* 模式最后开：SpO2（红光 + 红外） */
    fails += !reg_write_check(REG_MODE_CONFIG, 0x03);
    HAL_Delay(20);

    reg_write(REG_INTR_ENABLE_1, 0xC0);

    /* 最终确认 */
    reg_read(REG_MODE_CONFIG, &mode, 1);
    LOG("max30102: MODE=%02X, write failures=%d\r\n", mode, fails);

    if (fails > 0) {
        LOG("max30102: I2C 数据被破坏，请把 I2C2 降到 100kHz 或缩短接线\r\n");
    }

    return (mode & 0x07) == 0x03;
}

/* ---------------- 读 FIFO ----------------
 * red/ir : 调用者提供的数组，长度至少 *count 个
 * count  : 传入容量，返回实际读到的样本数
 */
/* 复位 FIFO：必须先进关断模式，否则芯片内部的"FIFO 已满"标志清不掉 */
bool max30102_flush_fifo(void)
{
    uint8_t ok = 1;

    reg_write(REG_MODE_CONFIG, 0x80);   /* SHDN = 1，停止采样 */
    HAL_Delay(2);

    ok &= reg_write(REG_FIFO_WR_PTR, 0x00);
    ok &= reg_write(REG_OVF_COUNTER, 0x00);
    ok &= reg_write(REG_FIFO_RD_PTR, 0x00);

    reg_write(REG_MODE_CONFIG, 0x03);   /* 重新开启 SpO2 模式 */
    HAL_Delay(10);

    return ok != 0;
}

bool max30102_read_fifo(int32_t *red, int32_t *ir, uint8_t *count)
{
    uint8_t rd = 0, wr = 0, n;
    uint8_t cap;

    if (red == NULL || ir == NULL || count == NULL) return false;
    cap = *count;

    if (!reg_read(REG_FIFO_RD_PTR, &rd, 1)) return false;
    if (!reg_read(REG_FIFO_WR_PTR, &wr, 1)) return false;

    n = (uint8_t)((wr + FIFO_DEPTH - rd) % FIFO_DEPTH);

    if (n == 0) {
        uint8_t ovf = 0;

        if (reg_read(REG_OVF_COUNTER, &ovf, 1) && ovf != 0) {
            static uint32_t last_reinit = 0;

            if (HAL_GetTick() - last_reinit > 3000) {
                last_reinit = HAL_GetTick();
                LOG("max: FIFO stuck (OVF=%d), re-init\r\n", ovf);
                max30102_init();
            }
        }

        *count = 0;
        return true;
    }
    if (n > cap) n = cap;

    /* 一次连续读：官方例程的做法，单字节读不会推进读指针 */
    if (!reg_read(REG_FIFO_DATA, s_fifo_buf, (uint16_t)(n * 6))) return false;

    for (uint8_t i = 0; i < n; i++) {
        uint8_t *p = &s_fifo_buf[i * 6];

        red[i] = (((int32_t)p[0] << 16) | ((int32_t)p[1] << 8) | p[2]) & 0x03FFFF;
        ir[i]  = (((int32_t)p[3] << 16) | ((int32_t)p[4] << 8) | p[5]) & 0x03FFFF;
    }

    *count = n;
    return true;
}

/* ---------------- 诊断：打印关键寄存器 ---------------- */
/* 诊断：验证读 FIFO 后读指针是否前进 */
void max30102_test_consume(void)
{
    uint8_t wr = 0, rd1 = 0, rd2 = 0, b[6];

    reg_read(REG_FIFO_WR_PTR, &wr, 1);
    reg_read(REG_FIFO_RD_PTR, &rd1, 1);

    reg_read(REG_FIFO_DATA, b, 6);        /* 连续读 6 字节 = 1 个样本 */

    reg_read(REG_FIFO_RD_PTR, &rd2, 1);

    LOG("max: WR=%d RD %d->%d  %02X %02X %02X %02X %02X %02X\r\n",
        wr, rd1, rd2, b[0], b[1], b[2], b[3], b[4], b[5]);
}

void max30102_dump(void)
{
    uint8_t v[11];                      /* 0x00 ~ 0x0A，逐个单字节读 */

    for (uint8_t i = 0; i < 11; i++) {
        if (!reg_read(i, &v[i], 1)) {
            LOG("max: I2C read fail at reg 0x%02X\r\n", i);
            return;
        }
    }

    LOG("max: INTR=%02X EN=%02X WR=%02X OVF=%02X RD=%02X\r\n",
        v[0x00], v[0x02], v[0x04], v[0x05], v[0x06]);
    LOG("max: FIFO_CFG=%02X MODE=%02X SPO2_CFG=%02X\r\n",
        v[0x08], v[0x09], v[0x0A]);

    /* LED 电流寄存器单独读 */
    {
        uint8_t l1 = 0, l2 = 0;
        reg_read(REG_LED1_PA, &l1, 1);
        reg_read(REG_LED2_PA, &l2, 1);
        LOG("max: LED1=%02X LED2=%02X\r\n", l1, l2);
    }
}

int16_t max30102_read_temp_x10(void)
{
    uint8_t raw[2];

    reg_write(REG_TEMP_CONFIG, 0x01);   /* 触发一次温度转换 */
    HAL_Delay(10);

    if (!reg_read(REG_TEMP_INTR, raw, 2)) return 0;

    /* 高字节整数部分（°C），低 4 位是 0.0625°C 的小数 */
    int16_t t10 = (int16_t)raw[0] * 10 + (int16_t)((raw[1] & 0x0F) * 10 / 16);
    return t10;
}
