// main.c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <dirent.h>
#include <netinet/in.h>
#include <curl/curl.h>

#include "ps4_sys.h"
#include "web_ui.h"

#define PORT 8000
#define SHUTDOWN_PORT 8001

static int curl_ready = 0;

static void http_send(int sock, const char *type, const void *body, size_t len) {
    char hdr[256];
    int hlen = snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
        type, len);
    if (hlen > 0) send(sock, hdr, (size_t)hlen, 0);

    const char *p = (const char *)body;
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(sock, p + sent, len - sent, 0);
        if (n <= 0) break;
        sent += (size_t)n;
    }
}

static void url_decode(char *dst, const char *src, size_t dst_size) {
    size_t i = 0;
    while (*src && i + 1 < dst_size) {
        if (*src == '%' && isxdigit((unsigned char)*(src + 1)) && isxdigit((unsigned char)*(src + 2))) {
            char hex[4] = { *(src + 1), *(src + 2), '\0', '\0' };
            dst[i++] = (char)strtol(hex, NULL, 16);
            src += 3;
        } else if (*src == '+') {
            dst[i++] = ' ';
            src++;
        } else {
            dst[i++] = *src++;
        }
    }
    dst[i] = '\0';
}

static int extract_query_param(const char *req, const char *key, char *out, size_t out_size) {
    out[0] = '\0';
    const char *line_end = strpbrk(req, "\r\n");
    size_t line_len = line_end ? (size_t)(line_end - req) : strlen(req);

    char pattern[64];
    snprintf(pattern, sizeof(pattern), "%s=", key);
    size_t plen = strlen(pattern);

    const char *p = req;
    while (p < req + line_len) {
        const char *m = strstr(p, pattern);
        if (!m || m >= req + line_len) return 0;
        if (m > req && (*(m - 1) == '?' || *(m - 1) == '&')) {
            const char *val = m + plen;
            const char *end = strpbrk(val, " &\r\n");
            size_t elen = end ? (size_t)(end - val) : (size_t)((req + line_len) - val);
            if (elen == 0) return 0;

            char enc[2048];
            if (elen >= sizeof(enc)) elen = sizeof(enc) - 1;
            memcpy(enc, val, elen);
            enc[elen] = '\0';
            url_decode(out, enc, out_size);
            return 1;
        }
        p = m + plen;
    }
    return 0;
}

static int extract_feed_url(const char *req, char *out, size_t out_size) {
    char dec[2048];
    if (!extract_query_param(req, "url", dec, sizeof(dec))) return 0;
    if (!strncmp(dec, "http://", 7) || !strncmp(dec, "https://", 8)) {
        strncpy(out, dec, out_size - 1);
        out[out_size - 1] = '\0';
        return 1;
    }
    return 0;
}

static struct {
    int active;
    int stop;
    char url[2048];
    char name[256];
    char file[512];
    char error[256];
    curl_off_t dl_now;
    curl_off_t dl_total;
    curl_off_t last_notified;
} dl_state = {0};

static int has_saved_cookie(void) {
    FILE *f = fopen("/data/ps4-catalog/cookie.txt", "r");
    if (!f) return 0;
    char buf[64] = {0};
    size_t r = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    for (size_t i = 0; i < r; i++) {
        if (!isspace((unsigned char)buf[i])) return 1;
    }
    return 0;
}

static void apply_cookie_file(CURL *curl) {
    FILE *f = fopen("/data/ps4-catalog/cookie.txt", "r");
    if (!f) return;
    char buf[4096] = {0};
    size_t r = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    while (r > 0 && (buf[r - 1] == '\r' || buf[r - 1] == '\n' || buf[r - 1] == ' ')) buf[--r] = '\0';
    if (r > 0) {
        curl_easy_setopt(curl, CURLOPT_COOKIEFILE, "");
        curl_easy_setopt(curl, CURLOPT_UNRESTRICTED_AUTH, 1L);
        curl_easy_setopt(curl, CURLOPT_COOKIE, buf);
    }
}

static size_t file_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    return fwrite(ptr, size, nmemb, (FILE *)userdata);
}

static int stream_catalog_to_disk(const char *url, const char *dest_path, char *err, size_t err_size) {
    if (!curl_ready) {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
            snprintf(err, err_size, "curl_global_init failed");
            return 0;
        }
        curl_ready = 1;
    }

    mkdir("/data/ps4-catalog", 0777);
    char tmp_path[512];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", dest_path);

    FILE *fp = fopen(tmp_path, "wb");
    if (!fp) {
        snprintf(err, err_size, "Cannot open cache file for writing");
        return 0;
    }

    CURL *curl = curl_easy_init();
    if (!curl) {
        fclose(fp);
        unlink(tmp_path);
        snprintf(err, err_size, "curl_easy_init failed");
        return 0;
    }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, file_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_IPRESOLVE, CURL_IPRESOLVE_V4);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 60L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36");
    curl_easy_setopt(curl, CURLOPT_AUTOREFERER, 1L);
    apply_cookie_file(curl);

    CURLcode res = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(curl);
    fflush(fp);
    fclose(fp);

    if (res != CURLE_OK) {
        unlink(tmp_path);
        snprintf(err, err_size, "cURL: %s", curl_easy_strerror(res));
        return 0;
    }
    if (status < 200 || status >= 300) {
        unlink(tmp_path);
        snprintf(err, err_size, "HTTP %ld", status);
        return 0;
    }

    unlink(dest_path);
    if (rename(tmp_path, dest_path) != 0) {
        unlink(tmp_path);
        snprintf(err, err_size, "Failed to finalize cache file");
        return 0;
    }
    return 1;
}

static void send_file_stream(int sock, const char *type, const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz <= 0) { fclose(fp); return; }

    char hdr[256];
    int hlen = snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %ld\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
        type, sz);
    if (hlen > 0) send(sock, hdr, (size_t)hlen, 0);

    char buf[65536];
    size_t r;
    while ((r = fread(buf, 1, sizeof(buf), fp)) > 0) {
        size_t sent = 0;
        while (sent < r) {
            ssize_t n = send(sock, buf + sent, r - sent, 0);
            if (n <= 0) { fclose(fp); return; }
            sent += (size_t)n;
        }
    }
    fclose(fp);
}

static int progress_cb(void *clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow) {
    (void)clientp; (void)ultotal; (void)ulnow;
    if (dl_state.stop) return 1;

    dl_state.dl_now = dlnow;
    dl_state.dl_total = dltotal;

    if (dlnow - dl_state.last_notified >= 50LL * 1024 * 1024) {
        dl_state.last_notified = dlnow;
        char note[128];
        double mb_now = (double)dlnow / (1024.0 * 1024.0);
        if (dltotal > 0) {
            double mb_tot = (double)dltotal / (1024.0 * 1024.0);
            int pct = (int)((dlnow * 100) / dltotal);
            snprintf(note, sizeof(note), "Downloading %s: %d%% (%.0f / %.0f MB)", dl_state.name, pct, mb_now, mb_tot);
        } else {
            snprintf(note, sizeof(note), "Downloading %s: %.0f MB", dl_state.name, mb_now);
        }
        ps4_notify(note);
    }
    return 0;
}

static void *download_worker(void *arg) {
    (void)arg;
    if (!curl_ready) {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK) curl_ready = 1;
    }

    mkdir("/data/pkg", 0777);

    char safe_name[256] = {0};
    size_t j = 0;
    for (size_t i = 0; dl_state.name[i] && j + 1 < sizeof(safe_name); i++) {
        unsigned char ch = (unsigned char)dl_state.name[i];
        safe_name[j++] = (isalnum(ch) || ch == '-' || ch == '_' || ch == '.') ? (char)ch : '_';
    }
    if (j == 0) strcpy(safe_name, "package");

    if (j >= 4 && strcasecmp(safe_name + j - 4, ".pkg") == 0) {
        safe_name[j - 4] = '\0';
    }

    snprintf(dl_state.file, sizeof(dl_state.file), "/data/pkg/%s.pkg", safe_name);
    for (int idx = 1; access(dl_state.file, F_OK) == 0 && idx < 1000; idx++) {
        snprintf(dl_state.file, sizeof(dl_state.file), "/data/pkg/%s (%d).pkg", safe_name, idx);
    }

    dl_state.dl_now = 0;
    dl_state.dl_total = 0;
    dl_state.last_notified = 0;

    FILE *fp = fopen(dl_state.file, "wb");
    if (!fp) {
        snprintf(dl_state.error, sizeof(dl_state.error), "Cannot open %s", dl_state.file);
        dl_state.active = 0;
        return NULL;
    }

    CURL *curl = curl_easy_init();
    if (!curl) {
        fclose(fp);
        unlink(dl_state.file);
        snprintf(dl_state.error, sizeof(dl_state.error), "curl_easy_init failed");
        dl_state.active = 0;
        return NULL;
    }

    curl_easy_setopt(curl, CURLOPT_URL, dl_state.url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, file_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_IPRESOLVE, CURL_IPRESOLVE_V4);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 60L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36");
    curl_easy_setopt(curl, CURLOPT_AUTOREFERER, 1L);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress_cb);
    apply_cookie_file(curl);

    CURLcode res = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(curl);
    fclose(fp);

    if (dl_state.stop) {
        unlink(dl_state.file);
        dl_state.dl_now = 0;
        dl_state.dl_total = 0;
        ps4_notify("Download stopped and removed");
    } else if (res != CURLE_OK) {
        unlink(dl_state.file);
        snprintf(dl_state.error, sizeof(dl_state.error), "cURL: %s", curl_easy_strerror(res));
        ps4_notify("Download error");
    } else if (status < 200 || status >= 300) {
        unlink(dl_state.file);
        snprintf(dl_state.error, sizeof(dl_state.error), "HTTP %ld", status);
        ps4_notify("Download HTTP error");
    } else {
        ps4_notify("PKG download finished!");
    }

    dl_state.active = 0;
    return NULL;
}

/* PS4 native package installer via libSceBgft.sprx + libSceAppInstUtil */
struct bgft_init_params {
    void *heap;
    size_t heapSize;
};

struct bgft_download_param {
    int user_id;
    int entitlement_type;
    const char *id;
    const char *content_url;
    const char *content_ex_url;
    const char *content_name;
    const char *icon_path;
    const char *sku_id;
    int option;
    const char *playgo_scenario_id;
    const char *release_date;
    const char *package_type;
    const char *package_sub_type;
    unsigned long package_size;
};

struct bgft_download_param_ex {
    struct bgft_download_param param;
    unsigned int slot;
};

extern int sceKernelLoadStartModule(const char *moduleFileName, size_t args, const void *argp, uint32_t flags, void *opt, int *pRes);
extern int sceKernelDlsym(int handle, const char *symbol, void **addrp);
extern int sceAppInstUtilInitialize(void);
extern int sceAppInstUtilGetTitleIdFromPkg(const char *pkgPath, char *titleId, int *isApp);

static int (*fn_BgftIntInit)(struct bgft_init_params *params) = NULL;
static int (*fn_BgftIntRegisterTaskByStorageEx)(struct bgft_download_param_ex *params, int *task_id) = NULL;
static int (*fn_BgftIntStartTask)(int task_id) = NULL;
static int bgft_ready = 0;

static int ps4_install_pkg(const char *pkg_path, char *err, size_t err_size) {
    if (!bgft_ready) {
        sceKernelLoadStartModule("/system/common/lib/libSceAppInstUtil.sprx", 0, NULL, 0, NULL, NULL);
        sceAppInstUtilInitialize();

        int bgft_mod = sceKernelLoadStartModule("/system/common/lib/libSceBgft.sprx", 0, NULL, 0, NULL, NULL);
        if (bgft_mod < 0) {
            snprintf(err, err_size, "Failed to load libSceBgft (0x%08X)", bgft_mod);
            return 0;
        }
        /* Resolve via standard PS4 NIDs for SceBgft */
        sceKernelDlsym(bgft_mod, "10000000000", (void **)&fn_BgftIntInit);
        if (!fn_BgftIntInit) sceKernelDlsym(bgft_mod, "v4265465465", (void **)&fn_BgftIntInit);
        sceKernelDlsym(bgft_mod, "sceBgftServiceIntInit", (void **)&fn_BgftIntInit);
        sceKernelDlsym(bgft_mod, "sceBgftServiceIntDownloadRegisterTaskByStorageEx", (void **)&fn_BgftIntRegisterTaskByStorageEx);
        sceKernelDlsym(bgft_mod, "sceBgftServiceIntDownloadStartTask", (void **)&fn_BgftIntStartTask);

        /* Fallback to exact OpenOrbis NID strings if plain names aren't exported */
        if (!fn_BgftIntInit) sceKernelDlsym(bgft_mod, "50000000000", (void **)&fn_BgftIntInit);
        if (!fn_BgftIntInit) sceKernelDlsym(bgft_mod, "e+8+8+8+8+8+", (void **)&fn_BgftIntInit);

        if (!fn_BgftIntRegisterTaskByStorageEx || !fn_BgftIntStartTask) {
            snprintf(err, err_size, "BGFT symbols unavailable (use GoldHEN Package Installer)");
            return 0;
        }

        if (fn_BgftIntInit) {
            static uint8_t bgft_heap[1024 * 1024];
            struct bgft_init_params ip = { .heap = bgft_heap, .heapSize = sizeof(bgft_heap) };
            fn_BgftIntInit(&ip);
        }
        bgft_ready = 1;
    }

    /* Convert /data/pkg/... to /user/data/pkg/... for SceShellCore */
    char real_path[600];
    if (!strncmp(pkg_path, "/data/", 6)) {
        snprintf(real_path, sizeof(real_path), "/user%s", pkg_path);
    } else {
        snprintf(real_path, sizeof(real_path), "%s", pkg_path);
    }

    struct stat st;
    if (stat(real_path, &st) != 0) {
        snprintf(err, err_size, "File not found: %s", real_path);
        return 0;
    }

    char title_id[16] = {0};
    int is_app = 0;
    if (sceAppInstUtilGetTitleIdFromPkg(real_path, title_id, &is_app) != 0) {
        snprintf(err, err_size, "Invalid PKG header");
        return 0;
    }

    /* Read 36-char Content ID directly from PKG header offset 0x40 */
    char content_id[48] = {0};
    FILE *fp = fopen(real_path, "rb");
    if (fp) {
        if (fseek(fp, 0x40, SEEK_SET) == 0) {
            fread(content_id, 1, 36, fp);
        }
        fclose(fp);
    }
    if (!content_id[0]) snprintf(content_id, sizeof(content_id), "IV0000-%s_00-0000000000000000", title_id);

    const char *fname = strrchr(real_path, '/');
    fname = fname ? fname + 1 : real_path;

    struct bgft_download_param_ex task = {
        .param = {
            .user_id = 0x10000000,
            .entitlement_type = 5,
            .id = content_id,
            .content_url = real_path,
            .content_ex_url = "",
            .content_name = fname,
            .icon_path = "",
            .sku_id = "",
            .option = 0,
            .playgo_scenario_id = "",
            .release_date = "",
            .package_type = "",
            .package_sub_type = "",
            .package_size = (unsigned long)st.st_size
        },
        .slot = 0
    };

    int task_id = -1;
    int reg_ret = fn_BgftIntRegisterTaskByStorageEx(&task, &task_id);
    if (reg_ret != 0) {
        snprintf(err, err_size, "BGFT register failed (0x%08X)", reg_ret);
        return 0;
    }

    int start_ret = fn_BgftIntStartTask(task_id);
    if (start_ret != 0) {
        snprintf(err, err_size, "BGFT start failed (0x%08X)", start_ret);
        return 0;
    }
    return 1;
}

static void send_pkg_list(int sock) {
    mkdir("/data/pkg", 0777);
    DIR *d = opendir("/data/pkg");
    if (!d) {
        const char *empty = "[]";
        http_send(sock, "application/json; charset=utf-8", empty, 2);
        return;
    }

    size_t cap = 65536, len = 0;
    char *json = malloc(cap);
    if (!json) { closedir(d); return; }
    json[len++] = '[';

    struct dirent *ent;
    int first = 1;
    while ((ent = readdir(d)) != NULL) {
        size_t nlen = strlen(ent->d_name);
        if (nlen < 5 || strcasecmp(ent->d_name + nlen - 4, ".pkg") != 0) continue;

        char full[512];
        snprintf(full, sizeof(full), "/data/pkg/%s", ent->d_name);
        if (dl_state.active && strcmp(full, dl_state.file) == 0) continue;

        struct stat st;
        if (stat(full, &st) != 0 || !S_ISREG(st.st_mode)) continue;

        if (len + 1024 >= cap) {
            cap *= 2;
            char *nb = realloc(json, cap);
            if (!nb) break;
            json = nb;
        }

        char esc[512];
        size_t ej = 0;
        for (size_t i = 0; ent->d_name[i] && ej + 2 < sizeof(esc); i++) {
            char ch = ent->d_name[i];
            if (ch == '"' || ch == '\\') esc[ej++] = '\\';
            esc[ej++] = ch;
        }
        esc[ej] = '\0';

        len += (size_t)snprintf(json + len, cap - len, "%s{\"name\":\"%s\",\"size\":%lld}",
                                first ? "" : ",", esc, (long long)st.st_size);
        first = 0;
    }
    closedir(d);
    json[len++] = ']';
    json[len] = '\0';

    http_send(sock, "application/json; charset=utf-8", json, len);
    free(json);
}

static int create_listener(uint16_t port) {
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return -1;
    int opt = 1, sndbuf = 65536;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    setsockopt(s, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf));

    struct sockaddr_in addr = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_ANY), .sin_port = htons(port) };
    if (bind(s, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(s, 8) < 0) {
        close(s);
        return -1;
    }
    return s;
}

int main(void) {
    ps4_notify("Starting Catalog Payload...");
    ps4_net_init();
    mkdir("/data/ps4-catalog", 0777);

    int srv = create_listener(PORT);
    int stop_srv = create_listener(SHUTDOWN_PORT);
    if (srv < 0 || stop_srv < 0) {
        ps4_notify("Catalog server: bind failed");
        if (srv >= 0) close(srv);
        if (stop_srv >= 0) close(stop_srv);
        return 1;
    }

    char ip[INET_ADDRSTRLEN], msg[128];
    ps4_get_ip(ip, sizeof(ip));
    snprintf(msg, sizeof(msg), "Catalog UI: http://%s:%d\nor http://127.0.0.1:%d (Kill: %d)", ip, PORT, PORT, SHUTDOWN_PORT);
    ps4_notify(msg);

    int max_fd = (srv > stop_srv) ? srv : stop_srv;

    while (1) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(srv, &rfds);
        FD_SET(stop_srv, &rfds);

        if (select(max_fd + 1, &rfds, NULL, NULL, NULL) < 0) break;

        if (FD_ISSET(stop_srv, &rfds)) {
            int c = accept(stop_srv, NULL, NULL);
            if (c >= 0) {
                const char *bye = "{\"status\":\"shutting down\"}\n";
                http_send(c, "application/json; charset=utf-8", bye, strlen(bye));
                close(c);
            }
            ps4_notify("Catalog payload shutting down...");
            break;
        }

        if (FD_ISSET(srv, &rfds)) {
            int c = accept(srv, NULL, NULL);
            if (c < 0) break;

            char req[4096] = {0};
            ssize_t n = recv(c, req, sizeof(req) - 1, 0);

            if (n > 0 && (!strncmp(req, "GET /games ", 11) || !strncmp(req, "GET /games?", 11))) {
                char feed_url[2048] = {0}, refresh_flag[16] = {0}, err_msg[256] = {0};
                extract_query_param(req, "refresh", refresh_flag, sizeof(refresh_flag));
                int force_refresh = (strcmp(refresh_flag, "1") == 0);
                const char *cache_path = "/data/ps4-catalog/catalog_cache.json";

                if (!extract_feed_url(req, feed_url, sizeof(feed_url))) {
                    const char *missing = "{\"error\":\"No valid http/https feed URL provided\"}";
                    http_send(c, "application/json; charset=utf-8", missing, strlen(missing));
                } else {
                    if (force_refresh || access(cache_path, F_OK) != 0) {
                        if (!stream_catalog_to_disk(feed_url, cache_path, err_msg, sizeof(err_msg))) {
                            char err_json[384];
                            snprintf(err_json, sizeof(err_json), "{\"error\":\"%s\"}", err_msg);
                            http_send(c, "application/json; charset=utf-8", err_json, strlen(err_json));
                            close(c);
                            continue;
                        }
                    }
                    send_file_stream(c, "application/json; charset=utf-8", cache_path);
                }
            } else if (n > 0 && !strncmp(req, "GET /clear-cache", 16)) {
                unlink("/data/ps4-catalog/catalog_cache.json");
                const char *ok = "{\"status\":\"cleared\"}";
                http_send(c, "application/json; charset=utf-8", ok, strlen(ok));
            } else if (n > 0 && (!strncmp(req, "GET /status ", 12) || !strncmp(req, "GET /status?", 12))) {
                char sjson[1024];
                snprintf(sjson, sizeof(sjson),
                    "{\"active\":%d,\"has_cookie\":%d,\"name\":\"%s\",\"file\":\"%s\",\"now\":%lld,\"total\":%lld,\"error\":\"%s\"}",
                    dl_state.active, has_saved_cookie(),
                    dl_state.name, dl_state.file, (long long)dl_state.dl_now, (long long)dl_state.dl_total, dl_state.error);
                http_send(c, "application/json; charset=utf-8", sjson, strlen(sjson));
            } else if (n > 0 && (!strncmp(req, "GET /stop", 9) || !strncmp(req, "POST /stop", 10))) {
                if (dl_state.active) {
                    dl_state.stop = 1;
                } else if (dl_state.file[0]) {
                    unlink(dl_state.file);
                    dl_state.dl_now = 0;
                    dl_state.dl_total = 0;
                    dl_state.error[0] = '\0';
                }
                const char *ok = "{\"status\":\"ok\"}";
                http_send(c, "application/json; charset=utf-8", ok, strlen(ok));
            } else if (n > 0 && !strncmp(req, "POST /cookie", 12)) {
                mkdir("/data/ps4-catalog", 0777);
                const char *body = strstr(req, "\r\n\r\n");
                FILE *f = fopen("/data/ps4-catalog/cookie.txt", "w");
                if (!f) {
                    const char *err = "{\"error\":\"Failed to save cookie file\"}";
                    http_send(c, "application/json; charset=utf-8", err, strlen(err));
                } else {
                    const char *val = body ? body + 4 : "";
                    fprintf(f, "%s", val);
                    fclose(f);
                    const char *ok = "{\"status\":\"ok\"}";
                    ps4_notify(val[0] ? "Session cookie saved!" : "Session cookie cleared");
                    http_send(c, "application/json; charset=utf-8", ok, strlen(ok));
                }
            } else if (n > 0 && (!strncmp(req, "GET /pkgs ", 10) || !strncmp(req, "GET /pkgs?", 10))) {
                send_pkg_list(c);
            } else if (n > 0 && (!strncmp(req, "GET /install?", 13) || !strncmp(req, "POST /install?", 14))) {
                char fname[256] = {0}, full[512], err_msg[256] = {0};
                if (!extract_query_param(req, "file", fname, sizeof(fname)) || strchr(fname, '/') || strstr(fname, "..")) {
                    const char *bad = "{\"error\":\"Invalid package filename\"}";
                    http_send(c, "application/json; charset=utf-8", bad, strlen(bad));
                } else {
                    snprintf(full, sizeof(full), "/data/pkg/%s", fname);
                    ps4_notify("Starting PKG installation...");
                    if (ps4_install_pkg(full, err_msg, sizeof(err_msg))) {
                        const char *ok = "{\"status\":\"installing\"}";
                        ps4_notify("PKG queued for install!");
                        http_send(c, "application/json; charset=utf-8", ok, strlen(ok));
                    } else {
                        char err_json[384];
                        snprintf(err_json, sizeof(err_json), "{\"error\":\"%s\"}", err_msg);
                        http_send(c, "application/json; charset=utf-8", err_json, strlen(err_json));
                    }
                }
            } else if (n > 0 && (!strncmp(req, "GET /delete-pkg?", 16) || !strncmp(req, "POST /delete-pkg?", 17))) {
                char fname[256] = {0}, full[512];
                if (!extract_query_param(req, "file", fname, sizeof(fname)) || strchr(fname, '/') || strstr(fname, "..")) {
                    const char *bad = "{\"error\":\"Invalid package filename\"}";
                    http_send(c, "application/json; charset=utf-8", bad, strlen(bad));
                } else {
                    snprintf(full, sizeof(full), "/data/pkg/%s", fname);
                    if (unlink(full) == 0) {
                        const char *ok = "{\"status\":\"deleted\"}";
                        http_send(c, "application/json; charset=utf-8", ok, strlen(ok));
                    } else {
                        const char *err = "{\"error\":\"Failed to delete file\"}";
                        http_send(c, "application/json; charset=utf-8", err, strlen(err));
                    }
                }
            } else if (n > 0 && (!strncmp(req, "GET /download ", 14) || !strncmp(req, "GET /download?", 14))) {
                if (dl_state.active) {
                    const char *busy = "{\"error\":\"A download is already running. Stop it first.\"}";
                    http_send(c, "application/json; charset=utf-8", busy, strlen(busy));
                } else {
                    char dl_url[2048] = {0}, dl_name[256] = {0};
                    if (!extract_query_param(req, "url", dl_url, sizeof(dl_url)) ||
                        (strncmp(dl_url, "http://", 7) != 0 && strncmp(dl_url, "https://", 8) != 0)) {
                        const char *missing = "{\"error\":\"Invalid download URL\"}";
                        http_send(c, "application/json; charset=utf-8", missing, strlen(missing));
                    } else {
                        if (!extract_query_param(req, "name", dl_name, sizeof(dl_name))) strcpy(dl_name, "package");
                        dl_state.dl_now = 0;
                        dl_state.dl_total = 0;
                        snprintf(dl_state.url, sizeof(dl_state.url), "%s", dl_url);
                        snprintf(dl_state.name, sizeof(dl_state.name), "%s", dl_name);
                        dl_state.error[0] = '\0';
                        dl_state.stop = 0;
                        dl_state.active = 1;

                        pthread_t tid;
                        if (pthread_create(&tid, NULL, download_worker, NULL) == 0) {
                            pthread_detach(tid);
                            ps4_notify("Download started in background");
                            const char *ok = "{\"status\":\"started\"}";
                            http_send(c, "application/json; charset=utf-8", ok, strlen(ok));
                        } else {
                            dl_state.active = 0;
                            const char *err = "{\"error\":\"Failed to start download thread\"}";
                            http_send(c, "application/json; charset=utf-8", err, strlen(err));
                        }
                    }
                }
            } else {
                http_send(c, "text/html; charset=utf-8", web_index_html, web_index_html_len);
            }
            close(c);
        }
    }

    close(stop_srv);
    close(srv);
    if (curl_ready) curl_global_cleanup();
    return 0;
}
