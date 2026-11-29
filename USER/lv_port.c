/*
 * lv_port.c  —  LVGL 显示移植层（SPI1 + DMA）
 */

#include "lv_port.h"
#include "lvgl.h"
#include "LCD.h"
#include "log.h"

extern SPI_HandleTypeDef hspi1;

#define CS_L()    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4, GPIO_PIN_RESET)
#define CS_H()    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4, GPIO_PIN_SET)
#define DC_DATA() HAL_GPIO_WritePin(GPIOA, GPIO_PIN_6, GPIO_PIN_SET)

#define LCD_W  320
#define LCD_H  480

static lv_display_t * disp;
/* 双缓冲：DMA 发 buf1 的同时，LVGL 可以往 buf2 渲染 */
static uint8_t draw_buf1[LCD_W * 30 * 2] __attribute__((aligned(8)));   /* 19200 字节 */
static uint8_t draw_buf2[LCD_W * 30 * 2] __attribute__((aligned(8)));

static volatile bool s_dma_busy = false;
volatile uint32_t g_flush_cnt   = 0;
volatile uint32_t g_dma_done    = 0;
volatile uint32_t g_dma_fail    = 0;

static void disp_flush(lv_display_t * d, const lv_area_t * area, uint8_t * px_map)
{
    uint32_t w = lv_area_get_width(area);
    uint32_t h = lv_area_get_height(area);
    uint16_t len = (uint16_t)(w * h * 2);

    g_flush_cnt++;
    LCD_SetWindow(area->x1, area->y1, area->x2, area->y2);

    DC_DATA();
    CS_L();

    if (hspi1.hdmatx != NULL) {
        s_dma_busy = true;

        if (HAL_SPI_Transmit_DMA(&hspi1, px_map, len) == HAL_OK) {
            g_dma_fail &= 0xFFFF0000u;
            return;              /* 完成在 HAL_SPI_TxCpltCallback 里通知 */
        }

        /* DMA 启动失败，退回阻塞发送 */
        s_dma_busy = false;
        LOG("dma start fail, fallback\r\n");
    }

    HAL_SPI_Transmit(&hspi1, px_map, len, 1000);
    CS_H();
    lv_display_flush_ready(d);
}

/* DMA 发送完成（中断上下文） */
void HAL_SPI_TxCpltCallback(SPI_HandleTypeDef * h)
{
    if (h->Instance == SPI1) {
        g_dma_done++;

        CS_H();
        s_dma_busy = false;

        lv_display_flush_ready(disp);
    }
}

static void lv_log_cb(lv_log_level_t level, const char * buf)
{
    LOG("[LV] %s", buf);
}

void lv_port_init(void)
{
    lv_init();
    lv_tick_set_cb(HAL_GetTick);

    disp = lv_display_create(LCD_W, LCD_H);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565_SWAPPED);
    lv_display_set_flush_cb(disp, disp_flush);
    lv_display_set_buffers(disp, draw_buf1, draw_buf2, sizeof(draw_buf1),
                           LV_DISPLAY_RENDER_MODE_PARTIAL);

    /* LOG 里 %p 在 lv_vsnprintf 下不可靠，去掉 */
}