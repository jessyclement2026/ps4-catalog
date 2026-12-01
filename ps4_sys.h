#pragma once

void ps4_net_init(void);
void ps4_notify(const char *msg);
int  ps4_get_temp(void);
int  ps4_set_fan(int celsius);
void ps4_reboot(void);
void ps4_get_ip(char *buf, int len);
