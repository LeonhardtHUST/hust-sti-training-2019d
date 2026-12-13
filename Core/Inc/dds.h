/**
 * @file    dds.h
 * @brief   AD9959 DDS 接口（软件五）。
 *
 * @note    边界：本模块只负责把频率/相位/幅度写进芯片，不含任何测量策略。
 *          串行时序由 dds_bus_t 注入，dds.c 不直接依赖 HAL，便于主机测试。
 *          具体板级 SPI / RESET / IO_UPDATE 引脚在 app/ 的 dds_board 中绑定。
 */

#ifndef DDS_H
#define DDS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DDS_CHANNEL_COUNT   4u      /*!< AD9959 通道数 */
#define DDS_ASF_MAX         1023u   /*!< 10 位幅度标度满量程 */
#define DDS_POW_MAX         16383u  /*!< 14 位相位偏移满量程 */
#define DDS_MAX_SYSCLK_HZ   500000000u /*!< AD9959 系统时钟上限 */

/**
 * @brief 串行总线与板级控制脚。
 *
 * write() 负责一次完整的 AD9959 串行传输（内部自行拉低/释放 CS），
 * reset() 驱动 RESET 脚，io_update() 产生一个满足 SYNC_CLK 宽度要求的
 * IO_UPDATE 脉冲，delay_ms() 用于复位与 PLL 锁定等待。
 */
typedef struct {
    bool (*write)(const uint8_t *data, uint32_t len);
    void (*reset)(bool asserted);
    void (*io_update)(void);
    void (*delay_ms)(uint32_t ms);
} dds_bus_t;

/** @brief DDS 初始化参数。 */
typedef struct {
    uint32_t ref_clk_hz;   /*!< REF_CLK 输入频率 */
    uint32_t sysclk_hz;    /*!< PLL 后的 DDS 系统时钟；等于 ref_clk_hz 表示旁路 PLL */
    uint8_t  channel_mask; /*!< 使能通道位图，bit0 = CH0 ... bit3 = CH3 */
} dds_config_t;

/**
 * @brief 初始化 AD9959：复位、配置 PLL、使能通道、幅度置满量程。
 * @retval true  初始化和寄存器写入全部成功
 * @retval false 参数非法 / 总线回调缺失 / 串行写入失败
 */
bool dds_init(const dds_bus_t *bus, const dds_config_t *config);

/**
 * @brief 设置指定通道的输出频率。
 * @param[in] channel 通道号 0..DDS_CHANNEL_COUNT-1
 * @param[in] freq_hz 目标频率，单位 Hz；必须大于 0 且不超过系统时钟的一半
 * @retval true 已写入并产生 IO_UPDATE
 */
bool dds_set_frequency(uint8_t channel, uint32_t freq_hz);

/** @brief 对全部已使能通道写入相同频率，并用同一个 IO_UPDATE 生效。 */
bool dds_set_enabled_frequency(uint32_t freq_hz);

/**
 * @brief 设置指定通道的输出幅度。
 * @param[in] channel 通道号 0..DDS_CHANNEL_COUNT-1
 * @param[in] asf     10 位幅度标度，0 = 关闭输出，DDS_ASF_MAX = 满量程
 * @retval true 已写入并产生 IO_UPDATE
 */
bool dds_set_amplitude(uint8_t channel, uint16_t asf);

/** @brief 对全部已使能通道写入相同幅度，并用同一个 IO_UPDATE 生效。 */
bool dds_set_enabled_amplitude(uint16_t asf);

/**
 * @brief 设置指定通道的相位偏移。
 * @param[in] channel   通道号 0..DDS_CHANNEL_COUNT-1
 * @param[in] phase_deg 相位，单位度；内部归一到 [0, 360)
 * @retval true 已写入并产生 IO_UPDATE
 */
bool dds_set_phase(uint8_t channel, float phase_deg);

/**
 * @brief 设置使能通道位图。
 * @param[in] mask bit0 = CH0 ... bit3 = CH3
 * @note  通道使能位写入 CSR 后立即生效，不需要 IO_UPDATE。
 */
bool dds_set_channel_mask(uint8_t mask);

/** @brief 查询 DDS 是否已完成初始化。 */
bool dds_is_ready(void);

/** @brief 当前使用的 DDS 系统时钟，单位 Hz；未初始化时为 0。 */
uint32_t dds_sysclk_hz(void);
/** 最近一次成功写频后的标称输出，包含 32 位 FTW 量化。 */
float dds_programmed_hz(void);

#ifdef __cplusplus
}
#endif

#endif /* DDS_H */
