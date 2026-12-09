#pragma once

#include <stdint.h>

void radio_init(void);
void radio_poll(int quiet, uint32_t dt_ms);
void radio_status(void);
void radio_reset(void);

int radio_online(void);
int radio_show_pop(void);
const char *radio_pop(void);
const char *radio_service_name(void);
const char *radio_ip(void);
const char *radio_prov_state(void);
