#include "ps4_sys.h"
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

int sceKernelDlsym(int handle, const char *symbol, void **addrp);
int sceKernelGetCpuTemperature(int *temp);
int sceNetInit(void);
int sceNetCtlInit(void);

typedef struct {
    char pad[45];
    char msg[3075];
} notify_req_t;

void ps4_net_init(void) {
    sceNetInit();
    sceNetCtlInit();
}

void ps4_notify(const char *msg) {
    static int (*fn)(int, void *, size_t, int) = NULL;
    if (!fn) sceKernelDlsym(0x2001, "sceKernelSendNotificationRequest", (void **)&fn);
    if (!fn) return;
    notify_req_t r;
    memset(&r, 0, sizeof(r));
    strncpy(r.msg, msg, sizeof(r.msg) - 1);
    fn(0, &r, sizeof(r), 0);
}

int ps4_get_temp(void) {
    int t = 0;
    return (sceKernelGetCpuTemperature(&t) == 0) ? t : -1;
}

int ps4_set_fan(int celsius) {
    if (celsius < 50) celsius = 50;
    if (celsius > 85) celsius = 85;
    int (*fn_fan)(int) = NULL;
    sceKernelDlsym(0x2001, "sceKernelSetFanConfig", (void **)&fn_fan);
    return fn_fan ? fn_fan(celsius) : -1;
}

void ps4_reboot(void) {
    int (*fn_reb)(void) = NULL;
    sceKernelDlsym(0x2001, "sceKernelReboot", (void **)&fn_reb);
    if (fn_reb) fn_reb();
}

void ps4_get_ip(char *buf, int len) {
    if (!buf || len <= 0) return;
    strncpy(buf, "0.0.0.0", (size_t)len);
    buf[len - 1] = '\0';

    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return;

    struct sockaddr_in dst = {0}, loc = {0};
    socklen_t sl = sizeof(loc);
    dst.sin_family = AF_INET;
    dst.sin_port = htons(53);
    dst.sin_addr.s_addr = htonl(0x08080808);

    if (connect(s, (struct sockaddr *)&dst, sizeof(dst)) == 0 &&
        getsockname(s, (struct sockaddr *)&loc, &sl) == 0) {
        inet_ntop(AF_INET, &loc.sin_addr, buf, (socklen_t)len);
    }
    close(s);
}

int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen) {
    (void)data;
    static int (*fn_rand)(void *, size_t) = NULL;
    if (!fn_rand) {
        sceKernelDlsym(0x2001, "sceKernelGetRandomNumber", (void **)&fn_rand);
    }

    if (fn_rand) {
        size_t done = 0;
        while (done < len) {
            size_t chunk = (len - done > 64) ? 64 : (len - done);
            if (fn_rand(output + done, chunk) != 0) break;
            done += chunk;
        }
        if (done == len) {
            *olen = len;
            return 0;
        }
    }

    struct timespec ts = {0};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t seed = ((uint64_t)ts.tv_sec << 32) ^ (uint64_t)ts.tv_nsec ^ (uintptr_t)output;
    for (size_t i = 0; i < len; i++) {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        output[i] = (unsigned char)(seed & 0xFF);
    }
    *olen = len;
    return 0;
}
