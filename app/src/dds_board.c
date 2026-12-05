/**
 * @file    dds_board.c
 * @brief   AD9959 的 HAL 板级绑定：SPI、CS、RESET、IO_UPDATE。
 *
 * 默认构建不定义 XPULSE_DDS_ENABLED，此时只提供返回 false 的桩，
 * 避免在引脚未确认时猜接线。填写 app/inc/dds_board_config.h 并启用
 * XPULSE_DDS_ENABLED 后，才编译下面的 HAL 实现。
 */

#include <stddef.h>
#include <stdint.h>

#include "dds_board.h"
#include "dds_board_config.h"
#include "dds.h"
#include "xpulse.h"

#ifdef XPULSE_DDS_ENABLED

#ifndef DDS_BOARD_SPI
#error "DDS_BOARD_SPI is not configured in app/inc/dds_board_config.h"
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

extern SPI_HandleTypeDef DDS_BOARD_SPI;

#define DDS_BOARD_CS_ACTIVE          GPIO_PIN_RESET
#define DDS_BOARD_CS_INACTIVE        GPIO_PIN_SET
#define DDS_BOARD_RESET_ACTIVE       GPIO_PIN_SET
#define DDS_BOARD_RESET_INACTIVE     GPIO_PIN_RESET
#define DDS_BOARD_IO_UPDATE_ACTIVE   GPIO_PIN_SET
#define DDS_BOARD_IO_UPDATE_INACTIVE GPIO_PIN_RESET
#define DDS_BOARD_SPI_TIMEOUT_MS     10u
#define DDS_BOARD_IO_UPDATE_LOOPS    64u

#ifndef DDS_BOARD_CHANNEL_MASK
#define DDS_BOARD_CHANNEL_MASK       0x01u
#endif

static bool s_ready;

static bool dds_board_write(const uint8_t *data, uint32_t len)
{
    if ((data == NULL) || (len == 0u)) {
        return false;
    }

    HAL_GPIO_WritePin(DDS_BOARD_CS_GPIO_Port, DDS_BOARD_CS_Pin, DDS_BOARD_CS_ACTIVE);
    const HAL_StatusTypeDef status = HAL_SPI_Transmit(
        &DDS_BOARD_SPI, (uint8_t *)data, (uint16_t)len, DDS_BOARD_SPI_TIMEOUT_MS);
    HAL_GPIO_WritePin(DDS_BOARD_CS_GPIO_Port, DDS_BOARD_CS_Pin, DDS_BOARD_CS_INACTIVE);

    return status == HAL_OK;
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
