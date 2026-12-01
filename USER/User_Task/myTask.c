/*
 * myTask.c  —  ST7796 320x480 + FT6336U 触摸
 */

#include "myTask.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include "main.h"
#include "log.h"
#include "sd/mysd.h"

extern RTC_HandleTypeDef hrtc;

/* ================= 屏幕与字体 ================= */
#define UI_W            320
#define UI_H            480

#define FONT_VALUE      (&lv_font_montserrat_28)
#define FONT_TEXT       (&lv_font_montserrat_14)

/* ================= 颜色 ================= */
#define COLOR_OK        lv_color_hex(0x00C853)
#define COLOR_WARN      lv_color_hex(0xFFB300)
#define COLOR_ALARM     lv_color_hex(0xD50000)
#define COLOR_DIM       lv_color_hex(0x757575)
#define COLOR_BG        lv_color_hex(0xF5F5F5)
#define COLOR_LINE      lv_color_hex(0xE0E0E0)

/* ================= 控件句柄 ================= */
static lv_obj_t * main_scr = NULL;      /* 主屏，永不删除 */
static lv_obj_t * page_env = NULL;      /* 环境页（AHT20），常驻不删 */

static lv_obj_t * bar;
static lv_obj_t * led;
static lv_obj_t * lbl_status;
static lv_obj_t * lbl_time;
static lv_obj_t * lbl_spo2;
static lv_obj_t * lbl_hr;
static lv_obj_t * lbl_rr;
static lv_obj_t * lbl_temp;             /* 体表温度（MLX90614，暂用模拟值） */

static lv_obj_t * lbl_env_temp;         /* 环境温度（AHT20） */
static lv_obj_t * lbl_env_humi;         /* 环境湿度（AHT20） */

static uint8_t g_level = 0;

/* ================= 心率血氧（MAX30102 + PPG） ================= */
static volatile uint8_t s_ppg_hr   = 0;
static volatile uint8_t s_ppg_spo2 = 0;
static volatile bool    s_ppg_vld  = false;

void ui_vitals_set(uint8_t hr, uint8_t spo2)
{
    s_ppg_hr   = hr;
    s_ppg_spo2 = spo2;
    s_ppg_vld  = true;
}

/* ================= 体表温度（MLX90614） ================= */
static volatile int16_t s_body_t10 = 0;
static volatile bool    s_body_vld = false;

void ui_temp_set(int16_t temp_x10)
{
    s_body_t10 = temp_x10;
    s_body_vld = true;
}


static void env_cb(lv_timer_t * t);

/* ================= LVGL 断言处理（lv_conf.h 里注册） ================= */
void lv_assert_failed(void)
{
    LOG("!!! LVGL ASSERT !!!\r\n");
    while (1) { }
}

/* ================= 状态条 ================= */
static void status_bar_create(lv_obj_t * scr)
{
    bar = lv_obj_create(scr);
    lv_obj_set_size(bar, UI_W, 48);
    lv_obj_set_pos(bar, 0, 0);
    lv_obj_set_style_radius(bar, 0, 0);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_set_style_pad_all(bar, 0, 0);
    lv_obj_set_style_bg_color(bar, COLOR_OK, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);

    led = lv_led_create(bar);
    lv_obj_set_size(led, 20, 20);
    lv_obj_set_pos(led, 14, 14);
    lv_led_set_color(led, lv_color_white());
    lv_led_on(led);

    lbl_status = lv_label_create(bar);
    lv_label_set_text(lbl_status, "NORMAL");
    lv_obj_set_style_text_font(lbl_status, FONT_TEXT, 0);
    lv_obj_set_style_text_color(lbl_status, lv_color_white(), 0);
    lv_obj_set_pos(lbl_status, 46, 16);

    lbl_time = lv_label_create(bar);
    lv_label_set_text(lbl_time, "--:--");
    lv_obj_set_style_text_font(lbl_time, FONT_TEXT, 0);
    lv_obj_set_style_text_color(lbl_time, lv_color_white(), 0);
    lv_obj_align(lbl_time, LV_ALIGN_TOP_RIGHT, -14, 16);
}

/* ================= 一行"名称 + 数值 + 单位" ================= */
static lv_obj_t * row_create(lv_obj_t * scr, const char * name,
                             const char * unit, int32_t y)
{
    lv_obj_t * n = lv_label_create(scr);
    lv_label_set_text(n, name);
    lv_obj_set_style_text_font(n, FONT_TEXT, 0);
    lv_obj_set_style_text_color(n, COLOR_DIM, 0);
    lv_obj_set_pos(n, 20, y + 12);

    lv_obj_t * v = lv_label_create(scr);
    lv_label_set_text(v, "--");
    lv_obj_set_style_text_font(v, FONT_VALUE, 0);
    lv_obj_set_style_text_color(v, lv_color_black(), 0);
    lv_obj_set_pos(v, 110, y);

    lv_obj_t * u = lv_label_create(scr);
    lv_label_set_text(u, unit);
    lv_obj_set_style_text_font(u, FONT_TEXT, 0);
    lv_obj_set_style_text_color(u, COLOR_DIM, 0);
    lv_obj_set_pos(u, 248, y + 12);

    return v;
}

/* ================= 页面切换防重入 ================= */
static uint32_t last_nav_tick = 0;

static bool nav_allowed(void)
{
    uint32_t now = lv_tick_get();
    if (now - last_nav_tick < 400) return false;
    last_nav_tick = now;
    return true;
}

/* ================= 返回主屏 ================= */
static void back_btn_cb(lv_event_t * e)
{
    if (!nav_allowed()) return;
    if (main_scr == NULL) return;

    /* 回主屏，同时删除当前页（临时页） */
    lv_screen_load_anim(main_scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);
}

/* 环境页是常驻页，返回时不删除 */
static void back_keep_cb(lv_event_t * e)
{
    if (!nav_allowed()) return;
    if (main_scr == NULL) return;

    lv_screen_load_anim(main_scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, false);
}

/* ================= 临时占位页（DETAIL / TREND） ================= */
static void make_todo_page(const char * text)
{
    lv_obj_t * prev = lv_screen_active();
    bool del_prev = (prev != main_scr);      /* 主屏不删，别的页切走即删 */

    lv_obj_t * page = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(page, COLOR_BG, 0);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(page, 0, 0);
    lv_obj_remove_flag(page, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t * l = lv_label_create(page);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, FONT_VALUE, 0);
    lv_obj_center(l);

    lv_obj_t * back = lv_button_create(page);
    lv_obj_set_size(back, 100, 50);
    lv_obj_align(back, LV_ALIGN_TOP_LEFT, 10, 10);
    lv_obj_add_event_cb(back, back_btn_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t * bl = lv_label_create(back);
    lv_label_set_text(bl, "BACK");
    lv_obj_set_style_text_font(bl, FONT_TEXT, 0);
    lv_obj_center(bl);

    /* 无动画：SPI 屏全屏动画太慢，容易堆积触摸事件 */
    lv_screen_load_anim(page, LV_SCR_LOAD_ANIM_NONE, 0, 0, del_prev);
}

static void detail_btn_cb(lv_event_t * e)
{
    if (!nav_allowed()) return;
    make_todo_page("DETAIL PAGE (TODO)");
}

static void trend_btn_cb(lv_event_t * e)
{
    if (!nav_allowed()) return;
    make_todo_page("TREND PAGE (TODO)");
}

/* ================= 环境页（AHT20） ================= */
static void env_page_open(void)
{
    if (page_env == NULL) {
        page_env = lv_obj_create(NULL);
        lv_obj_set_style_bg_color(page_env, COLOR_BG, 0);
        lv_obj_set_style_bg_opa(page_env, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_all(page_env, 0, 0);
        lv_obj_remove_flag(page_env, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t * title = lv_label_create(page_env);
        lv_label_set_text(title, "ENVIRONMENT (AHT20)");
        lv_obj_set_style_text_font(title, FONT_TEXT, 0);
        lv_obj_set_style_text_color(title, COLOR_DIM, 0);
        lv_obj_set_pos(title, 20, 70);

        lv_obj_t * n1 = lv_label_create(page_env);
        lv_label_set_text(n1, "TEMP");
        lv_obj_set_style_text_font(n1, FONT_TEXT, 0);
        lv_obj_set_style_text_color(n1, COLOR_DIM, 0);
        lv_obj_set_pos(n1, 20, 152);

        lbl_env_temp = lv_label_create(page_env);
        lv_label_set_text(lbl_env_temp, "--.-");
        lv_obj_set_style_text_font(lbl_env_temp, FONT_VALUE, 0);
        lv_obj_set_pos(lbl_env_temp, 110, 140);

        lv_obj_t * u1 = lv_label_create(page_env);
        lv_label_set_text(u1, "C");
        lv_obj_set_style_text_font(u1, FONT_TEXT, 0);
        lv_obj_set_style_text_color(u1, COLOR_DIM, 0);
        lv_obj_set_pos(u1, 248, 152);

        lv_obj_t * n2 = lv_label_create(page_env);
        lv_label_set_text(n2, "HUMI");
        lv_obj_set_style_text_font(n2, FONT_TEXT, 0);
        lv_obj_set_style_text_color(n2, COLOR_DIM, 0);
        lv_obj_set_pos(n2, 20, 262);

        lbl_env_humi = lv_label_create(page_env);
        lv_label_set_text(lbl_env_humi, "--.-");
        lv_obj_set_style_text_font(lbl_env_humi, FONT_VALUE, 0);
        lv_obj_set_pos(lbl_env_humi, 110, 250);

        lv_obj_t * u2 = lv_label_create(page_env);
        lv_label_set_text(u2, "%RH");
        lv_obj_set_style_text_font(u2, FONT_TEXT, 0);
        lv_obj_set_style_text_color(u2, COLOR_DIM, 0);
        lv_obj_set_pos(u2, 248, 262);

        lv_obj_t * back = lv_button_create(page_env);
        lv_obj_set_size(back, 100, 50);
        lv_obj_align(back, LV_ALIGN_TOP_LEFT, 10, 10);
        lv_obj_add_event_cb(back, back_keep_cb, LV_EVENT_CLICKED, NULL);

        lv_obj_t * bl = lv_label_create(back);
        lv_label_set_text(bl, "BACK");
        lv_obj_set_style_text_font(bl, FONT_TEXT, 0);
        lv_obj_center(bl);
    }

    bool del_prev = (lv_screen_active() != main_scr);
    lv_screen_load_anim(page_env, LV_SCR_LOAD_ANIM_NONE, 0, 0, del_prev);
}

static void env_btn_cb(lv_event_t * e)
{
    if (!nav_allowed()) return;
    env_page_open();
}

/* ================= 底部按钮（三个） ================= */
static void buttons_create(lv_obj_t * scr)
{
    const int32_t w = 96, h = 64, y = 402;
    const int32_t xs[3] = { 10, 112, 214 };
    const char * names[3] = { "DETAIL", "TREND", "ENV" };

    for (int i = 0; i < 3; i++) {
        lv_obj_t * b = lv_button_create(scr);
        lv_obj_set_size(b, w, h);
        lv_obj_set_pos(b, xs[i], y);

        if (i == 0)      lv_obj_add_event_cb(b, detail_btn_cb, LV_EVENT_CLICKED, NULL);
        else if (i == 1) lv_obj_add_event_cb(b, trend_btn_cb,  LV_EVENT_CLICKED, NULL);
        else             lv_obj_add_event_cb(b, env_btn_cb,    LV_EVENT_CLICKED, NULL);

        lv_obj_t * t = lv_label_create(b);
        lv_label_set_text(t, names[i]);
        lv_obj_set_style_text_font(t, FONT_TEXT, 0);
        lv_obj_center(t);
    }
}

/* ================= 时钟 ================= */
static void clock_cb(lv_timer_t * t)
{
    RTC_TimeTypeDef sTime;
    RTC_DateTypeDef sDate;

    HAL_RTC_GetTime(&hrtc, &sTime, RTC_FORMAT_BIN);
    HAL_RTC_GetDate(&hrtc, &sDate, RTC_FORMAT_BIN);

    lv_label_set_text_fmt(lbl_time, "%02d:%02d", sTime.Hours, sTime.Minutes);
}

/* ================= 假数据（接传感器后删除） ================= */
/* ================= 定时刷新主界面（真实数据） ================= */
static void vitals_cb(lv_timer_t * t)
{
    if (!s_ppg_vld) return;             /* 还没测到有效心率血氧 */

    vitals_t v;
    v.hr       = s_ppg_hr;
    v.spo2     = s_ppg_spo2;
    v.temp     = s_body_vld ? ((float)s_body_t10 / 10.0f) : 0.0f;   /* MLX90614 体表温度 */
    v.rr       = 0;                     /* 呼吸：暂无传感器 */
    v.humi_x10 = 0;
    v.level    = 0;

    ui_update(&v);

    if (log_q != NULL) {
        osMessageQueuePut(log_q, &v, 0, 0);   /* 投递给写卡任务，满了就丢 */
    }
}
/* ================= 初始化 ================= */
void ui_init(void)
{
    main_scr = lv_screen_active();

    lv_obj_set_style_bg_color(main_scr, COLOR_BG, 0);
    lv_obj_set_style_bg_opa(main_scr, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(main_scr, 0, 0);
    lv_obj_set_style_border_width(main_scr, 0, 0);
    lv_obj_remove_flag(main_scr, LV_OBJ_FLAG_SCROLLABLE);

    status_bar_create(main_scr);

    lbl_spo2 = row_create(main_scr, "SpO2", "%",    60);
    lbl_hr   = row_create(main_scr, "HR",   "bpm", 134);

    lv_obj_t * line = lv_obj_create(main_scr);
    lv_obj_set_size(line, 280, 2);
    lv_obj_set_pos(line, 20, 196);
    lv_obj_set_style_bg_color(line, COLOR_LINE, 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(line, 0, 0);

    lbl_rr   = row_create(main_scr, "RR",   "/min", 208);
    lbl_temp = row_create(main_scr, "SKIN", "C",    278);   /* 红外体表温度；核心体温待接触式传感器 */

    buttons_create(main_scr);


    lv_timer_create(vitals_cb, 500, NULL);
    lv_timer_create(clock_cb, 1000, NULL);
    lv_timer_create(env_cb,   1000, NULL);
}


/* ================= 环境温湿度（AHT20） ================= */
static volatile int16_t  s_env_t10 = 0;
static volatile uint16_t s_env_h10 = 0;
static volatile bool     s_env_vld = false;

/* 其他任务调用：只写变量，不碰控件 */
void ui_env_set(int16_t temp_x10, uint16_t humi_x10)
{
    s_env_t10 = temp_x10;
    s_env_h10 = humi_x10;
    s_env_vld = true;
}

/* LVGL 任务内刷新（只刷环境页） */
static void env_cb(lv_timer_t * t)
{
    if (!s_env_vld || lbl_env_temp == NULL) return;

    int16_t  ti = s_env_t10;
    uint16_t hu = s_env_h10;

    lv_label_set_text_fmt(lbl_env_temp, "%d.%d", ti / 10, (ti < 0 ? -ti : ti) % 10);
    lv_label_set_text_fmt(lbl_env_humi, "%d.%d", hu / 10, hu % 10);
}

/* ================= 切屏判断 ================= */
static bool ui_is_main_active(void)
{
    return lv_screen_active() == main_scr;
}

/* ================= 更新主界面 ================= */
void ui_update(const vitals_t * v)
{
    if (v == NULL) return;

    g_level = v->level;

    if (ui_is_main_active()) {
        if (v->spo2) lv_label_set_text_fmt(lbl_spo2, "%d", v->spo2);
        else         lv_label_set_text(lbl_spo2, "--");

        if (v->hr)   lv_label_set_text_fmt(lbl_hr, "%d", v->hr);
        else         lv_label_set_text(lbl_hr, "--");

        if (v->rr)   lv_label_set_text_fmt(lbl_rr, "%d", v->rr);
        else         lv_label_set_text(lbl_rr, "--");

        if (v->temp > 20.0f) {
            int t10 = (int)(v->temp * 10.0f + 0.5f);
            lv_label_set_text_fmt(lbl_temp, "%d.%d", t10 / 10, t10 % 10);
            lv_obj_set_style_text_color(lbl_temp,
                (t10 > 375) ? COLOR_ALARM : lv_color_black(), 0);
        } else {
            lv_label_set_text(lbl_temp, "--");
            lv_obj_set_style_text_color(lbl_temp, lv_color_black(), 0);
        }

        lv_obj_set_style_text_color(lbl_spo2,
            (v->spo2 && v->spo2 < 92) ? COLOR_ALARM : lv_color_black(), 0);
        lv_obj_set_style_text_color(lbl_hr,
            (v->hr && (v->hr > 120 || v->hr < 50)) ? COLOR_ALARM : lv_color_black(), 0);
    }

    lv_color_t c;
    const char * txt;

    switch (g_level) {
    case 2:  c = COLOR_ALARM; txt = "ALARM";   break;
    case 1:  c = COLOR_WARN;  txt = "WARNING"; break;
    default: c = COLOR_OK;    txt = "NORMAL";  break;
    }

    lv_obj_set_style_bg_color(bar, c, 0);
    lv_label_set_text(lbl_status, txt);
}
