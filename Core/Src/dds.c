/**
 * @file    dds.c
 * @brief   AD9959 寄存器级驱动：频率调谐字、相位偏移、幅度标度与通道选择。
 *
 * 串行协议（数据手册 Rev. C）：
 *   - 指令字节 bit7 = 1 读 / 0 写，bit6:0 = 寄存器地址；
 *   - 数据 MSB first，长度随寄存器不同；
 *   - CSR(0x00) 的 bit7:4 是通道使能/写选择位，bit2:1 = 串行模式，
 *     这里固定为 00（single-bit 2-wire）；
 *   - 频率/相位/幅度写入后需要 IO_UPDATE 才生效。
 */

#include <math.h>
#include <stddef.h>

#include "dds.h"

/* AD9959 寄存器地址。 */
#define DDS_REG_CSR     0x00u
#define DDS_REG_FR1     0x01u
#define DDS_REG_FR2     0x02u
#define DDS_REG_CFR     0x03u
#define DDS_REG_CFTW0   0x04u
#define DDS_REG_CPOW0   0x05u
#define DDS_REG_ACR     0x06u

/* CSR：通道使能位在 bit7:4，串行模式 00 = 2-wire，MSB first。 */
#define DDS_CSR_CHANNEL_SHIFT 4u
#define DDS_CSR_MODE_2WIRE   0x00u

/* ACR：bit12 = amplitude multiplier enable，bit9:8 是 ASF 高两位。 */
#define DDS_ACR_ASF_ENABLE   0x10u

/* FR1：bit23 = VCO high gain，bit22:18 = PLL multiplier。 */
#define DDS_FR1_VCO_HIGH     (1u << 23)
#define DDS_FR1_PLL_SHIFT    18u
#define DDS_FR1_PLL_MASK     0x1Fu

static const dds_bus_t *s_bus;
static bool             s_ready;
static float            s_programmed_hz;
static uint32_t         s_sysclk_hz;
static uint8_t          s_enabled_mask;

static bool dds_write_register(uint8_t address, const uint8_t *data, uint32_t len)
{
    uint8_t frame[5];

    if ((s_bus == NULL) || (s_bus->write == NULL) || (data == NULL) || (len > 4u)) {
        return false;
    }

    frame[0] = (uint8_t)(address & 0x7Fu); /* bit7 = 0: write */
    for (uint32_t i = 0u; i < len; i++) {
        frame[i + 1u] = data[i];
    }
    return s_bus->write(frame, len + 1u);
}

static bool dds_write_csr(uint8_t channel_mask)
{
    uint8_t csr = (uint8_t)(((channel_mask & 0x0Fu) << DDS_CSR_CHANNEL_SHIFT) |
                            DDS_CSR_MODE_2WIRE);
    return dds_write_register(DDS_REG_CSR, &csr, 1u);
}

static bool dds_select_channels(uint8_t channel_mask)
{
    return dds_write_csr(channel_mask);
}

static bool dds_restore_channels(void)
{
    return dds_write_csr(s_enabled_mask);
}

static bool dds_write_channel_register(uint8_t mask, uint8_t address,
                                       const uint8_t *data, uint32_t len)
{
    if ((mask == 0u) || (s_bus == NULL) || (s_bus->write == NULL)) {
        return false;
    }

    if (!dds_select_channels(mask)) {
        return false;
    }
    if (!dds_write_register(address, data, len)) {
        (void)dds_restore_channels();
        return false;
    }
    return dds_restore_channels();
}

static void dds_apply_update(void)
{
    if (s_bus->io_update != NULL) {
        s_bus->io_update();
    }
}

bool dds_init(const dds_bus_t *bus, const dds_config_t *config)
{
    s_ready = false;
    s_programmed_hz = 0.0f;
    s_sysclk_hz = 0u;
    s_enabled_mask = 0u;
    s_bus = bus;

    if ((bus == NULL) || (bus->write == NULL) || (bus->reset == NULL) ||
        (bus->io_update == NULL) || (bus->delay_ms == NULL) || (config == NULL)) {
        return false;
    }
    if ((config->ref_clk_hz == 0u) || (config->sysclk_hz < config->ref_clk_hz) ||
        (config->sysclk_hz > DDS_MAX_SYSCLK_HZ) || (config->channel_mask == 0u) ||
        (config->channel_mask > 0x0Fu)) {
        return false;
    }

    const uint32_t multiplier = config->sysclk_hz / config->ref_clk_hz;
    if ((multiplier != 1u) && ((multiplier < 4u) || (multiplier > 20u))) {
        return false;
    }
    if ((multiplier * config->ref_clk_hz) != config->sysclk_hz) {
        return false;
    }

    /* 上电复位：RESET 高脉冲后等待内部时钟稳定。 */
    bus->reset(true);
    bus->delay_ms(1u);
    bus->reset(false);
    bus->delay_ms(1u);

    s_enabled_mask = config->channel_mask;
    if (!dds_write_csr(s_enabled_mask)) {
        return false;
    }

    /* FR1：PLL 倍频、VCO 高频段选择。默认电荷泵 75 µA。 */
    uint32_t fr1 = 0u;
    if (multiplier >= 4u) {
        fr1 = ((multiplier & DDS_FR1_PLL_MASK) << DDS_FR1_PLL_SHIFT);
    }
    if (config->sysclk_hz > 255000000u) {
        fr1 |= DDS_FR1_VCO_HIGH;
    }
    const uint8_t fr1_bytes[3] = {
        (uint8_t)(fr1 >> 16),
        (uint8_t)(fr1 >> 8),
        (uint8_t)fr1,
    };
    if (!dds_write_register(DDS_REG_FR1, fr1_bytes, sizeof(fr1_bytes))) {
        return false;
    }
    dds_apply_update();
    if (multiplier >= 4u) {
        bus->delay_ms(1u); /* PLL 锁定典型 1 ms */
    }

    /* 每个使能通道的幅度先置满量程，避免复位后 ASF=0 没有输出。 */
    for (uint8_t channel = 0u; channel < DDS_CHANNEL_COUNT; channel++) {
        if ((s_enabled_mask & (uint8_t)(1u << channel)) == 0u) {
            continue;
        }
        const uint16_t asf = DDS_ASF_MAX;
        const uint8_t acr[3] = {
            0u,
            (uint8_t)(DDS_ACR_ASF_ENABLE | ((asf >> 8) & 0x03u)),
            (uint8_t)(asf & 0xFFu),
        };
        if (!dds_write_channel_register((uint8_t)(1u << channel), DDS_REG_ACR, acr, sizeof(acr))) {
            return false;
        }
    }
    dds_apply_update();

    s_sysclk_hz = config->sysclk_hz;
    s_ready = true;
    return true;
}

float dds_programmed_hz(void)
{
    return s_programmed_hz;
}

static bool dds_write_frequency(uint8_t mask, uint32_t freq_hz)
{
    if (!s_ready || (freq_hz == 0u) ||
        (s_sysclk_hz == 0u) || (freq_hz > (s_sysclk_hz / 2u))) {
        return false;
    }

    /* FTW = round(f_out × 2^32 / f_sysclk)，用 64 位整数避免浮点误差。 */
    const uint64_t scaled = ((uint64_t)freq_hz << 32) + (uint64_t)(s_sysclk_hz / 2u);
    const uint64_t ftw64 = scaled / (uint64_t)s_sysclk_hz;
    if (ftw64 > UINT32_MAX) {
        return false;
    }
    const uint32_t ftw = (uint32_t)ftw64;
    const uint8_t data[4] = {
        (uint8_t)(ftw >> 24),
        (uint8_t)(ftw >> 16),
        (uint8_t)(ftw >> 8),
        (uint8_t)ftw,
    };

    if (!dds_write_channel_register(mask, DDS_REG_CFTW0, data, sizeof(data))) {
        return false;
    }
    dds_apply_update();
    s_programmed_hz = (float)ftw * ((float)s_sysclk_hz / 4294967296.0f);
    return true;
}

bool dds_set_frequency(uint8_t channel, uint32_t freq_hz)
{
    return (channel < DDS_CHANNEL_COUNT) &&
           dds_write_frequency((uint8_t)(1u << channel), freq_hz);
}

bool dds_set_enabled_frequency(uint32_t freq_hz)
{
    return dds_write_frequency(s_enabled_mask, freq_hz);
}

static bool dds_write_amplitude(uint8_t mask, uint16_t asf)
{
    if (!s_ready || (asf > DDS_ASF_MAX)) {
        return false;
    }

    const uint8_t data[3] = {
        0u, /* amplitude ramp rate */
        (uint8_t)(DDS_ACR_ASF_ENABLE | ((asf >> 8) & 0x03u)),
        (uint8_t)(asf & 0xFFu),
    };

    if (!dds_write_channel_register(mask, DDS_REG_ACR, data, sizeof(data))) {
        return false;
    }
    dds_apply_update();
    return true;
}

bool dds_set_amplitude(uint8_t channel, uint16_t asf)
{
    return (channel < DDS_CHANNEL_COUNT) &&
           dds_write_amplitude((uint8_t)(1u << channel), asf);
}

bool dds_set_enabled_amplitude(uint16_t asf)
{
    return dds_write_amplitude(s_enabled_mask, asf);
}

bool dds_set_phase(uint8_t channel, float phase_deg)
{
    if (!s_ready || (channel >= DDS_CHANNEL_COUNT) || !isfinite(phase_deg)) {
        return false;
    }

    float normalized = fmodf(phase_deg, 360.0f);
    if (normalized < 0.0f) {
        normalized += 360.0f;
    }
    long code = lroundf(normalized * ((float)DDS_POW_MAX + 1.0f) / 360.0f);
    if (code > (long)DDS_POW_MAX) {
        code = (long)DDS_POW_MAX;
    }
    const uint16_t pow_code = (uint16_t)code;
    const uint8_t data[2] = {
        (uint8_t)(pow_code >> 8),
        (uint8_t)pow_code,
    };

    if (!dds_write_channel_register((uint8_t)(1u << channel), DDS_REG_CPOW0, data, sizeof(data))) {
        return false;
    }
    dds_apply_update();
    return true;
}

bool dds_set_channel_mask(uint8_t mask)
{
    if (!s_ready || (mask > 0x0Fu)) {
        return false;
    }
    if (!dds_write_csr(mask)) {
        return false;
    }
    s_enabled_mask = mask;
    return true;
}

bool dds_is_ready(void)
{
    return s_ready;
}

uint32_t dds_sysclk_hz(void)
{
    return s_sysclk_hz;
}
