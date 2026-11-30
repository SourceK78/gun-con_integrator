#pragma once

#include <stdbool.h>

#include "guncon3_host.h"
#include "settings.h"

// Shared calibration API for the Saturn and Dreamcast NCM web-config modes.
void console_webconfig_bind(settings_t *settings, guncon3_snapshot_t *snapshot, const char *target_name);
bool console_webconfig_reboot_due(void);
