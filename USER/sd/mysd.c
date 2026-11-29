/*
 * mysd.c  —  SD 卡日志（FATFS, 1-bit SDIO + DMA）
 */

#include "mysd.h"
#include "log.h"
#include "main.h"
#include "ff.h"
extern RTC_HandleTypeDef hrtc;

static FATFS s_fs;
static FIL   s_fil;
static bool  s_open = false;

osMessageQueueId_t log_q = NULL;

void sd_log_queue_create(void)
{
    if (log_q == NULL) {
        log_q = osMessageQueueNew(16, sizeof(vitals_t), NULL);
    }
}

bool sd_mount(void)
{
    FRESULT r = f_mount(&s_fs, "", 1);
    LOG("mount = %d\r\n", r);
    return (r == FR_OK);
}

bool sd_log_open(void)
{
    FRESULT r = f_open(&s_fil, "vitals.csv", FA_OPEN_APPEND | FA_WRITE);
    LOG("open = %d\r\n", r);
    if (r != FR_OK) return false;

    if (f_size(&s_fil) == 0) {
        f_printf(&s_fil, "time,hr,spo2,temp_x10,rr\r\n");
    }

    s_open = true;
    LOG("log ready\r\n");
    return true;
}

void sd_log_record(const vitals_t *v)
{
    if (!s_open || v == NULL) return;

    RTC_TimeTypeDef t;
    RTC_DateTypeDef d;
    HAL_RTC_GetTime(&hrtc, &t, RTC_FORMAT_BIN);
    HAL_RTC_GetDate(&hrtc, &d, RTC_FORMAT_BIN);   /* 必须调，否则时间不更新 */

    int t10 = (int)(v->temp * 10.0f + 0.5f);

    f_printf(&s_fil, "20%02d-%02d-%02d %02d:%02d:%02d,%u,%u,%d,%u\r\n",
             d.Year, d.Month, d.Date,
             t.Hours, t.Minutes, t.Seconds,
             (unsigned)v->hr, (unsigned)v->spo2, t10, (unsigned)v->rr);

    f_sync(&s_fil);
}

void sd_log_close(void)
{
    if (!s_open) return;
    f_close(&s_fil);
    s_open = false;
}