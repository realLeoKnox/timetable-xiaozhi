#pragma once
#include "driver/i2c_master.h"
typedef struct { int als,ps; bool available; } LightSample;
void board_input_init(i2c_master_bus_handle_t bus,i2c_master_dev_handle_t expander);
int board_button(uint32_t now);
bool board_light(uint32_t now,LightSample *v);
