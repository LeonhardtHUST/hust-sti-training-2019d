/**
 * @file    test_ui_render.c
 * @brief   在主机上把 ui.c 的页面渲染到 160x128 RGB565 缓冲并导出 PPM。
 *
 * 只用于 L2 预览 / 字体布局回归：lcd_port 的 GPIO/SPI 全部换成内存 stub。
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "lcd_st7789.h"
#include "ui.h"

#define W 160
#define H 128

static uint16_t s_capture[W * H];
static uint16_t s_row;
static uint16_t s_x0, s_y0;

void HAL_Delay(uint32_t ms) { (void)ms; }

/* ---- lcd_port stubs ---- */
void lcd_delay(uint32_t delay) { (void)delay; }
void lcd_io_rst(lcd_io *io, bool flag) { (void)io; (void)flag; }
void lcd_io_bl(lcd_io *io, bool flag) { (void)io; (void)flag; }
void lcd_io_cs(lcd_io *io, bool flag) { (void)io; (void)flag; }
void lcd_io_dc(lcd_io *io, bool flag) { (void)io; (void)flag; }
void lcd_write_byte(lcd_io *io, uint8_t data) { (void)io; (void)data; }
void lcd_write_halfword(lcd_io *io, uint16_t data) { (void)io; (void)data; }
void lcd_write_reg(lcd_io *io, uint8_t data) { (void)io; (void)data; }

void lcd_address_hook(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    (void)x1; (void)y1;
    s_x0 = x0; s_y0 = y0; s_row = y0;
}
void lcd_write_bulk(lcd_io *io, const uint8_t *data, uint32_t len)
{
    (void)io;
    const uint16_t count = (uint16_t)(len / 2U);
    for (uint16_t i = 0U; i < count; i++) {
        const uint16_t native = (uint16_t)((uint16_t)data[i * 2U] << 8 |
                                           (uint16_t)data[i * 2U + 1U]);
        const uint16_t x = (uint16_t)(s_x0 + i);
        if ((x < W) && (s_row < H)) {
            s_capture[(uint32_t)s_row * W + x] = native;
        }
    }
    s_row++;
}


static unsigned dump(const char *path)
{
    unsigned nz = 0;
    for (int i = 0; i < W * H; i++) if (s_capture[i]) nz++;
    FILE *f = fopen(path, "wb");
    if (f == NULL) return nz;
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        const uint16_t c = s_capture[i];
        unsigned char rgb[3] = {
            (unsigned char)(((c >> 11) & 0x1F) * 255 / 31),
            (unsigned char)(((c >> 5) & 0x3F) * 255 / 63),
            (unsigned char)((c & 0x1F) * 255 / 31),
        };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    return nz;
}

SPI_HandleTypeDef hspi2;

measurement_sweep_config_t measurement_sweep_run_config(void)
{
    const measurement_sweep_config_t config = {
        .f_min_hz = 100U, .f_max_hz = 100000U, .points = 31U, .settle_ms = 5U,
    };
    return config;
}

const measurement_point_t *measurement_points(void) { return NULL; }
uint32_t measurement_point_count(void) { return 0U; }

int main(int argc, char **argv)
{
    const char *dir = (argc > 1) ? argv[1] : "/tmp";
    char path[512];
    for (int i = 0; i < W * H; i++) s_capture[i] = 0x0000;
    ui_init();
    snprintf(path, sizeof(path), "%s/ui_init.ppm", dir);
    (void)dump(path);

    const ui_fault_view_t fault = {
        .label = "R2 开路/R4 短路",
        .alt_label = "R2 开路",
        .confidence = 88,
        .alt_confidence = 82,
        .rin_ohm = 31,
        .rout_ohm = 26,
        .gain_mid_db = 16.6f,
        .low_shape_db = 18.3f,
        .hf_droop_db = -0.3f,
        .ambiguous = true,
        .c1_unobservable = false,
    };
    ui_show_fault(&fault);
    snprintf(path, sizeof(path), "%s/ui_fault.ppm", dir);
    const unsigned fault_pixels = dump(path);

    sa_result_t result;
    memset(&result, 0, sizeof(result));
    result.channel[0].vpp = 1.920f;
    result.channel[1].vpp = 0.836f;
    result.channel[0].dc_offset = 0.000f;
    result.channel[1].dc_offset = 0.004f;
    result.phase_deg = 0.2f;
    ui_show_result(&result);
    snprintf(path, sizeof(path), "%s/ui_result.ppm", dir);
    (void)dump(path);

    ui_show_home();
    snprintf(path, sizeof(path), "%s/ui_home.ppm", dir);
    const unsigned home_pixels = dump(path);

    ui_show_click_test(450U, 320U, true, true, 2U);
    snprintf(path, sizeof(path), "%s/ui_click.ppm", dir);
    const unsigned click_pixels = dump(path);

    measurement_point_t points[31];
    for (unsigned i = 0; i < 31U; i++) {
        const float f = 100.0f * powf(1000.0f, (float)i / 30.0f);
        const float high = 1.0f / sqrtf(1.0f + (f / 90000.0f) * (f / 90000.0f));
        const float low = 1.0f / sqrtf(1.0f + (280.0f / f) * (280.0f / f));
        points[i].freq_hz = (uint32_t)(f + 0.5f);
        points[i].gain_db = 43.8f + 20.0f * log10f(high * low);
        points[i].input_vpp = 0.2f;
        points[i].output_vpp = 0.2f * powf(10.0f, points[i].gain_db / 20.0f);
        points[i].phase_deg = 0.0f;
    }
    (void)ui_show_sweep_bode(points, 31U, 43.8f, 90000.0f);
    snprintf(path, sizeof(path), "%s/ui_bode.ppm", dir);
    const unsigned bode_pixels = dump(path);

    ui_show_sweep_progress(12U, 31U, 3162U);
    snprintf(path, sizeof(path), "%s/ui_progress.ppm", dir);
    (void)dump(path);

    ui_show_sweep_summary(43.8f, 90000.0f, 31U);
    snprintf(path, sizeof(path), "%s/ui_summary.ppm", dir);
    (void)dump(path);

    ui_show_error("扫频错误", "无输入信号", "检查 CH1/CH2 接线",
                  "检查 DDS 输出", "输入太小", "检查前端/后端开关",
                  "检查衰减器");
    snprintf(path, sizeof(path), "%s/ui_error.ppm", dir);
    (void)dump(path);

    printf("ui_render: home=%u click=%u fault=%u bode=%u\n",
           home_pixels, click_pixels, fault_pixels, bode_pixels);
    if ((home_pixels < 100U) || (click_pixels < 1000U) ||
        (fault_pixels < 1000U) || (bode_pixels < 1000U)) {
        printf("FAIL ui_render: too few rendered pixels\n");
        return 1;
    }
    printf("all ui_render checks passed\n");
    return 0;
}
