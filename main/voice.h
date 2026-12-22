#pragma once
#include "driver/i2c_master.h"
typedef enum { V_IDLE,V_BIND,V_OPEN,V_LISTEN,V_THINK,V_SPEAK,V_ERROR,V_HEARD } VoiceMode;
typedef struct {VoiceMode mode;char code[20];} VoiceUI;
void voice_start(i2c_master_bus_handle_t bus,i2c_master_dev_handle_t xl);
VoiceUI voice_status(void);
void voice_enable(bool ok);
void voice_click(void);
void voice_cancel(void);
int timetable_mcp_query(int day_offset,bool full_week,char *out,int cap);
