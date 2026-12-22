#pragma once
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
enum { POWER=0x45, UP=0x46, MENU=0x47, PREV=0x44, KEY_OK=0x40, NEXT=0x43,
       MINUS=7, DOWN=0x15, PLUS=9, BACK=0x4a, ZERO=0x42, REPEAT=256 };
typedef struct { int key; TickType_t tick; } KeyEvent;
void start_remote(QueueHandle_t target);
