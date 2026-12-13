/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "usb_device.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <math.h>
#include <stdio.h>

#include "acquisition.h"
#include "board_control.h"
#include "dds_board.h"
#include "dds.h"
#include "fault_diag.h"
#include "host_link.h"
#include "key.h"
#include "measurement.h"
#include "signal_analysis.h"
#include "ui.h"
#include "uart_stream.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
ADC_HandleTypeDef hadc1;
DMA_HandleTypeDef hdma_adc1;

SPI_HandleTypeDef hspi2;

TIM_HandleTypeDef htim6;

/* USER CODE BEGIN PV */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_DMA_Init(void);
static void MX_TIM6_Init(void);
static void MX_ADC1_Init(void);
static void MX_SPI2_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* 上位机按键测试模式：记录 KEY1 短按间隔，TFT 与 @CLICK 同步显示。 */
static bool app_click_test_active;
static bool app_click_have_last;
static bool app_click_last_ok;
static uint32_t app_click_last_ms;
static uint32_t app_click_last_interval_ms;
static uint32_t app_click_count;

/* 状态 / 模式文本和 @STATUS 组装放在 USER CODE 块里，重新生成不会覆盖。 */
static const char *app_measurement_state_text(measurement_state_t state)
{
  switch (state) {
  case MEASUREMENT_IDLE:
    return "IDLE";
  case MEASUREMENT_SET_FREQ:
    return "SET_FREQ";
  case MEASUREMENT_SETTLE:
    return "SETTLE";
  case MEASUREMENT_ACQUIRE:
    return "ACQUIRE";
  case MEASUREMENT_ANALYZE:
    return "ANALYZE";
  case MEASUREMENT_STORE:
    return "STORE";
  case MEASUREMENT_REPORT:
    return "REPORT";
  case MEASUREMENT_ERROR:
    return "ERROR";
  default:
    return "UNKNOWN";
  }
}

static const char *app_measurement_mode_text(measurement_mode_t mode)
{
  switch (mode) {
  case MEASUREMENT_MODE_RIN:
    return "RIN";
  case MEASUREMENT_MODE_ROUT:
    return "ROUT";
  case MEASUREMENT_MODE_SWEEP:
  default:
    return "SWEEP";
  }
}

static const char *app_measurement_mode_text_zh(measurement_mode_t mode)
{
  switch (mode) {
  case MEASUREMENT_MODE_RIN:
    return "输入电阻";
  case MEASUREMENT_MODE_ROUT:
    return "输出电阻";
  case MEASUREMENT_MODE_SWEEP:
  default:
    return "扫频";
  }
}

/* 错误码、LCD 上的简要原因和最多五行排查提示；code 同时用于 @STATUS。 */
typedef struct {
  const char *code;
  const char *reason;
  const char *hint1;
  const char *hint2;
  const char *hint3;
  const char *hint4;
  const char *hint5;
} app_error_text_t;

static const app_error_text_t *app_measurement_error_text(measurement_error_t error)
{
  static const app_error_text_t texts[] = {
      [MEASUREMENT_ERROR_NONE] = {"NONE", "未知错误", "重新上电重试",
                                  "检查接线", "检查供电", "检查保险丝", ""},
      [MEASUREMENT_ERROR_DDS] = {"DDS", "DDS 未就绪", "检查 AD9959 接线",
                                 "检查 P3 5V/地", "检查 PD0-PD4",
                                 "检查参考时钟", "检查 IO UPDATE"},
      [MEASUREMENT_ERROR_ACQ] = {"ACQ", "ADC/DMA 启动失败",
                                 "检查 ADC 时钟/DMA", "重新上电重试",
                                 "检查 3V3 供电", "检查 TIM6 触发",
                                 "检查 DMA1 CH1"},
      [MEASUREMENT_ERROR_TIMEOUT] = {"TIMEOUT", "采集超时",
                                     "检查 ADC/DMA 时钟", "检查输入信号",
                                     "重新上电重试", "降低下限频率",
                                     "检查 DDS 输出"},
      [MEASUREMENT_ERROR_SIGNAL] = {"SIGNAL", "无输入信号",
                                    "检查 CH1/CH2 接线", "检查 DDS 输出",
                                    "输入太小", "检查前端/后端开关",
                                    "检查衰减器"},
      [MEASUREMENT_ERROR_RANGE] = {"RANGE", "扫频范围非法",
                                   "检查 FMIN/FMAX", "检查点数",
                                   "重新构建或复位", "FMIN 必须小于 FMAX",
                                   "检查 measurement.h"},
  };

  const unsigned index = (unsigned)error;
  const unsigned count = (unsigned)(sizeof(texts) / sizeof(texts[0]));
  return (index < count) ? &texts[index] : &texts[MEASUREMENT_ERROR_NONE];
}

/* 只把物理上可能、且能放进 uint32 的电阻值上报；其余一律 0。 */
static uint32_t app_resistance_ohm_u32(float ohm)
{
  return ((ohm > 0.0f) && (ohm < 1.0e9f)) ? (uint32_t)ohm : 0U;
}

/** @brief 记录测试模式内的一次短按，并同步 LCD 与上位机。 */
static void app_click_test_note_click(void)
{
  const uint32_t now_ms = HAL_GetTick();
  const bool have_previous = app_click_have_last;
  uint32_t interval_ms = 0U;
  bool pass = false;

  if (have_previous) {
    interval_ms = now_ms - app_click_last_ms;
    pass = (interval_ms <= key_double_click_ms());
  }

  app_click_last_ms = now_ms;
  app_click_have_last = true;
  app_click_last_interval_ms = interval_ms;
  app_click_last_ok = pass;
  app_click_count++;

  ui_show_click_test(key_double_click_ms(), interval_ms, have_previous, pass,
                     app_click_count);
  host_link_send_click(interval_ms, key_double_click_ms(), pass ? 1U : 0U,
                       app_click_count, have_previous ? 0U : 1U);
}

/** @brief 双击阈值变化后，用新阈值重画测试页（不改变已记录的间隔）。 */
static void app_click_test_refresh(void)
{
  app_click_last_ok = app_click_have_last &&
                      (app_click_last_interval_ms <= key_double_click_ms());
  ui_show_click_test(key_double_click_ms(), app_click_last_interval_ms,
                     app_click_have_last, app_click_last_ok, app_click_count);
}

/* ---- F 命令：RIN -> ROUT -> 快扫 -> 故障模板分类 ---------------------- */
#define APP_DIAG_POINTS     31u
#define APP_DIAG_SETTLE_MS  5u

typedef enum {
  APP_DIAG_IDLE = 0,
  APP_DIAG_RIN,
  APP_DIAG_ROUT,
  APP_DIAG_SWEEP,
  APP_KEY_RIN,
  APP_KEY_ROUT
} app_diag_step_t;

static app_diag_step_t app_diag_step;
static measurement_sweep_config_t app_diag_saved_config;
static bool app_diag_config_saved;
static fault_diag_features_t app_diag_baseline;
static bool app_diag_baseline_valid;
static fault_diag_point_t app_diag_points[MEASUREMENT_MAX_POINTS];

static void app_send_status(void);

static void app_show_capture(const acq_frame_t *frame)
{
  sa_result_t result;
  sa_channels_analyse(frame, &result);
  ui_show_result(&result);
  (void)uart_stream_send_frame(frame);
}

static uint32_t app_freq_hz_u32(float hz)
{
  return ((hz > 0.0f) && (hz < 1.0e9f)) ? (uint32_t)(hz + 0.5f) : 0U;
}

/** @brief 恢复 F 命令前的扫频配置；测量仍在推进时留到下一次再恢复。 */
static void app_diag_restore_config(void)
{
  if (app_diag_config_saved && !measurement_is_active()) {
    if (measurement_set_sweep_config(&app_diag_saved_config)) {
      app_diag_config_saved = false;
    }
  }
}

/** @brief 中止诊断序列；调用方负责先 measurement_abort()。 */
static void app_diag_cancel(void)
{
  app_diag_step = APP_DIAG_IDLE;
  app_diag_restore_config();
}

/** @brief 启动 F 诊断：保存用户配置，换 31 点/5 ms 快扫，先测 Rin。 */
static bool app_diag_begin(void)
{
  if ((app_diag_step != APP_DIAG_IDLE) ||
      (measurement_state() != MEASUREMENT_IDLE) || app_click_test_active) {
    return false;
  }

  app_diag_saved_config = measurement_sweep_config();
  const measurement_sweep_config_t fast = {
      .f_min_hz = 100u,   /* 诊断沿用模板频段，避免 2 Hz 长帧占用 2 s 预算。 */
      .f_max_hz = 250000u,
      .points = APP_DIAG_POINTS,
      .settle_ms = APP_DIAG_SETTLE_MS,
  };
  if (!measurement_set_sweep_config(&fast)) {
    return false;
  }
  app_diag_config_saved = true;

  if (!measurement_start_mode(MEASUREMENT_MODE_RIN)) {
    app_diag_restore_config();
    return false;
  }
  app_diag_step = APP_DIAG_RIN;
  return true;
}

/** @brief 把诊断结果同时送到 USB 和 TFT。 */
static void app_diag_report_result(const fault_diag_result_t *result)
{
  const fault_diag_features_t *f = &result->features;

  host_link_fault_t message = {
      .code = fault_diag_code(result->code),
      .runner_up = fault_diag_code(result->runner_up),
      .confidence = result->confidence,
      .runner_up_confidence = result->runner_up_confidence,
      .flags = result->flags,
      .rin_ohm = app_resistance_ohm_u32(f->rin_ohm),
      .rout_ohm = app_resistance_ohm_u32(f->rout_ohm),
      .gain_mid_cdb = (int32_t)lroundf(f->gain_mid_db * 100.0f),
      .low_shape_cdb = (int32_t)lroundf(f->low_shape_db * 100.0f),
      .hf_droop_cdb = (int32_t)lroundf(f->hf_droop_db * 100.0f),
      .f_low_hz = app_freq_hz_u32(f->f_low_hz),
      .f_high_hz = app_freq_hz_u32(f->f_high_hz),
  };
  host_link_send_fault(&message);

  ui_fault_view_t view = {
      .label = fault_diag_label_zh(result->code),
      .alt_label = fault_diag_label_zh(result->runner_up),
      .confidence = result->confidence,
      .alt_confidence = result->runner_up_confidence,
      .rin_ohm = message.rin_ohm,
      .rout_ohm = message.rout_ohm,
      .gain_mid_db = f->gain_mid_db,
      .low_shape_db = f->low_shape_db,
      .hf_droop_db = f->hf_droop_db,
      .ambiguous = (result->flags & FAULT_FLAG_AMBIGUOUS) != 0U,
      .c1_unobservable =
          (result->flags & FAULT_FLAG_C1_DOUBLE_UNOBSERVABLE) != 0U,
  };
  ui_show_fault(&view);
}

/**
 * @brief 诊断序列的 REPORT 处理：推进 RIN -> ROUT -> SWEEP，最后分类。
 * @retval true  本次 REPORT 已被诊断序列消费（已 ack）
 * @retval false 当前不在诊断序列
 */
static bool app_diag_handle_report(void)
{
  if (app_diag_step == APP_DIAG_IDLE) {
    return false;
  }

  if (app_diag_step == APP_KEY_RIN || app_diag_step == APP_KEY_ROUT) {
    app_send_status();
    measurement_ack();
    if (app_diag_step == APP_KEY_RIN) {
      app_diag_step = APP_KEY_ROUT;
      if (!measurement_start_mode(MEASUREMENT_MODE_ROUT)) {
        app_diag_cancel();
        host_link_send_error("ROUT");
      }
    } else {
      char line[48];
      (void)snprintf(line, sizeof(line), "Ri %lu Ro %lu Ohm",
                     (unsigned long)app_resistance_ohm_u32(measurement_input_resistance_ohm()),
                     (unsigned long)app_resistance_ohm_u32(measurement_output_resistance_ohm()));
      ui_show_text(line);
      app_diag_step = APP_DIAG_IDLE;
    }
    return true;
  }

  measurement_ack();

  if (app_diag_step == APP_DIAG_RIN) {
    app_diag_step = APP_DIAG_ROUT;
    if (!measurement_start_mode(MEASUREMENT_MODE_ROUT)) {
      app_diag_cancel();
      host_link_send_error("ROUT");
    }
    return true;
  }

  if (app_diag_step == APP_DIAG_ROUT) {
    app_diag_step = APP_DIAG_SWEEP;
    if (!measurement_start()) {
      app_diag_cancel();
      host_link_send_error("SWEEP");
    }
    return true;
  }

  /* SWEEP 完成：先把曲线发给上位机（Bode 图仍可用），再做模板分类。 */
  const uint32_t count = measurement_point_count();
  const measurement_point_t *points = measurement_points();
  uint32_t point_count = 0U;
  if ((points != NULL) && (count <= MEASUREMENT_MAX_POINTS)) {
    for (uint32_t i = 0U; i < count; i++) {
      if (!isfinite(points[i].gain_db)) {
        continue;
      }
      app_diag_points[point_count].freq_hz = points[i].freq_hz;
      app_diag_points[point_count].gain_db = points[i].gain_db;
      point_count++;
    }
    (void)uart_stream_send_sweep_csv(points, count);
  }

  fault_diag_input_t input = {
      .rin_ohm = measurement_input_resistance_ohm(),
      .rout_ohm = measurement_output_resistance_ohm(),
      .points = app_diag_points,
      .point_count = point_count,
  };
  fault_diag_result_t result;
  if (fault_diag_run(&input,
                     app_diag_baseline_valid ? &app_diag_baseline : NULL,
                     &result)) {
    if (result.code == FAULT_NONE) {
      app_diag_baseline = result.features;
      app_diag_baseline_valid = true;
    }
    app_diag_report_result(&result);
  } else {
    host_link_send_error("NODATA");
    ui_show_text("诊断无数据");
  }

  app_diag_step = APP_DIAG_IDLE;
  app_diag_restore_config();
  app_send_status();
  return true;
}

static void app_send_status(void)
{
  const float cutoff = measurement_cutoff_hz();
  const uint32_t cutoff_hz =
      ((cutoff > 0.0f) && (cutoff < 1.0e9f)) ? (uint32_t)cutoff : 0U;
  const app_error_text_t *error_text = app_measurement_error_text(measurement_error());
  const measurement_sweep_config_t config = measurement_sweep_config();

  host_link_status_t status = {
      .state = app_measurement_state_text(measurement_state()),
      .mode = app_measurement_mode_text(measurement_mode()),
      .error = error_text->code,
      .points = measurement_point_count(),
      .target = measurement_target_count(),
      .cutoff_hz = cutoff_hz,
      .rin_ohm = app_resistance_ohm_u32(measurement_input_resistance_ohm()),
      .rout_ohm = app_resistance_ohm_u32(measurement_output_resistance_ohm()),
      .f_min_hz = config.f_min_hz,
      .f_max_hz = config.f_max_hz,
      .config_points = config.points,
      .settle_ms = config.settle_ms,
      .double_click_ms = key_double_click_ms(),
      .click_test = app_click_test_active ? 1U : 0U,
      .continuous = measurement_continuous() ? 1U : 0U,
  };

  host_link_send_status(&status);
}

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_TIM6_Init();
  MX_ADC1_Init();
  MX_USB_Device_Init();
  MX_SPI2_Init();
  /* USER CODE BEGIN 2 */
  /* acq_start_period 在 ADC DMA 就绪后启动 TIM6。 */
  acq_init();
  uart_stream_init();
  ui_init();
  key_init();
  measurement_init();
  (void)dds_board_init();   /* PD0-PD4 位翻转；失败时返回 false，不阻塞软件四 */
  board_control_init();     /* FE 旁路、BE 断开，作为所有测量的默认态 */
  host_link_init();
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    static uint32_t last_heartbeat_ms;
    static uint32_t last_progress_ms;
    static uint32_t last_progress_count;
    static measurement_state_t last_reported_state = MEASUREMENT_IDLE;
    static uint32_t last_bode_click_ms;
    static uint32_t click_suppress_until_ms;
    static bool bode_click_seen;

    const uint32_t now_ms = HAL_GetTick();

    /* 离开 Bode 页后清掉连点状态，避免下次进入时把首击误判成双击。 */
    if (!ui_bode_active()) {
      bode_click_seen = false;
    }

    /* 板载红灯 500 ms 心跳；不用 TIM6 中断，避免 400 kHz 回调拖慢采集。 */
    if ((now_ms - last_heartbeat_ms) >= 500U) {
      last_heartbeat_ms = now_ms;
      XPULSE_LED_R_TOGGLE();
    }

    /* KEY1（PB8/BOOT0）：短按单次采集，长按启动/中止扫频。
     * Bode 页内：短按移动光标，双击退出回摘要，长按切换高亮曲线。
     * 上位机 T 1 进入按键测试后，短按只测间隔，长按退出测试。 */
    const key_event_t key_event = key_poll();
    if (app_click_test_active) {
      if (key_event == KEY_EVENT_ACQUIRE) {
        app_click_test_note_click();
      } else if (key_event == KEY_EVENT_SWEEP) {
        app_click_test_active = false;
        ui_show_home();
        app_send_status();
      }
    } else if (key_event == KEY_EVENT_ACQUIRE) {
      if (ui_bode_active()) {
        if (bode_click_seen &&
            ((now_ms - last_bode_click_ms) <= key_double_click_ms())) {
          /* 连点第二下：退出 Bode 页，回到扫频摘要。 */
          ui_show_sweep_summary(measurement_mid_gain_db(), measurement_cutoff_hz(),
                                measurement_point_count());
          bode_click_seen = false;
          /* 忽略紧随双击的第三下，避免误触发一次单次采集。 */
          click_suppress_until_ms = now_ms + key_double_click_ms();
        } else {
          ui_bode_cursor_next();
          last_bode_click_ms = now_ms;
          bode_click_seen = true;
        }
      } else if (app_diag_step != APP_DIAG_IDLE) {
        /* 诊断序列进行中，短按不插入单次采集。 */
      } else if (ui_fault_active()) {
        /* 故障页短按不触发采集；长按返回首屏。 */
      } else if ((int32_t)(now_ms - click_suppress_until_ms) < 0) {
        /* 双击退出后的余波：本次短按忽略。 */
      } else if (measurement_state() == MEASUREMENT_IDLE) {
        if (dds_board_is_ready()) {
          if (measurement_start_capture(app_show_capture)) {
            app_diag_step = APP_KEY_RIN;
          }
        } else if (acq_start() == ACQ_ERROR) {
          acq_reset();
          ui_show_text("采集错误");
        }
      }
    } else if (key_event == KEY_EVENT_SWEEP) {
      if (app_diag_step != APP_DIAG_IDLE) {
        measurement_abort();
        app_diag_cancel();
        ui_show_home();
        app_send_status();
      } else if (ui_fault_active()) {
        ui_show_home();
      } else if (ui_bode_active()) {
        ui_bode_toggle_highlight();
      } else {
        ui_bode_leave();
        if (measurement_is_active()) {
          measurement_abort();
          ui_show_text("扫频中止");
        } else if (dds_board_is_ready()) {
          if (measurement_start()) {
            ui_show_text("扫频开始");
          } else {
            ui_show_text("扫频错误");
          }
        } else {
          ui_show_text("DDS 未就绪");
        }
      }
    }

    /* 扫频状态机非阻塞推进；采集帧由它自己取走，主循环不再重复消费。 */
    measurement_poll();

    /* 上位机命令通道：USB CDC 收到的一行命令在这里顺序执行，与按键、扫频
     * 状态机同在主循环里串行；ISR 只负责把字节放进 host_link 环形缓冲。 */
    switch (host_link_poll()) {
    case CAPTURE:
      /* 只有测量空闲时才允许启动单次采集，避免和扫频抢同一帧数据。 */
      if ((measurement_state() != MEASUREMENT_IDLE) ||
          (app_diag_step != APP_DIAG_IDLE)) {
        host_link_send_error("BUSY");
      } else {
        ui_bode_leave();
        const acq_status_t status = acq_start();
        if (status == ACQ_OK) {
          host_link_send_ok("C");
        } else if (status == ACQ_BUSY) {
          host_link_send_error("BUSY");
        } else {
          host_link_send_error("ACQ");
        }
      }
      break;
    case SWEEP:
      if (measurement_is_active() || (app_diag_step != APP_DIAG_IDLE)) {
        host_link_send_error("BUSY");
      } else if (!dds_board_is_ready()) {
        host_link_send_error("DDS");
      } else if (measurement_start()) {
        ui_bode_leave();
        host_link_send_ok("S");
      } else {
        host_link_send_error("SWEEP");
      }
      break;
    case LOOP:
      if (measurement_is_active() || (app_diag_step != APP_DIAG_IDLE)) {
        host_link_send_error("BUSY");
      } else if (!dds_board_is_ready()) {
        host_link_send_error("DDS");
      } else if (measurement_start_loop()) {
        ui_bode_leave();
        host_link_send_ok("L");
      } else {
        host_link_send_error("SWEEP");
      }
      break;
    case RIN:
      if (measurement_is_active() || (app_diag_step != APP_DIAG_IDLE)) {
        host_link_send_error("BUSY");
      } else if (!dds_board_is_ready()) {
        host_link_send_error("DDS");
      } else if (measurement_start_mode(MEASUREMENT_MODE_RIN)) {
        ui_bode_leave();
        host_link_send_ok("R");
      } else {
        host_link_send_error("RIN");
      }
      break;
    case ROUT:
      if (measurement_is_active() || (app_diag_step != APP_DIAG_IDLE)) {
        host_link_send_error("BUSY");
      } else if (!dds_board_is_ready()) {
        host_link_send_error("DDS");
      } else if (measurement_start_mode(MEASUREMENT_MODE_ROUT)) {
        ui_bode_leave();
        host_link_send_ok("O");
      } else {
        host_link_send_error("ROUT");
      }
      break;
    case DIAGNOSE:
      if (app_diag_step != APP_DIAG_IDLE ||
          (measurement_state() != MEASUREMENT_IDLE) || app_click_test_active) {
        host_link_send_error("BUSY");
      } else if (!dds_board_is_ready()) {
        host_link_send_error("DDS");
      } else if (app_diag_begin()) {
        host_link_send_ok("F");
      } else {
        host_link_send_error("RANGE");
      }
      break;
    case DDS_HOLD: {
      /* 调试命令：把 CH0 保持在指定频率/幅度，便于示波器单独确认 DDS 音调。
       * 不启动采集，也不改扫频配置；后续 S/L/R/O/F 会按测量流程覆盖输出。 */
      uint32_t freq_hz = 0U;
      uint32_t asf = 0U;
      if (!host_link_get_arg_u32(0U, &freq_hz) ||
          !host_link_get_arg_u32(1U, &asf) || (freq_hz == 0U) ||
          (asf > DDS_ASF_MAX)) {
        host_link_send_error("ARG");
      } else if (measurement_is_active() || (app_diag_step != APP_DIAG_IDLE)) {
        host_link_send_error("BUSY");
      } else if (!dds_board_is_ready()) {
        host_link_send_error("DDS");
      } else if (freq_hz > (dds_sysclk_hz() / 2U)) {
        host_link_send_error("ARG");
      } else if (!dds_set_enabled_frequency(freq_hz) ||
                 !dds_set_enabled_amplitude((uint16_t)asf)) {
        host_link_send_error("DDS");
      } else {
        host_link_send_ok("K");
      }
      break;
    }
    case ABORT:
      ui_bode_leave();
      measurement_abort();
      acq_reset();
      app_diag_cancel();
      host_link_send_ok("A");
      break;
    case STATUS:
      app_send_status();
      break;
    case SWEEP_CONFIG: {
      host_link_sweep_config_t incoming;
      measurement_sweep_config_t config;
      if (!host_link_get_sweep_config(&incoming)) {
        host_link_send_error("ARG");
        break;
      }
      config.f_min_hz = incoming.f_min_hz;
      config.f_max_hz = incoming.f_max_hz;
      config.points = incoming.points;
      config.settle_ms = incoming.settle_ms;
      if (measurement_is_active() || (app_diag_step != APP_DIAG_IDLE)) {
        host_link_send_error("BUSY");
      } else if (!measurement_set_sweep_config(&config)) {
        host_link_send_error("RANGE");
      } else {
        host_link_send_ok("W");
        app_send_status();
      }
      break;
    }
    case DOUBLE_CLICK: {
      uint32_t value = 0U;
      if (!host_link_get_arg_u32(0U, &value) ||
          (value < KEY_DOUBLE_CLICK_MIN_MS) || (value > KEY_DOUBLE_CLICK_MAX_MS)) {
        host_link_send_error("ARG");
        break;
      }
      key_set_double_click_ms(value);
      if (app_click_test_active) {
        app_click_test_refresh();
      }
      host_link_send_ok("D");
      app_send_status();
      break;
    }
    case CLICK_TEST: {
      uint32_t value = 0U;
      if (!host_link_get_arg_u32(0U, &value) || (value > 1U)) {
        host_link_send_error("ARG");
        break;
      }
      if (value != 0U) {
        if (measurement_is_active() || (app_diag_step != APP_DIAG_IDLE)) {
          host_link_send_error("BUSY");
          break;
        }
        app_click_test_active = true;
        app_click_have_last = false;
        app_click_last_ok = false;
        app_click_last_interval_ms = 0U;
        app_click_count = 0U;
        ui_show_click_test(key_double_click_ms(), 0U, false, false, 0U);
      } else {
        app_click_test_active = false;
        ui_show_home();
      }
      host_link_send_ok("T");
      app_send_status();
      break;
    }
    case BAD_ARG:
      host_link_send_error("ARG");
      break;
    case VERSION:
      host_link_send_version("2019d/2");
      break;
    case UNKNOWN:
      host_link_send_error("CMD");
      break;
    case NONE:
    default:
      break;
    }

    const uint32_t progress_count = measurement_point_count();
    /* 扫频进度最多 10 Hz 刷新一次：原先“点数一变就画”会让中间三行
     * 以几十 Hz 跳动，肉眼看就是闪动；100 ms 节流后数字可读且不闪。 */
    if ((measurement_mode() == MEASUREMENT_MODE_SWEEP) && measurement_is_active() &&
        (progress_count != last_progress_count) &&
        ((now_ms - last_progress_ms) >= 100U)) {
      last_progress_ms = now_ms;
      last_progress_count = progress_count;
      ui_show_sweep_progress(progress_count, measurement_target_count(),
                             measurement_current_freq_hz());
    }

    const measurement_state_t ui_state = measurement_state();
    if (ui_state == MEASUREMENT_REPORT) {
      if (app_diag_handle_report()) {
        /* F 诊断序列已消费本次 REPORT 并推进到 RIN/ROUT/SWEEP 的下一步。 */
      } else {
        if (measurement_mode() == MEASUREMENT_MODE_SWEEP) {
          /* 有效点足够时直接进入 Bode 页（含淡色拟合曲线）；否则退回数值摘要。 */
          if (!ui_show_sweep_bode(measurement_points(), progress_count,
                                  measurement_mid_gain_db(),
                                  measurement_cutoff_hz())) {
            ui_show_sweep_summary(measurement_mid_gain_db(),
                                  measurement_cutoff_hz(), progress_count);
          }
          (void)uart_stream_send_sweep_csv(measurement_points(), progress_count);
        } else {
          ui_show_text((measurement_mode() == MEASUREMENT_MODE_RIN) ? "输入电阻完成"
                                                                    : "输出电阻完成");
        }

        /* REPORT / ERROR 时主动上报一次完整状态，上位机不用轮询；
         * last_reported_state 防止同一状态每轮重复发送，回到 IDLE 后重置。
         * 持续扫频每轮都发一次 REPORT，必须每轮都上报，不能只发第一次。 */
        if (measurement_continuous() ||
            (last_reported_state != MEASUREMENT_REPORT)) {
          last_reported_state = MEASUREMENT_REPORT;
          app_send_status();
        }
        measurement_ack();
      }
    } else if (ui_state == MEASUREMENT_ERROR) {
      const bool key_error = app_diag_step == APP_KEY_RIN || app_diag_step == APP_KEY_ROUT;
      const bool diag_error = (app_diag_step != APP_DIAG_IDLE);
      if (diag_error) {
        app_diag_cancel();
      }
      const app_error_text_t *error_text =
          app_measurement_error_text(measurement_error());
      char title[24];
      (void)snprintf(title, sizeof(title), "%s错误",
                     app_measurement_mode_text_zh(measurement_mode()));
      ui_show_error(title, error_text->reason, error_text->hint1, error_text->hint2,
                    error_text->hint3, error_text->hint4, error_text->hint5);
      if (last_reported_state != MEASUREMENT_ERROR) {
        last_reported_state = MEASUREMENT_ERROR;
        app_send_status();
      }
      measurement_ack();
      if (diag_error) {
        ui_show_text(key_error ? "采集错误" : "诊断中止");
      }
    } else {
      if (ui_state == MEASUREMENT_IDLE) {
        last_reported_state = MEASUREMENT_IDLE;
        if (acq_is_done()) {
          acq_frame_t frame;
          if (acq_get_frame(&frame) == ACQ_OK) {
            /* 先算、再显示、最后把整帧文本交给 USB CDC：显示层只读结果，不改单位也不改数据。
             * 各环节都只做一次、不重试、不阻塞等待；上位机没连或显示慢都不影响下一次按键采集。 */
            app_show_capture(&frame);
          }
        }
      }
    }
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};
  RCC_CRSInitTypeDef pInit = {0};

  /** Configure the main internal regulator output voltage
  */
  HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1_BOOST);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI48|RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.HSI48State = RCC_HSI48_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = RCC_PLLM_DIV2;
  RCC_OscInitStruct.PLL.PLLN = 85;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = RCC_PLLQ_DIV2;
  RCC_OscInitStruct.PLL.PLLR = RCC_PLLR_DIV2;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_4) != HAL_OK)
  {
    Error_Handler();
  }

  /** Enable the SYSCFG APB clock
  */
  __HAL_RCC_CRS_CLK_ENABLE();

  /** Configures CRS
  */
  pInit.Prescaler = RCC_CRS_SYNC_DIV1;
  pInit.Source = RCC_CRS_SYNC_SOURCE_USB;
  pInit.Polarity = RCC_CRS_SYNC_POLARITY_RISING;
  pInit.ReloadValue = __HAL_RCC_CRS_RELOADVALUE_CALCULATE(48000000,1000);
  pInit.ErrorLimitValue = 34;
  pInit.HSI48CalibrationValue = 32;

  HAL_RCCEx_CRSConfig(&pInit);
}

/**
  * @brief ADC1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_ADC1_Init(void)
{

  /* USER CODE BEGIN ADC1_Init 0 */

  /* USER CODE END ADC1_Init 0 */

  ADC_MultiModeTypeDef multimode = {0};
  ADC_ChannelConfTypeDef sConfig = {0};

  /* USER CODE BEGIN ADC1_Init 1 */

  /* USER CODE END ADC1_Init 1 */

  /** Common config
  */
  hadc1.Instance = ADC1;
  hadc1.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV4;
  hadc1.Init.Resolution = ADC_RESOLUTION_12B;
  hadc1.Init.DataAlign = ADC_DATAALIGN_RIGHT;
  hadc1.Init.GainCompensation = 0;
  hadc1.Init.ScanConvMode = ADC_SCAN_ENABLE;
  hadc1.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
  hadc1.Init.LowPowerAutoWait = DISABLE;
  hadc1.Init.ContinuousConvMode = DISABLE;
  hadc1.Init.NbrOfConversion = 2;
  hadc1.Init.DiscontinuousConvMode = DISABLE;
  hadc1.Init.ExternalTrigConv = ADC_EXTERNALTRIG_T6_TRGO;
  hadc1.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_RISING;
  hadc1.Init.DMAContinuousRequests = DISABLE;
  hadc1.Init.Overrun = ADC_OVR_DATA_OVERWRITTEN;
  hadc1.Init.OversamplingMode = DISABLE;
  if (HAL_ADC_Init(&hadc1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure the ADC multi-mode
  */
  multimode.Mode = ADC_MODE_INDEPENDENT;
  if (HAL_ADCEx_MultiModeConfigChannel(&hadc1, &multimode) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */
  sConfig.Channel = ADC_CHANNEL_1;
  sConfig.Rank = ADC_REGULAR_RANK_1;
  sConfig.SamplingTime = ADC_SAMPLETIME_6CYCLES_5;
  sConfig.SingleDiff = ADC_SINGLE_ENDED;
  sConfig.OffsetNumber = ADC_OFFSET_NONE;
  sConfig.Offset = 0;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */
  sConfig.Channel = ADC_CHANNEL_2;
  sConfig.Rank = ADC_REGULAR_RANK_2;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN ADC1_Init 2 */

  /* USER CODE END ADC1_Init 2 */

}

/**
  * @brief SPI2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_SPI2_Init(void)
{

  /* USER CODE BEGIN SPI2_Init 0 */

  /* USER CODE END SPI2_Init 0 */

  /* USER CODE BEGIN SPI2_Init 1 */

  /* USER CODE END SPI2_Init 1 */
  /* SPI2 parameter configuration*/
  hspi2.Instance = SPI2;
  hspi2.Init.Mode = SPI_MODE_MASTER;
  hspi2.Init.Direction = SPI_DIRECTION_1LINE;
  hspi2.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi2.Init.CLKPolarity = SPI_POLARITY_LOW;
  hspi2.Init.CLKPhase = SPI_PHASE_1EDGE;
  hspi2.Init.NSS = SPI_NSS_SOFT;
  hspi2.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_32;
  hspi2.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi2.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi2.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi2.Init.CRCPolynomial = 7;
  hspi2.Init.CRCLength = SPI_CRC_LENGTH_DATASIZE;
  hspi2.Init.NSSPMode = SPI_NSS_PULSE_ENABLE;
  if (HAL_SPI_Init(&hspi2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SPI2_Init 2 */

  /* USER CODE END SPI2_Init 2 */

}

/**
  * @brief TIM6 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM6_Init(void)
{

  /* USER CODE BEGIN TIM6_Init 0 */

  /* USER CODE END TIM6_Init 0 */

  TIM_MasterConfigTypeDef sMasterConfig = {0};

  /* USER CODE BEGIN TIM6_Init 1 */

  /* USER CODE END TIM6_Init 1 */
  htim6.Instance = TIM6;
  htim6.Init.Prescaler = 4;
  htim6.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim6.Init.Period = 84;
  htim6.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim6) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_UPDATE;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim6, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM6_Init 2 */

  /* USER CODE END TIM6_Init 2 */

}

/**
  * Enable DMA controller clock
  */
static void MX_DMA_Init(void)
{

  /* DMA controller clock enable */
  __HAL_RCC_DMAMUX1_CLK_ENABLE();
  __HAL_RCC_DMA1_CLK_ENABLE();

  /* DMA interrupt init */
  /* DMA1_Channel1_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(DMA1_Channel1_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOF_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOC, LED_B_Pin|LED_G_Pin|LED_R_Pin, GPIO_PIN_SET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5|GPIO_PIN_7, GPIO_PIN_SET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, GPIO_PIN_6, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_14, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOD, AD9959_SDIO0_Pin|AD9959_SCLK_Pin|AD9959_UPDATE_Pin|AD9959_RESET_Pin
                          |FE_CTRL_Pin|BE_CTRL_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(AD9959_CS_GPIO_Port, AD9959_CS_Pin, GPIO_PIN_SET);

  /*Configure GPIO pins : LED_B_Pin LED_G_Pin LED_R_Pin */
  GPIO_InitStruct.Pin = LED_B_Pin|LED_G_Pin|LED_R_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

  /*Configure GPIO pins : PA5 PA6 PA7 */
  GPIO_InitStruct.Pin = GPIO_PIN_5|GPIO_PIN_6|GPIO_PIN_7;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pin : PB14 */
  GPIO_InitStruct.Pin = GPIO_PIN_14;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pins : AD9959_SDIO0_Pin AD9959_SCLK_Pin AD9959_CS_Pin AD9959_UPDATE_Pin
                           AD9959_RESET_Pin FE_CTRL_Pin BE_CTRL_Pin */
  GPIO_InitStruct.Pin = AD9959_SDIO0_Pin|AD9959_SCLK_Pin|AD9959_CS_Pin|AD9959_UPDATE_Pin
                          |AD9959_RESET_Pin|FE_CTRL_Pin|BE_CTRL_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOD, &GPIO_InitStruct);

  /*Configure GPIO pin : KEY1_Pin */
  GPIO_InitStruct.Pin = KEY1_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(KEY1_GPIO_Port, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */
/* 心跳改在主循环里用 HAL_GetTick() 节流，TIM6 只作为 ADC 触发源，
 * 不使能更新中断。 */
/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
