/* Decode actual GPIO writes at rising SCLK edges, including a late-powered DDS. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "stm32g4xx_hal.h"
#include "dds_board.h"

static unsigned cs = 1, clk, data, bits, reset, updates;
static uint8_t frame[5];
static bool pending_pll, pll, pending_tone, tone;

void HAL_Delay(uint32_t ms) { (void)ms; }

void HAL_GPIO_WritePin(void *port, uint16_t pin, unsigned state)
{
    assert(port == GPIOD);
    switch (pin) {
    case GPIO_PIN_4:
        assert(cs && !clk);
        reset = state;
        if (reset) {
            pending_pll = pll = pending_tone = tone = false;
            updates = 0;
        }
        break;
    case GPIO_PIN_0:
        assert(!clk);
        data = state;
        break;
    case GPIO_PIN_1:
        if (state && !clk) {
            assert(!reset && !cs && bits < 40);
            frame[bits / 8] = (uint8_t)((frame[bits / 8] << 1) | data);
            bits++;
        }
        clk = state;
        break;
    case GPIO_PIN_2:
        assert(!clk && cs != state);
        cs = state;
        if (!cs) {
            bits = 0;
            memset(frame, 0, sizeof(frame));
        } else if (frame[0] == 1) {
            assert(bits == 32 && !memcmp(frame, "\x01\xd0\x00\x00", 4));
            pending_pll = true;
        } else if (frame[0] == 4) {
            assert(pll && bits == 40 && !memcmp(frame, "\x04\x00\x00\x21\x8e", 5));
            pending_tone = true;
        } else if (frame[0] == 0) {
            assert(bits == 16 && (frame[1] == 16 || frame[1] == 32 || frame[1] == 48));
        } else {
            assert(bits == 32 && !memcmp(frame, "\x06\x00\x13\xff", 4));
        }
        break;
    case GPIO_PIN_3:
        assert(cs && !clk);
        if (state) {
            updates++;
            pll |= pending_pll;
            tone |= pending_tone;
            pending_pll = pending_tone = false;
        }
        break;
    default:
        assert(false);
    }
}

int main(void)
{
    assert(dds_board_init() && pll);
    pll = false;  /* external power cycle, MCU still running */
    assert(dds_board_hold(1000, 1023));
    assert(cs && !reset && pll && tone && updates == 4);
    puts("ok   DDS GPIO PLL recovery and 1 kHz hold");
    return 0;
}
