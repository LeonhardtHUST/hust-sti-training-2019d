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

typedef struct {
    const char *code;
    ui_fault_view_t view;
} fault_matrix_case_t;

static const fault_matrix_case_t s_fault_matrix[] = {
    {"none", {"未检出故障", "C3 开路", 58, 55, 2161, 1927, 43.84f, 9.30f, 0.31f, false, true}},
    {"r1-open", {"R1 开路", "R4 开路", 92, 89, 15000, 2000, -51.88f, 58.69f, -24.07f, false, false}},
    {"r1-short", {"R1 短路", "R2 短路", 85, 62, 16, 4, -125.71f, 39.09f, -21.37f, false, false}},
    {"r2-open", {"R2 开路/R4 短路", "R4 短路", 100, 100, 31, 26, 16.60f, 18.27f, -0.31f, true, false}},
    {"r2-short", {"R2 短路", "C1 开路", 77, 64, 16, 2000, -155.92f, 118.69f, -48.51f, false, false}},
    {"r3-open", {"R3 开路", "R1 短路", 100, 62, 138, 66, -16.97f, 0.00f, 3.47f, false, false}},
    {"r3-short", {"R3 短路", "R1 短路", 100, 77, 2244, 0, -141.80f, 9.62f, -0.04f, false, false}},
    {"r4-open", {"R4 开路", "R1 开路", 92, 91, 11121, 2000, -51.09f, 58.69f, -24.07f, false, false}},
    {"r4-short", {"R2 开路/R4 短路", "R2 开路", 100, 100, 25, 16, 16.51f, 18.34f, -0.31f, true, false}},
    {"c1-open", {"C1 开路", "R1 开路", 92, 65, 0, 1918, -77.92f, 56.95f, -23.00f, false, false}},
    {"c1-double", {"未检出故障", "C3 开路", 58, 55, 2159, 1927, 43.84f, 9.21f, 0.31f, false, true}},
    {"c2-open", {"C2 开路", "R4 开路", 100, 80, 10533, 1999, 5.86f, 0.00f, 0.37f, false, false}},
    {"c2-double", {"C2 容量翻倍", "未检出故障", 65, 99, 2106, 1924, 43.84f, 4.72f, 0.33f, false, false}},
    {"c3-open", {"C3 开路", "未检出故障", 62, 55, 2161, 1927, 43.85f, 9.31f, -0.04f, false, false}},
    {"c3-double", {"C3 容量翻倍", "未检出故障", 100, 97, 2161, 1927, 43.82f, 9.29f, 1.18f, false, false}},
    {"unknown", {"证据不足", "未检出故障", 30, 25, 0, 0, 0.00f, 0.00f, 0.00f, false, false}},
};

static int render_fault_matrix(const char *dir)
{
    char path[512];
    ui_init();
    for (unsigned index = 0U;
         index < (unsigned)(sizeof(s_fault_matrix) / sizeof(s_fault_matrix[0]));
         index++) {
        for (int i = 0; i < W * H; i++) {
            s_capture[i] = 0x0000;
        }
        ui_show_fault(&s_fault_matrix[index].view);
        (void)snprintf(path, sizeof(path), "%s/%02u-%s.ppm", dir, index,
                       s_fault_matrix[index].code);
        const unsigned pixels = dump(path);
        if (pixels < 1000U) {
            printf("FAIL fault matrix %s: too few pixels\n",
                   s_fault_matrix[index].code);
            return 1;
        }
    }
    printf("fault matrix: rendered %u pages\n",
           (unsigned)(sizeof(s_fault_matrix) / sizeof(s_fault_matrix[0])));
    return 0;
}

int main(int argc, char **argv)
{
    if ((argc >= 3) && (strcmp(argv[1], "--fault-matrix") == 0)) {
        return render_fault_matrix(argv[2]);
    }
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
