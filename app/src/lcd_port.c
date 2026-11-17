/**
 * @file    lcd_port.c
 * @brief   ST7789 硬件端口实现：GPIO 控制脚 + SPI2 字节收发。
 *
 * @note    移植自 XPulse 例程 BSP/LCD_ST7789/lcd_port.c：
 *          - 不包含例程 main.h，SPI 句柄用 extern hspi2；
 *          - 每次 SPI 事务自己拉低 / 释放 CS（例程把 CS 常拉低，本工程改成显式片选）；
 *          - HAL_SPI_Transmit 的返回值在这里丢弃：显示失败只影响画面，
 *            不能阻塞采集与主循环，调用方也不需要错误码。
 */

#include <stdbool.h>
#include <stdint.h>

#include "stm32g4xx_hal.h"

#include "lcd_port.h"

void lcd_delay(uint32_t delay)
{
    HAL_Delay(delay);
}

static void lcd_io_ctrl(const gpio_io *io, bool flag)
{
    if ((io != NULL) && (io->port != NULL)) {
        GPIO_PinState state = (flag ^ io->invert) ? GPIO_PIN_SET : GPIO_PIN_RESET;
        HAL_GPIO_WritePin((GPIO_TypeDef *)io->port, io->pin, state);
    }
}

/**
 * @brief 一次 SPI 写事务：拉低 CS → 分段发送（HAL 单次上限 0xFFFF）→ 释放 CS。
 */
static void lcd_spi_transmit(lcd_io *lcdio, const uint8_t *data, uint32_t len)
{
    if ((lcdio == NULL) || (lcdio->spi == NULL) || (data == NULL) || (len == 0U)) {
        return;
    }

    lcd_io_cs(lcdio, false);

    while (len > 0U) {
        uint16_t chunk = (len > 0xFFFFU) ? 0xFFFFU : (uint16_t)len;
        (void)HAL_SPI_Transmit((SPI_HandleTypeDef *)lcdio->spi, (uint8_t *)data, chunk,
                               LCD_PORT_SPI_TIMEOUT_MS);
        data += chunk;
        len -= chunk;
    }

    lcd_io_cs(lcdio, true);
}

void lcd_io_rst(lcd_io *lcdio, bool flag)
{
    lcd_io_ctrl(&lcdio->rst, flag);
}

void lcd_io_bl(lcd_io *lcdio, bool flag)
{
    lcd_io_ctrl(&lcdio->bl, flag);
}

void lcd_io_cs(lcd_io *lcdio, bool flag)
{
    lcd_io_ctrl(&lcdio->cs, flag);
}

void lcd_io_dc(lcd_io *lcdio, bool flag)
{
    lcd_io_ctrl(&lcdio->dc, flag);
}

void lcd_write_byte(lcd_io *lcdio, uint8_t data)
{
    lcd_io_dc(lcdio, true);
    lcd_spi_transmit(lcdio, &data, 1U);
}

void lcd_write_halfword(lcd_io *lcdio, uint16_t data)
{
    lcd_io_dc(lcdio, true);
    /* 一次发两个字节时 HAL 的字节顺序与屏幕定义相反，这里先交换。 */
    data = (uint16_t)((data << 8) | (data >> 8));
    lcd_spi_transmit(lcdio, (const uint8_t *)&data, 2U);
}

void lcd_write_bulk(lcd_io *lcdio, const uint8_t *data, uint32_t len)
{
    lcd_io_dc(lcdio, true);
    lcd_spi_transmit(lcdio, data, len);
}

void lcd_write_reg(lcd_io *lcdio, uint8_t data)
{
    lcd_io_dc(lcdio, false);
    lcd_spi_transmit(lcdio, &data, 1U);
}
