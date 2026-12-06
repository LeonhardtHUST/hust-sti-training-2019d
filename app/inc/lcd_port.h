/**
 * @file    lcd_port.h
 * @brief   TFT 屏的硬件端口：SPI2 句柄出口、控制脚宏与底层收发接口。
 *
 * @note    移植自 XPulse 例程 BSP/LCD_ST7789/lcd_port.h，去掉对例程 main.h 的依赖：
 *          - 控制脚用本文件的宏，不依赖 CubeMX 生成的 LCD_* / PA*_Pin 宏；
 *          - SPI 句柄用 extern hspi2（定义在 CubeMX 生成的 Core/Src/main.c）。
 *
 *          引脚取自 xpulse.h 第 7 节 FPC1 排针，同时也在 P2（2x22 2.54 mm）
 *          IO 排针上引出，可直接飞线：
 *            RST = PA5（P2-14），BLK = PA6（P2-13），CS = PA7（P2-16），
 *            DC = PB14（P2-36），SCK = PB13（P2-35），MOSI = PB15（P2-37）。
 *          例程把这组脚当普通 GPIO 用，本工程在 .ioc 里同样配成 GPIO_Output。
 *          电平语义沿用例程：RST / CS 低有效，BLK 高有效，DC 高 = 数据。
 *          飞线接线见 docs/LCD-WIRING.md。
 */

#ifndef LCD_PORT_H
#define LCD_PORT_H

#include <stdbool.h>
#include <stdint.h>

#include "stm32g4xx_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief CubeMX 生成的 SPI2 句柄。 */
extern SPI_HandleTypeDef hspi2;

/* ---- 控制脚：与 .ioc 中 PA5 / PA6 / PA7 / PB14 的 GPIO_Output 一一对应 ---- */
#define LCD_RST_GPIO_Port   GPIOA
#define LCD_RST_Pin         GPIO_PIN_5

#define LCD_BLK_GPIO_Port   GPIOA
#define LCD_BLK_Pin         GPIO_PIN_6

#define LCD_CS_GPIO_Port    GPIOA
#define LCD_CS_Pin          GPIO_PIN_7

#define LCD_DC_GPIO_Port    GPIOB
#define LCD_DC_Pin          GPIO_PIN_14

/** @brief 一次 SPI 传输的超时（ms）；挂死时返回总比死等好。 */
#define LCD_PORT_SPI_TIMEOUT_MS 50U

typedef struct {
    void    *port;
    uint16_t pin;
    bool     invert;
} gpio_io;

typedef struct {
    void    *spi;
    gpio_io  rst;
    gpio_io  bl;
    gpio_io  cs;
    gpio_io  dc;
    gpio_io  te;
} lcd_io;

void lcd_delay(uint32_t delay);
void lcd_io_rst(lcd_io *lcdio, bool flag);
void lcd_io_bl(lcd_io *lcdio, bool flag);
void lcd_io_cs(lcd_io *lcdio, bool flag);
void lcd_io_dc(lcd_io *lcdio, bool flag);

/* ---- 底层 SPI 收发 ---- */
void lcd_write_byte(lcd_io *lcdio, uint8_t data);
void lcd_write_halfword(lcd_io *lcdio, uint16_t data);
void lcd_write_bulk(lcd_io *lcdio, const uint8_t *data, uint32_t len);
void lcd_write_reg(lcd_io *lcdio, uint8_t data);

#ifdef __cplusplus
}
#endif

#endif /* LCD_PORT_H */
