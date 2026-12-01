/*
 * ppg.c  —  从 MAX30102 的原始样本估算心率与血氧
 *
 * 采样率：25 Hz（100 Hz 经 SMP_AVE=4 平均后的 FIFO 输出率）
 * 缓冲  ：320 个样本 ≈ 12.8 秒
 *
 * 处理链：原始 → 5 点平滑 → 去慢漂移(高通) → 峰值检测 / RMS
 */

#include "ppg.h"
#include <math.h>
#include "max30102.h"
#include "log.h"

#define PPG_FS          25                     /* 实际 FIFO 输出率 */
#define PPG_BUF_LEN     320
#define PPG_MIN_LEN     150                    /* 6 秒才开始算，避免刚开始峰太少 */
#define PPG_KEEP        160
#define PPG_BLOCK       32

#define PPG_SMOOTH      2                      /* ±2 点平滑 */
#define PPG_HP_WIN      8                      /* ±8 点 ≈ 0.68 秒，刚好压住漂移又留下脉搏 */

#define PPG_MIN_PEAK_D  10                     /* 0.4 秒 → HR ≤ 150 */
#define PPG_MAX_PEAKS   24

static int32_t s_ir[PPG_BUF_LEN];
static int32_t s_red[PPG_BUF_LEN];
static float   s_ir_ac[PPG_BUF_LEN];           /* 平滑 + 高通后的交流分量 */
static float   s_red_ac[PPG_BUF_LEN];
static uint16_t s_n = 0;

void ppg_reset(void)
{
    s_n = 0;
}

uint16_t ppg_count(void)
{
    return s_n;
}

void ppg_sample(void)
{
    int32_t red[PPG_BLOCK], ir[PPG_BLOCK];
    uint8_t n = PPG_BLOCK;

    if (!max30102_read_fifo(red, ir, &n) || n == 0) return;
    if (n > PPG_BLOCK) n = PPG_BLOCK;

    for (uint8_t i = 0; i < n; i++) {
        if (s_n >= PPG_BUF_LEN) {
            for (uint16_t k = 0; k < PPG_KEEP; k++) {
                s_ir[k]  = s_ir[PPG_BUF_LEN - PPG_KEEP + k];
                s_red[k] = s_red[PPG_BUF_LEN - PPG_KEEP + k];
            }
            s_n = PPG_KEEP;
        }
        s_ir[s_n]  = ir[i];
        s_red[s_n] = red[i];
        s_n++;
    }
}

/* 平滑 + 去慢漂移，结果存进 s_*_ac（并返回各自的直流均值） */
static void preprocess(uint16_t n, float *dc_ir, float *dc_red)
{
    float sum_ir = 0, sum_red = 0;

    /* 1) 5 点平滑 */
    for (uint16_t i = 0; i < n; i++) {
        uint16_t lo = (i >= PPG_SMOOTH) ? (uint16_t)(i - PPG_SMOOTH) : 0;
        uint16_t hi = (uint16_t)(i + PPG_SMOOTH);
        if (hi >= n) hi = (uint16_t)(n - 1);

        float si = 0, sr = 0;
        for (uint16_t k = lo; k <= hi; k++) {
            si += (float)s_ir[k];
            sr += (float)s_red[k];
        }
        float inv = 1.0f / (float)(hi - lo + 1);

        s_ir_ac[i]  = si * inv;          /* 先存平滑值，下一步减掉均值 */
        s_red_ac[i] = sr * inv;
        sum_ir  += s_ir_ac[i];
        sum_red += s_red_ac[i];
    }

    *dc_ir  = sum_ir  / (float)n;
    *dc_red = sum_red / (float)n;

    /* 2) 高通：减去 1 秒滑动均值，去掉基线漂移 */
    static float tmp[PPG_BUF_LEN];

    for (uint16_t i = 0; i < n; i++) {
        uint16_t lo = (i >= PPG_HP_WIN) ? (uint16_t)(i - PPG_HP_WIN) : 0;
        uint16_t hi = (uint16_t)(i + PPG_HP_WIN);
        if (hi >= n) hi = (uint16_t)(n - 1);

        float s = 0;
        for (uint16_t k = lo; k <= hi; k++) s += s_ir_ac[k];
        tmp[i] = s / (float)(hi - lo + 1);
    }
    for (uint16_t i = 0; i < n; i++) s_ir_ac[i] -= tmp[i];

    for (uint16_t i = 0; i < n; i++) {
        uint16_t lo = (i >= PPG_HP_WIN) ? (uint16_t)(i - PPG_HP_WIN) : 0;
        uint16_t hi = (uint16_t)(i + PPG_HP_WIN);
        if (hi >= n) hi = (uint16_t)(n - 1);

        float s = 0;
        for (uint16_t k = lo; k <= hi; k++) s += s_red_ac[k];
        tmp[i] = s / (float)(hi - lo + 1);
    }
    for (uint16_t i = 0; i < n; i++) s_red_ac[i] -= tmp[i];
}

bool ppg_calc(uint8_t *hr_bpm, uint8_t *spo2_pct)
{
    if (s_n < PPG_MIN_LEN) {
        LOG("PPG: need %d, have %d\r\n", PPG_MIN_LEN, (int)s_n);
        return false;
    }

    uint16_t n = s_n;
    float dc_ir = 0, dc_red = 0;

    preprocess(n, &dc_ir, &dc_red);

    if (dc_ir < 1000.0f || dc_red < 1000.0f) {
        LOG("PPG: DC too low (%d/%d)\r\n", (int)dc_ir, (int)dc_red);
        return false;
    }

    /* ---- 交流分量（已去漂移） ---- */
    float rms_ir = 0, rms_red = 0;
    float max_ir = -1e9f, min_ir = 1e9f;

    for (uint16_t i = 0; i < n; i++) {
        rms_ir  += s_ir_ac[i]  * s_ir_ac[i];
        rms_red += s_red_ac[i] * s_red_ac[i];

        if (s_ir_ac[i] > max_ir) max_ir = s_ir_ac[i];
        if (s_ir_ac[i] < min_ir) min_ir = s_ir_ac[i];
    }

    rms_ir  = sqrtf(rms_ir  / (float)n);
    rms_red = sqrtf(rms_red / (float)n);
    float pp_ir = max_ir - min_ir;

    if (rms_ir < 3.0f) {
        LOG("PPG: AC too weak (rmsIR=%d)\r\n", (int)rms_ir);
        return false;
    }

    /* ---- 自相关找心率（优先取基频，避免 2 倍谐波歧义） ---- */
    const int lag_min = 8;      /* 0.32s → 187 bpm */
    const int lag_max = 43;     /* 1.72s → 35 bpm */
    const int lag_cnt = lag_max - lag_min + 1;

    float corr[lag_cnt];
    float best_corr = -1.0f;

    for (int k = 0; k < lag_cnt; k++) {
        int lag = lag_min + k;
        float num = 0, d1 = 0, d2 = 0;

        for (uint16_t i = 0; (int)(i + lag) < (int)n; i++) {
            float a = s_ir_ac[i];
            float b = s_ir_ac[i + lag];
            num += a * b;
            d1  += a * a;
            d2  += b * b;
        }

        corr[k] = (d1 < 1e-3f || d2 < 1e-3f) ? -1.0f : (num / sqrtf(d1 * d2));
        if (corr[k] > best_corr) best_corr = corr[k];
    }

    /* 在所有"接近最高分"的局部极大里，取最小的 lag（基频） */
    int best_lag = 0;
    float accept = best_corr * 0.90f;

    for (int k = 1; k + 1 < lag_cnt; k++) {
        if (corr[k] < accept) continue;
        if (corr[k] < corr[k - 1]) continue;
        if (corr[k] < corr[k + 1]) continue;
        best_lag = lag_min + k;
        break;
    }

    float hr = 0;
    if (best_lag > 0) hr = 60.0f * (float)PPG_FS / (float)best_lag;

    /* ---- 输出平滑：避免相邻两次跳变 ---- */
    static float hr_smooth = 0;
    if (hr_smooth <= 0) {
        hr_smooth = hr;
    } else if (hr > 0) {
        /* 与上次相差超过 25% 时缓慢跟随，否则快速跟随 */
        float diff = fabsf(hr - hr_smooth) / hr_smooth;
        hr_smooth += (diff > 0.25f ? 0.15f : 0.5f) * (hr - hr_smooth);
    }
    hr = hr_smooth;


    int mod = (int)(rms_ir * 1000.0f / dc_ir);   /* 调制深度，千分比 */


    LOG("PPG dbg: n=%d mod=%d rmsIR=%d rmsRED=%d corr=%d lag=%d hr=%d\r\n",
        (int)n, mod, (int)rms_ir, (int)rms_red,
        (int)(best_corr * 100.0f), best_lag, (int)hr);

    /* 相关性太低说明没有稳定周期，结果不可信 */
    if (best_lag == 0 || best_corr < 0.25f) return false;
    if (hr < 40.0f || hr > 150.0f) return false;

    /* ---- 血氧 ---- */
    float ratio = (rms_red / dc_red) / (rms_ir / dc_ir);
    float spo2 = 110.0f - 25.0f * ratio;

    if (spo2 > 100.0f) spo2 = 100.0f;
    if (spo2 < 70.0f)  spo2 = 70.0f;

    if (hr_bpm)   *hr_bpm   = (uint8_t)(hr + 0.5f);
    if (spo2_pct) *spo2_pct = (uint8_t)(spo2 + 0.5f);

    return true;
}
