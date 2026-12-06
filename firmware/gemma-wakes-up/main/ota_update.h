#pragma once

#include <stdint.h>

void ota_init(void);
void ota_set_gate(int allowed);
void ota_request(int apply);
void ota_poll_health(uint32_t uptime_ms, int init_ok);
const char *ota_version(void);
