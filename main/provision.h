#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef enum { NET_NORMAL, NET_PORTAL, NET_SUBMIT, NET_VERIFY, NET_SAVED, NET_ERROR } net_phase_t;
void net_init(void);
bool net_online(void);
void net_open(void);
void net_cancel(void);
bool net_poll(void);
net_phase_t net_phase(void);
const char *net_name(void);
const char *net_pin(void);
int net_remaining(void);
