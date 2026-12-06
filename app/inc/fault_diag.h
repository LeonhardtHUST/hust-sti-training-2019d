/**
 * @file    fault_diag.h
 * @brief   2019D 被测放大器（9013 共射）的故障范式动态分析。
 *
 * @note    本模块只做数值计算：输入 Rin / Rout 与一条扫频曲线，输出故障
 *          候选、置信度和次优候选。不依赖 HAL、不分配内存，可在主机上
 *          用 GCC 做 L2 回归，也可与 host/src/core/fault-diag.ts 共用同一
 *          套特征与模板。
 *
 *          故障类型覆盖题目发挥部分：R1~R4 开路/短路、C1~C3 开路、
 *          C2/C3 容量翻倍。C1 容量翻倍在 100 Hz-100 kHz 频段内不可观测
 *          （见 docs/DUT-ANALYSIS.md §5），算法不会把它误报成别的故障，
 *          而是返回 NORMAL 并在 flags 里给出不可观测提示。
 */

#ifndef FAULT_DIAG_H
#define FAULT_DIAG_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 最多接受的点数，与 measurement.h 的 MEASUREMENT_MAX_POINTS 一致。 */
#define FAULT_DIAG_MAX_POINTS 128u

/** @brief 故障码；顺序稳定，上位机按字符串映射，不依赖数值。 */
typedef enum {
    FAULT_NONE = 0,      /*!< 未检出故障 */
    FAULT_R1_OPEN,       /*!< R1 开路 */
    FAULT_R1_SHORT,      /*!< R1 短路 */
    FAULT_R2_OPEN,       /*!< R2 开路 */
    FAULT_R2_SHORT,      /*!< R2 短路 */
    FAULT_R3_OPEN,       /*!< R3 开路 */
    FAULT_R3_SHORT,      /*!< R3 短路 */
    FAULT_R4_OPEN,       /*!< R4 开路 */
    FAULT_R4_SHORT,      /*!< R4 短路 */
    FAULT_C1_OPEN,       /*!< C1 开路 */
    FAULT_C2_OPEN,       /*!< C2 开路 */
    FAULT_C2_DOUBLE,     /*!< C2 容量翻倍 */
    FAULT_C3_OPEN,       /*!< C3 开路 */
    FAULT_C3_DOUBLE,     /*!< C3 容量翻倍 */
    FAULT_R2O_R4S,       /*!< R2 开路或 R4 短路：当前端口无法区分 */
    FAULT_UNKNOWN        /*!< 证据不足或不在模板内 */
} fault_code_t;

/** @brief 特征有效位。 */
enum {
    FAULT_VALID_RIN  = 1u << 0,
    FAULT_VALID_ROUT = 1u << 1,
    FAULT_VALID_GAIN = 1u << 2,
    FAULT_VALID_LOW  = 1u << 3,
    FAULT_VALID_HIGH = 1u << 4
};

/** @brief 结果提示位。 */
enum {
    /** 所有可观测量都接近正常；C1 容量翻倍在当前频段不可分辨。 */
    FAULT_FLAG_C1_DOUBLE_UNOBSERVABLE = 1u << 0,
    /** 结论来自两个模板的并列，置信度不高。 */
    FAULT_FLAG_AMBIGUOUS = 1u << 1,
    /** 使用了调用方提供的基线（正常态）做相对比较。 */
    FAULT_FLAG_BASELINE = 1u << 2
};

/** @brief 扫频点：频率与增益。 */
typedef struct {
    uint32_t freq_hz;
    float    gain_db;
} fault_diag_point_t;

/** @brief 一次诊断的原始输入。 */
typedef struct {
    float rin_ohm;   /*!< 1 kHz 输入电阻；0 表示未测 */
    float rout_ohm;  /*!< 1 kHz 输出电阻；0 表示未测 */
    const fault_diag_point_t *points; /*!< 按频率升序的扫频点，可为 NULL */
    uint32_t point_count;
} fault_diag_input_t;

/** @brief 从原始输入提取出的动态特征。 */
typedef struct {
    float rin_ohm;
    float rout_ohm;
    float gain_mid_db;   /*!< 扫频范围内的最大增益 */
    float gain_low_db;   /*!< 最低频点增益（通常是 100 Hz） */
    float gain_ref_db;   /*!< 1 kHz 增益（插值） */
    float gain_high_db;  /*!< 最高频点或 50 kHz 增益（插值） */
    float low_shape_db;  /*!< gain_mid_db - gain_low_db，低频滚降量 */
    float hf_droop_db;   /*!< 3 kHz 增益 - gain_high_db，高频跌落量 */
    float f_low_hz;      /*!< 低端 -3 dB 频率；0 表示在扫频下限以下 */
    float f_high_hz;     /*!< 高端 -3 dB 频率；0 表示在扫频上限以上 */
    uint32_t valid_mask;
} fault_diag_features_t;

/** @brief 诊断结果。 */
typedef struct {
    fault_code_t code;
    uint8_t confidence;      /*!< 0..100 */
    fault_code_t runner_up;
    uint8_t runner_up_confidence;
    uint32_t flags;
    fault_diag_features_t features;
} fault_diag_result_t;

/* ---- 接口 ---- */

/**
 * @brief 从 Rin/Rout 与扫频曲线提取特征。
 * @retval false 没有可用的扫频数据（点数不足或全为非法值）
 */
bool fault_diag_extract(const fault_diag_input_t *input,
                        fault_diag_features_t *features);

/**
 * @brief 按模板评分并给出故障码。
 * @param[in]  features 当前特征
 * @param[in]  baseline 正常态基线；可为 NULL
 * @param[out] result   结果
 * @retval false features 为空或没有有效特征
 * @note  result->features 由调用方先填好；本函数只写 code/confidence/
 *        runner_up/flags，不复制 features。
 */
bool fault_diag_classify(const fault_diag_features_t *features,
                         const fault_diag_features_t *baseline,
                         fault_diag_result_t *result);

/** @brief 提取 + 分类的一步接口。 */
bool fault_diag_run(const fault_diag_input_t *input,
                    const fault_diag_features_t *baseline,
                    fault_diag_result_t *result);

/** @brief 协议码（ASCII，大写，例如 "R1_OPEN"）；未知返回 "UNKNOWN"。 */
const char *fault_diag_code(fault_code_t code);

/** @brief TFT 用的短标签（ASCII），例如 "R1 OPEN"。 */
const char *fault_diag_label(fault_code_t code);

/** @brief TFT 中文标签（UTF-8），例如 "R1 开路"。 */
const char *fault_diag_label_zh(fault_code_t code);

#ifdef __cplusplus
}
#endif

#endif /* FAULT_DIAG_H */
