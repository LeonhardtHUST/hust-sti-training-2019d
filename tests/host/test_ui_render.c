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
    float f_high_hz;
} fault_matrix_case_t;

static const fault_matrix_case_t s_fault_matrix[] = {
    {"none", {"未检出故障", "C3 开路", 58, 55, 2161, 1927, 43.84f, 9.30f, 0.31f, false, true}, 0.0f},
    {"r1-open", {"R1 开路", "R4 开路", 92, 89, 15000, 2000, -51.88f, 58.69f, -24.07f, false, false}, 0.0f},
    {"r1-short", {"R1 短路", "R2 短路", 85, 62, 16, 4, -125.71f, 39.09f, -21.37f, false, false}, 0.0f},
    {"r2-open", {"R2 开路/R4 短路", "R4 短路", 100, 100, 31, 26, 16.60f, 18.27f, -0.31f, true, false}, 0.0f},
    {"r2-short", {"R2 短路", "C1 开路", 77, 64, 16, 2000, -155.92f, 118.69f, -48.51f, false, false}, 0.0f},
    {"r3-open", {"R3 开路", "R1 短路", 100, 62, 138, 66, -16.97f, 0.00f, 3.47f, false, false}, 0.0f},
    {"r3-short", {"R3 短路", "R1 短路", 100, 77, 2244, 0, -141.80f, 9.62f, -0.04f, false, false}, 0.0f},
    {"r4-open", {"R4 开路", "R1 开路", 92, 91, 11121, 2000, -51.09f, 58.69f, -24.07f, false, false}, 0.0f},
    {"r4-short", {"R2 开路/R4 短路", "R2 开路", 100, 100, 25, 16, 16.51f, 18.34f, -0.31f, true, false}, 0.0f},
    {"c1-open", {"C1 开路", "R1 开路", 92, 65, 0, 1918, -77.92f, 56.95f, -23.00f, false, false}, 0.0f},
    {"c1-double", {"未检出故障", "C3 开路", 58, 55, 2159, 1927, 43.84f, 9.21f, 0.31f, false, true}, 0.0f},
    {"c2-open", {"C2 开路", "R4 开路", 100, 80, 10533, 1999, 5.86f, 0.00f, 0.37f, false, false}, 0.0f},
    {"c2-double", {"C2 容量翻倍", "未检出故障", 65, 99, 2106, 1924, 43.84f, 4.72f, 0.33f, false, false}, 0.0f},
    {"c3-open", {"C3 开路", "未检出故障", 62, 55, 2161, 1927, 43.85f, 9.31f, -0.04f, false, false}, 0.0f},
    {"c3-double", {"C3 容量翻倍", "未检出故障", 100, 97, 2161, 1927, 43.82f, 9.29f, 1.18f, false, false}, 88000.0f},
    {"unknown", {"证据不足", "未检出故障", 30, 25, 0, 0, 0.00f, 0.00f, 0.00f, false, false}, 0.0f},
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

static float clampf_local(float value, float low, float high)
{
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

static void build_curve(const fault_matrix_case_t *test, measurement_point_t *points)
{
    for (unsigned i = 0U; i < 31U; i++) {
        const float f = 100.0f * powf(1000.0f, (float)i / 30.0f);
        const float log_f = log10f(f);
        const float low_drop = test->view.low_shape_db *
                               clampf_local(3.0f - log_f, 0.0f, 1.0f);
        float high_drop = 0.0f;
        if (test->view.hf_droop_db != 0.0f) {
            const float t = (log_f - log10f(3000.0f)) /
                            (log10f(50000.0f) - log10f(3000.0f));
            high_drop = test->view.hf_droop_db * clampf_local(t, 0.0f, 1.6f);
        }
        const float gain = test->view.gain_mid_db - low_drop - high_drop +
                           1.50f * sinf((float)i * 2.1f) +
                           0.45f * cosf((float)i * 0.9f);
        points[i].freq_hz = (uint32_t)(f + 0.5f);
        points[i].input_vpp = 0.005f;
        points[i].output_vpp = 0.005f * powf(10.0f, gain / 20.0f);
        points[i].gain_db = gain;
        points[i].phase_deg = 180.0f;
    }
}

static void clear_capture(void)
{
    for (int i = 0; i < W * H; i++) {
        s_capture[i] = 0x0000;
    }
}

static bool render_case_pages(const char *dir, unsigned index,
                              const fault_matrix_case_t *test)
{
    char path[512];

    sa_result_t result;
    memset(&result, 0, sizeof(result));
    const bool c1_open = (strcmp(test->code, "c1-open") == 0);
    result.channel[0].vpp = c1_open ? 0.0f : 0.005f;
    result.channel[1].vpp = (result.channel[0].vpp > 0.0f)
                                ? result.channel[0].vpp *
                                      powf(10.0f, test->view.gain_mid_db / 20.0f)
                                : 0.0f;
    result.channel[1].dc_offset = (strcmp(test->code, "none") == 0) ? 0.004f : 0.0f;
    result.phase_deg = (result.channel[1].vpp > 0.0f) ? 180.0f : 0.0f;
    clear_capture();
    ui_show_result(&result);
    (void)snprintf(path, sizeof(path), "%s/result/%02u-%s.ppm", dir, index,
                   test->code);
    const unsigned result_pixels = dump(path);

    measurement_point_t points[31];
    build_curve(test, points);
    clear_capture();
    if (!ui_show_sweep_bode(points, 31U, test->view.gain_mid_db,
                            test->f_high_hz)) {
        /* 与固件主循环一致：有效点不足时回退到摘要页，而不是留黑屏。 */
        ui_show_sweep_summary(test->view.gain_mid_db, test->f_high_hz, 31U);
    }
    (void)snprintf(path, sizeof(path), "%s/bode/%02u-%s.ppm", dir, index,
                   test->code);
    const unsigned bode_pixels = dump(path);

    clear_capture();
    ui_show_sweep_summary(test->view.gain_mid_db, test->f_high_hz, 31U);
    (void)snprintf(path, sizeof(path), "%s/summary/%02u-%s.ppm", dir, index,
                   test->code);
    const unsigned summary_pixels = dump(path);
    if ((result_pixels < 1000U) || (bode_pixels < 1000U) ||
        (summary_pixels < 1000U)) {
        printf("FAIL ui matrix %s: result=%u bode=%u summary=%u\n", test->code,
               result_pixels, bode_pixels, summary_pixels);
        return false;
    }
    return true;
}

static void render_shared_pages(const char *dir)
{
    char path[512];

    clear_capture();
    ui_show_home();
    (void)snprintf(path, sizeof(path), "%s/shared/00-home.ppm", dir);
    (void)dump(path);

    clear_capture();
    ui_show_sweep_progress(16U, 31U, 3162U);
    (void)snprintf(path, sizeof(path), "%s/shared/01-progress.ppm", dir);
    (void)dump(path);

    clear_capture();
    ui_show_click_test(450U, 320U, true, true, 2U);
    (void)snprintf(path, sizeof(path), "%s/shared/02-click.ppm", dir);
    (void)dump(path);

    measurement_point_t bode_points[31];
    build_curve(&s_fault_matrix[0], bode_points);
    clear_capture();
    (void)ui_show_sweep_bode(bode_points, 31U, s_fault_matrix[0].view.gain_mid_db,
                             s_fault_matrix[0].f_high_hz);
    ui_bode_toggle_highlight();
    (void)snprintf(path, sizeof(path), "%s/shared/03-bode-fit.ppm", dir);
    (void)dump(path);

    clear_capture();
    ui_show_error("扫频错误", "DDS 未就绪", "检查 AD9959 接线",
                  "检查 P3 5V/地", "检查 PD0-PD4", "检查参考时钟",
                  "检查 IO UPDATE");
    (void)snprintf(path, sizeof(path), "%s/shared/10-error-dds.ppm", dir);
    (void)dump(path);

    clear_capture();
    ui_show_error("采集错误", "ADC/DMA 启动失败", "检查 ADC 时钟/DMA",
                  "重新上电重试", "检查 3V3 供电", "检查 TIM6 触发",
                  "检查 DMA1 CH1");
    (void)snprintf(path, sizeof(path), "%s/shared/11-error-acq.ppm", dir);
    (void)dump(path);

    clear_capture();
    ui_show_error("采集错误", "采集超时", "检查 ADC/DMA 时钟",
                  "检查输入信号", "重新上电重试", "降低下限频率",
                  "检查 DDS 输出");
    (void)snprintf(path, sizeof(path), "%s/shared/12-error-timeout.ppm", dir);
    (void)dump(path);

    clear_capture();
    ui_show_error("扫频错误", "无输入信号", "检查 CH1/CH2 接线",
                  "检查 DDS 输出", "输入太小", "检查前端/后端开关",
                  "检查衰减器");
    (void)snprintf(path, sizeof(path), "%s/shared/13-error-signal.ppm", dir);
    (void)dump(path);

    clear_capture();
    ui_show_error("扫频错误", "扫频范围非法", "检查 FMIN/FMAX",
                  "检查点数", "重新构建或复位", "FMIN 必须小于 FMAX",
                  "检查 measurement.h");
    (void)snprintf(path, sizeof(path), "%s/shared/14-error-range.ppm", dir);
    (void)dump(path);
}

static int render_ui_matrix(const char *dir)
{
    ui_init();
    for (unsigned index = 0U;
         index < (unsigned)(sizeof(s_fault_matrix) / sizeof(s_fault_matrix[0]));
         index++) {
        if (!render_case_pages(dir, index, &s_fault_matrix[index])) {
            return 1;
        }
    }
    render_shared_pages(dir);
    printf("ui matrix: %u cases x 3 pages + shared pages\n",
           (unsigned)(sizeof(s_fault_matrix) / sizeof(s_fault_matrix[0])));
    return 0;
}

int main(int argc, char **argv)
{
    if ((argc >= 3) && (strcmp(argv[1], "--ui-matrix") == 0)) {
        return render_ui_matrix(argv[2]);
    }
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
