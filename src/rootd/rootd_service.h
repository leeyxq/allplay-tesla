#pragma once

#include <stdbool.h>

#include <sys/types.h>

// Unprivileged compatibility launcher and foreground media owner share
// the same display reconnection protocol and recovery policy.
bool media_claim(void);
int media_supervise(int (*stop)(void), void (*report)(pid_t, pid_t, unsigned));
bool rootd_service_start(void);
void rootd_service_ready(void);
void rootd_service_stop(void);
