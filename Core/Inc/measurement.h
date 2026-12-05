/**
 * @file    measurement.h
 * @brief   软件五：扫频测量编排（状态机 + 结果存储 + 派生量）。
 *
 * @note    本模块是软件五唯一的编排者，不含 DDS 寄存器操作，也不含信号
 *          处理算法。状态机全部在主循环内非阻塞推进，中断里只置标志。
 */

#ifndef MEASUREMENT_H
#define MEASUREMENT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MEASUREMENT_MAX_POINTS          128u
#define MEASUREMENT_F_MIN_HZ            100u
#define MEASUREMENT_F_MAX_HZ            100000u
#define MEASUREMENT_POINTS_PER_DECADE   20u
#define MEASUREMENT_SETTLE_MS           10u
#define MEASUREMENT_ACQUIRE_TIMEOUT_MS  50u
#define MEASUREMENT_DDS_CHANNEL         0u
#define MEASUREMENT_DDS_ASF             1023u

/** @brief 单个频点的测量结果。CH1 视为被测电路输入，CH2 视为输出。 */
typedef struct {
    uint32_t freq_hz;    /*!< 该点频率 */
    float    input_vpp;  /*!< 输入端峰峰值，单位 V */
    float    output_vpp; /*!< 输出端峰峰值，单位 V */
    float    gain_db;    /*!< 20 × log10(output / input)，单位 dB */
    float    phase_deg;  /*!< 相位差大小，单位度 */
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

/** @brief 测量错误码。 */
typedef enum {
    MEASUREMENT_ERROR_NONE = 0,
    MEASUREMENT_ERROR_DDS,     /*!< DDS 未就绪 / 写频失败 */
    MEASUREMENT_ERROR_ACQ,     /*!< 采集启动或取帧失败 */
    MEASUREMENT_ERROR_TIMEOUT, /*!< 单频点采集超时 */
    MEASUREMENT_ERROR_SIGNAL,  /*!< 输入信号缺失或幅度非法 */
    MEASUREMENT_ERROR_RANGE    /*!< 频点数量 / 范围非法 */
} measurement_error_t;

/* ---- 接口 ---- */

/** @brief 初始化测量模块（清空结果、回到 IDLE）。 */
void measurement_init(void);

/**
 * @brief 启动一次扫频测量。
 * @retval false DDS 未就绪 / 已在运行 / 参数非法
 */
bool measurement_start(void);

/** @brief 中止当前测量，停止 DDS 输出与采集，保留已完成的数据点。 */
void measurement_abort(void);

/**
 * @brief 确认已处理 REPORT / ERROR，回到 IDLE。
 * @note  不改变已完成的数据点；下一次 measurement_start() 才清空。
 */
void measurement_ack(void);

/** @brief 由主循环周期调用，推进一步状态机。 */
void measurement_poll(void);

/** @brief 当前状态。 */
measurement_state_t measurement_state(void);

/** @brief 最近一次错误码。 */
measurement_error_t measurement_error(void);

/** @brief 已完成的频点数。 */
uint32_t measurement_point_count(void);

/** @brief 本次计划的总频点数；未启动时为 0。 */
uint32_t measurement_target_count(void);

/** @brief 当前正在测量的频点；未启动时为 0。 */
uint32_t measurement_current_freq_hz(void);

/** @brief 本次扫频的中频增益（取所有频点最大值），无效时为负的大量级。 */
float measurement_mid_gain_db(void);

/** @brief 由曲线求得的 -3 dB 上限截止频率；未找到时为 0。 */
float measurement_cutoff_hz(void);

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
