#ifndef MYSD_H_
#define MYSD_H_

#include <stdbool.h>
#include "cmsis_os.h"
#include "myTask.h"

/* 写卡队列：采集任务投递，SD 任务消费 */
extern osMessageQueueId_t log_q;

void sd_log_queue_create(void);   /* 调度器启动前调用一次 */
bool sd_mount(void);
bool sd_log_open(void);
void sd_log_record(const vitals_t *v);
void sd_log_close(void);

#endif