/**
 * @file    dds_board.c
 * @brief   AD9959 的板级绑定：GPIO 位翻转串行口、CS、RESET、IO_UPDATE。
 *
 * 若构建未定义 XPULSE_DDS_ENABLED，此时只提供返回 false 的桩，
 * 避免在引脚未确认时猜接线。填写 app/inc/dds_board_config.h 并启用
 * XPULSE_DDS_ENABLED 后，才编译下面的 HAL 实现。
 *
 * 串行口不使用 SPI 外设：PD0 = SDIO0、PD1 = SCLK，软件按 MSB first
 * 逐位翻转，CS 由 PD2 控制。AD9959 的 SCLK 空闲为低、上升沿采样。
 */

#include <stddef.h>
#include <stdint.h>

#include "dds_board.h"
#include "dds_board_config.h"
#include "dds.h"
#include "xpulse.h"

#ifdef XPULSE_DDS_ENABLED

#ifndef DDS_BOARD_SDIO0_GPIO_Port
#error "DDS_BOARD_SDIO0_GPIO_Port is not configured in app/inc/dds_board_config.h"
#endif
#ifndef DDS_BOARD_SDIO0_Pin
#error "DDS_BOARD_SDIO0_Pin is not configured in app/inc/dds_board_config.h"
#endif
#ifndef DDS_BOARD_SCLK_GPIO_Port
#error "DDS_BOARD_SCLK_GPIO_Port is not configured in app/inc/dds_board_config.h"
#endif
#ifndef DDS_BOARD_SCLK_Pin
#error "DDS_BOARD_SCLK_Pin is not configured in app/inc/dds_board_config.h"
#endif
#ifndef DDS_BOARD_CS_GPIO_Port
#error "DDS_BOARD_CS_GPIO_Port is not configured in app/inc/dds_board_config.h"
#endif
#ifndef DDS_BOARD_CS_Pin
#error "DDS_BOARD_CS_Pin is not configured in app/inc/dds_board_config.h"
#endif
#ifndef DDS_BOARD_RESET_GPIO_Port
#error "DDS_BOARD_RESET_GPIO_Port is not configured in app/inc/dds_board_config.h"
#endif
#ifndef DDS_BOARD_RESET_Pin
#error "DDS_BOARD_RESET_Pin is not configured in app/inc/dds_board_config.h"
#endif
#ifndef DDS_BOARD_IO_UPDATE_GPIO_Port
#error "DDS_BOARD_IO_UPDATE_GPIO_Port is not configured in app/inc/dds_board_config.h"
#endif
#ifndef DDS_BOARD_IO_UPDATE_Pin
#error "DDS_BOARD_IO_UPDATE_Pin is not configured in app/inc/dds_board_config.h"
#endif
#ifndef DDS_BOARD_REF_CLK_HZ
#error "DDS_BOARD_REF_CLK_HZ is not configured in app/inc/dds_board_config.h"
#endif
#ifndef DDS_BOARD_SYSCLK_HZ
#error "DDS_BOARD_SYSCLK_HZ is not configured in app/inc/dds_board_config.h"
#endif

#define DDS_BOARD_CS_ACTIVE          XPULSE_DDS_CS_ACTIVE
#define DDS_BOARD_CS_INACTIVE        XPULSE_DDS_CS_INACTIVE
#define DDS_BOARD_RESET_ACTIVE       XPULSE_DDS_RESET_ACTIVE
#define DDS_BOARD_RESET_INACTIVE     XPULSE_DDS_RESET_INACTIVE
#define DDS_BOARD_IO_UPDATE_ACTIVE   XPULSE_DDS_UPDATE_ACTIVE
#define DDS_BOARD_IO_UPDATE_INACTIVE XPULSE_DDS_UPDATE_INACTIVE
#define DDS_BOARD_BIT_DELAY_LOOPS    8u
#define DDS_BOARD_IO_UPDATE_LOOPS    64u

#ifndef DDS_BOARD_CHANNEL_MASK
#define DDS_BOARD_CHANNEL_MASK       0x03u
#endif

static bool s_ready;

/* 8 次空转在 170 MHz 下为亚微秒量级，只用于保证 SCLK 建立 / 保持时间，
 * 不追求吞吐；AD9959 串行口本身允许到 25 MHz。 */
static void dds_board_bit_delay(void)
{
    for (volatile uint32_t i = 0u; i < DDS_BOARD_BIT_DELAY_LOOPS; i++) {
        __NOP();
    }
}

static void dds_board_write_bit(uint8_t bit)
{
    HAL_GPIO_WritePin(DDS_BOARD_SCLK_GPIO_Port, DDS_BOARD_SCLK_Pin, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(DDS_BOARD_SDIO0_GPIO_Port, DDS_BOARD_SDIO0_Pin,
                      (bit != 0u) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    dds_board_bit_delay();
    HAL_GPIO_WritePin(DDS_BOARD_SCLK_GPIO_Port, DDS_BOARD_SCLK_Pin, GPIO_PIN_SET);
    dds_board_bit_delay();
}

static bool dds_board_write(const uint8_t *data, uint32_t len)
{
    if ((data == NULL) || (len == 0u)) {
        return false;
    }

    HAL_GPIO_WritePin(DDS_BOARD_CS_GPIO_Port, DDS_BOARD_CS_Pin, DDS_BOARD_CS_ACTIVE);
    dds_board_bit_delay();

    for (uint32_t i = 0u; i < len; i++) {
        const uint8_t byte = data[i];

        for (uint8_t bit = 0u; bit < 8u; bit++) {
            dds_board_write_bit((uint8_t)((byte & (uint8_t)(0x80u >> bit)) != 0u));
        }
    }

    HAL_GPIO_WritePin(DDS_BOARD_SCLK_GPIO_Port, DDS_BOARD_SCLK_Pin, GPIO_PIN_RESET);
    dds_board_bit_delay();
    HAL_GPIO_WritePin(DDS_BOARD_CS_GPIO_Port, DDS_BOARD_CS_Pin, DDS_BOARD_CS_INACTIVE);

    return true;
}

static void dds_board_reset(bool asserted)
{
    HAL_GPIO_WritePin(DDS_BOARD_RESET_GPIO_Port, DDS_BOARD_RESET_Pin,
                      asserted ? DDS_BOARD_RESET_ACTIVE : DDS_BOARD_RESET_INACTIVE);
}

static void dds_board_io_update(void)
{
    HAL_GPIO_WritePin(DDS_BOARD_IO_UPDATE_GPIO_Port, DDS_BOARD_IO_UPDATE_Pin,
                      DDS_BOARD_IO_UPDATE_INACTIVE);
    HAL_GPIO_WritePin(DDS_BOARD_IO_UPDATE_GPIO_Port, DDS_BOARD_IO_UPDATE_Pin,
                      DDS_BOARD_IO_UPDATE_ACTIVE);
    /* 数据手册要求脉冲宽度大于一个 SYNC_CLK 周期；64 次空转在 170 MHz
     * 下约 0.4 µs，足够覆盖最低 SYNC_CLK 频率，且不依赖 DWT。 */
    for (volatile uint32_t i = 0u; i < DDS_BOARD_IO_UPDATE_LOOPS; i++) {
        __NOP();
    }
    HAL_GPIO_WritePin(DDS_BOARD_IO_UPDATE_GPIO_Port, DDS_BOARD_IO_UPDATE_Pin,
                      DDS_BOARD_IO_UPDATE_INACTIVE);
}

static void dds_board_delay_ms(uint32_t ms)
{
    HAL_Delay(ms);
}

static const dds_bus_t s_bus = {
    .write = dds_board_write,
    .reset = dds_board_reset,
    .io_update = dds_board_io_update,
    .delay_ms = dds_board_delay_ms,
};

bool dds_board_init(void)
{
    const dds_config_t config = {
        .ref_clk_hz = DDS_BOARD_REF_CLK_HZ,
        .sysclk_hz = DDS_BOARD_SYSCLK_HZ,
        .channel_mask = DDS_BOARD_CHANNEL_MASK,
    };

    s_ready = dds_init(&s_bus, &config);
    return s_ready;
}

bool dds_board_is_ready(void)
{
    return s_ready;
}

#else /* XPULSE_DDS_ENABLED */

bool dds_board_init(void)
{
    return false;
}

bool dds_board_is_ready(void)
{
    return false;
}

#endif /* XPULSE_DDS_ENABLED */

bool dds_board_hold(uint32_t freq_hz, uint16_t asf)
{
    /* 单向总线无法判断模块是否曾独立复位。先恢复 FR1，再按 500 MHz 写 FTW。 */
    return dds_board_init() && dds_set_enabled_frequency(freq_hz) &&
           dds_set_enabled_amplitude(asf);
}
