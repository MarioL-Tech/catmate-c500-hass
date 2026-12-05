#pragma once

#include <stdbool.h>
#include <stdint.h>

void catmate_hw_init(void);
bool catmate_hw_request_turn(void);
bool catmate_hw_aligned(void);
void catmate_hw_motor(bool on);
bool catmate_hw_buzzer(bool on);
bool catmate_hw_idle(void);
uint64_t catmate_hw_now_ms(void);
void catmate_hw_wait_tick(void);
