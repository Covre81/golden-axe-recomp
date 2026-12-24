#ifndef CMD_SERVER_STUB_H
#define CMD_SERVER_STUB_H
#include <stdio.h>
static char s_cmd_last[512];
static inline void cmd_send_response(const char *json) { snprintf(s_cmd_last, sizeof s_cmd_last, "%s", json); }
#endif