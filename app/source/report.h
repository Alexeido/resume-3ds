// Sends the log to the app's page on GitHub, as an issue. It is public: only when the user says so.
#pragma once
#include "proto.h"

// `about`: version and console. status 201: it is in issue `number`. Other: it can't be done with this access.
SsResult reportSend(const SsConfig *cfg, const char *about, const char *plugins, int *status, uint32_t *number);
