#ifndef PPG_H_
#define PPG_H_

#include <stdbool.h>
#include <stdint.h>

/*
 * PPG 心率/血氧计算
 *
 * 用法：
 *   周期性调用 ppg_sample()（建议每 100 ms 一次），把 MAX30102 的 FIFO
 *   读进内部缓冲；缓冲攒够后调用 ppg_calc() 得到心率与血氧。
 */

void ppg_reset(void);
void ppg_sample(void);                          /* 读取 FIFO 并存入缓冲 */

/* 返回 true 表示本次算出了有效结果 */
bool ppg_calc(uint8_t *hr_bpm, uint8_t *spo2_pct);

uint16_t ppg_count(void);                       /* 当前缓冲样本数，调试用 */

#endif /* PPG_H_ */
