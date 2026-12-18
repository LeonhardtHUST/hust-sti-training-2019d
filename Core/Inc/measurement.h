/**
 * @file    measurement.h
 * @brief   软件五：扫频 / 输入输出电阻测量编排（状态机 + 结果存储 + 派生量）。
 *
 * @note    本模块是软件五唯一的编排者，不含 DDS 寄存器操作，也不含信号
 *          处理算法。状态机全部在主循环内非阻塞推进，中断里只置标志。
 */

#ifndef MEASUREMENT_H
#define MEASUREMENT_H

#include <stdbool.h>
#include "acquisition.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MEASUREMENT_MAX_POINTS          128u
/** @brief 默认扫频参数；上位机可用 W 命令覆盖。 */
#define MEASUREMENT_F_MIN_HZ            2u
#define MEASUREMENT_F_MAX_HZ            1000000u
#define MEASUREMENT_DEFAULT_POINTS      101u
#define MEASUREMENT_SETTLE_MS           10u
#define MEASUREMENT_ACQUIRE_TIMEOUT_MS  50u

/*
 * 运行时可配置扫频参数的边界。低频按两周期延长采样窗口，
 * 上限受 MEASUREMENT_MAX_POINTS 与单点采集时间约束；上位机 UI 必须与
 * host/src/core/sweep-config.ts 的常量保持一致。
 */
#define MEASUREMENT_SWEEP_F_MIN_HZ      MEASUREMENT_F_MIN_HZ
#define MEASUREMENT_SWEEP_F_MAX_HZ      MEASUREMENT_F_MAX_HZ
#define MEASUREMENT_SWEEP_POINTS_MIN    2u
#define MEASUREMENT_SWEEP_SETTLE_MIN_MS 5u
#define MEASUREMENT_SWEEP_SETTLE_MAX_MS 200u
/* 单频点固定开销（DDS 写频 + 高速采集 + 分析）的估算，只用于总时长上限。 */
#define MEASUREMENT_SWEEP_POINT_OVERHEAD_MS 25u
#define MEASUREMENT_SWEEP_MAX_MS        20000u
#define MEASUREMENT_DDS_ASF             1023u

/*
 * 电阻测量与通道校准参数。全部允许用 -D 覆盖，便于实板标定：
 *   - RIN 用 10 kΩ 串联电阻，ROUT 用 1 kΩ 负载，两者都在电阻测量频率下进行；
 *   - CH1_ADC_GAIN 是 DUT 输入 -> ADC1 前端增益，CH2_ADC_GAIN 是 DUT 输出
 *     -> ADC2 后端增益；网表默认 42.67 / 0.25，扫频点按此换算回 DUT 电压。
 */
#ifndef MEASUREMENT_RIN_SERIES_OHM
#define MEASUREMENT_RIN_SERIES_OHM       10000.0f
#endif

#ifndef MEASUREMENT_ROUT_LOAD_OHM
#define MEASUREMENT_ROUT_LOAD_OHM        1000.0f
#endif

#ifndef MEASUREMENT_RESISTANCE_FREQ_HZ
#define MEASUREMENT_RESISTANCE_FREQ_HZ   1000u
#endif

#ifndef MEASUREMENT_CH1_ADC_GAIN
#define MEASUREMENT_CH1_ADC_GAIN         42.67f
#endif

#ifndef MEASUREMENT_CH2_ADC_GAIN
#define MEASUREMENT_CH2_ADC_GAIN         0.25f
#endif

/** @brief 单个频点的测量结果。CH1 视为被测电路输入，CH2 视为输出。 */
typedef struct {
    uint32_t freq_hz;    /*!< 该点频率 */
    float    input_vpp;  /*!< 输入端峰峰值，单位 V */
    float    output_vpp; /*!< 输出端峰峰值，单位 V */
    float    gain_db;    /*!< 20 × log10(output / input)，单位 dB */
    float    phase_deg;  /*!< 输出相对输入的有符号相位差，单位度 */
} measurement_point_t;

/** @brief 测量状态机状态，迁移关系见 docs/software5.md 第 4 节。 */
typedef enum {
    MEASUREMENT_IDLE = 0,
    MEASUREMENT_SET_FREQ, /*!< 设置 DDS 频点 */
    MEASUREMENT_SETTLE,   /*!< 等待输出与电路建立 */
    MEASUREMENT_ACQUIRE,  /*!< 启动并等待一次采集 */
    MEASUREMENT_ANALYZE,  /*!< 预留：提取输入/输出幅度 */
    MEASUREMENT_STORE,    /*!< 预留：写入结果数组 */
    MEASUREMENT_REPORT,   /*!< 全部频点完成，等待主循环取结果 */
    MEASUREMENT_ERROR
} measurement_state_t;

/** @brief 测量模式：扫频或输入/输出电阻。 */
typedef enum {
    MEASUREMENT_MODE_SWEEP = 0,
    MEASUREMENT_MODE_RIN,
    MEASUREMENT_MODE_ROUT
} measurement_mode_t;

/** @brief 测量错误码。 */
typedef enum {
    MEASUREMENT_ERROR_NONE = 0,
    MEASUREMENT_ERROR_DDS,     /*!< DDS 未就绪 / 写频失败 */
    MEASUREMENT_ERROR_ACQ,     /*!< 采集启动或取帧失败 */
    MEASUREMENT_ERROR_TIMEOUT, /*!< 单频点采集超时 */
    MEASUREMENT_ERROR_SIGNAL,  /*!< 输入信号缺失或幅度非法 */
    MEASUREMENT_ERROR_RANGE    /*!< 频点数量 / 范围非法 */
} measurement_error_t;

/** @brief 一次扫频使用的参数；点数是总点数而不是每十倍频程点数。 */
typedef struct {
    uint32_t f_min_hz;  /*!< 起始频率 */
    uint32_t f_max_hz;  /*!< 终止频率 */
    uint32_t points;    /*!< 总频点数，2..MEASUREMENT_MAX_POINTS */
    uint32_t settle_ms; /*!< 每个频点切换后的稳定等待时间 */
} measurement_sweep_config_t;

/* ---- 接口 ---- */

/** @brief 初始化测量模块（清空结果、回到 IDLE，恢复默认扫频参数）。 */
void measurement_init(void);

/** KEY1 组合采集复用 RIN 直通帧，回调仅在本次测量内同步执行一次。 */
typedef void (*measurement_frame_fn)(const acq_frame_t *frame);
bool measurement_start_capture(measurement_frame_fn on_frame);

/**
 * @brief 设置下一次扫频使用的参数。
 * @param[in] config 频率范围、总点数与稳定等待时间
 * @retval false 参数非法，或当前测量正在推进
 * @note  只影响后续 measurement_start()；不改变已完成的结果。范围检查见
 *        MEASUREMENT_SWEEP_* 宏。
 */
bool measurement_set_sweep_config(const measurement_sweep_config_t *config);

/** @brief 下一次扫频将使用的参数（上位机刚设置、尚未启动时也返回它）。 */
measurement_sweep_config_t measurement_sweep_config(void);

/** @brief 最近一次扫频实际使用的参数（用于 LCD 摘要，避免被新配置覆盖）。 */
measurement_sweep_config_t measurement_sweep_run_config(void);

/**
 * @brief 启动一次扫频测量（等价于 measurement_start_mode(MEASUREMENT_MODE_SWEEP)）。
 * @retval false DDS 未就绪 / 已在运行 / 参数非法
 */
bool measurement_start(void);

/**
 * @brief 启动持续扫频：同一组参数反复扫频，直到 measurement_abort()。
 * @retval false DDS 未就绪 / 已在运行 / 参数非法
 * @note  每轮 REPORT 后由 measurement_ack() 自动清零频点计数并重新进入
 *        SET_FREQ；DDS 幅度保持打开，避免轮间输出中断。
 */
bool measurement_start_loop(void);

/**
 * @brief 按指定模式启动一次测量。
 * @param[in] mode SWEEP 扫频；RIN 输入电阻；ROUT 输出电阻
 * @retval false DDS 未就绪 / 已在运行 / 参数非法
 * @note  RIN / ROUT 会先把 FE 置为旁路、BE 置为断开，然后固定频率采集。
 */
bool measurement_start_mode(measurement_mode_t mode);

/* USER CODE BEGIN DiagnosticRout */
/** @brief F 命令的 ROUT 步骤允许无有效负载幅值对，返回 REPORT 与 0 Ω 占位。 */
bool measurement_start_diagnostic_rout(void);
/* USER CODE END DiagnosticRout */

/** @brief 当前是否处于持续扫频模式。 */
bool measurement_continuous(void);

/** @brief 中止当前测量，停止 DDS 输出与采集，断开三板切换，保留已完成的结果。 */
void measurement_abort(void);

/**
 * @brief 确认已处理 REPORT / ERROR，回到 IDLE。
 * @note  停止 DDS、复位采集、FE 旁路、BE 断开；不改变已完成的结果。
 */
void measurement_ack(void);

/** @brief 由主循环周期调用，推进一步状态机。 */
void measurement_poll(void);

/** @brief 当前状态。 */
measurement_state_t measurement_state(void);

/** @brief 最近一次启动的测量模式；初始化后为 SWEEP。 */
measurement_mode_t measurement_mode(void);

/** @brief 最近一次错误码。 */
measurement_error_t measurement_error(void);

/** @brief 已完成的频点数；非 SWEEP 模式始终为 0。 */
uint32_t measurement_point_count(void);

/** @brief 本次计划的总频点数；非 SWEEP 模式始终为 0。 */
uint32_t measurement_target_count(void);

/** @brief 当前正在测量的频点；未启动时为 0。 */
uint32_t measurement_current_freq_hz(void);

/** @brief 本次扫频的中频增益（1 kHz，必要时按对数频率插值）；非 SWEEP 模式或无效时为负的大量级。 */
float measurement_mid_gain_db(void);

/** @brief 由曲线求得的 -3 dB 上限截止频率；非 SWEEP 模式或未找到时为 0。 */
float measurement_cutoff_hz(void);
/** 下限截止频率，未找到时为 0。 */
float measurement_low_cutoff_hz(void);

/** @brief 最近一次 RIN 结果（Ω）；未测或无效返回 0。 */
float measurement_input_resistance_ohm(void);

/** @brief 最近一次 ROUT 结果（Ω）；未测或无效返回 0。 */
float measurement_output_resistance_ohm(void);

/**
 * @brief 结果数组只读视图。
 * @retval NULL 尚无数据
 */
const measurement_point_t *measurement_points(void);

/** @brief 状态机是否正在推进（REPORT / ERROR / IDLE 都返回 false）。 */
bool measurement_is_active(void);

#ifdef __cplusplus
}
#endif

#endif /* MEASUREMENT_H */
