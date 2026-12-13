#ifndef SAMPLE_PLAN_H
#define SAMPLE_PLAN_H

#include <stdint.h>

/* TIM6 来自 170 MHz / (PSC + 1)，PSC=4。周期单位为计数器时钟。 */
#define SAMPLE_TIMER_HZ 34000000u
#define SAMPLE_MIN_TICKS 34u

uint32_t sample_period_ticks(uint32_t frequency_hz);

#endif
