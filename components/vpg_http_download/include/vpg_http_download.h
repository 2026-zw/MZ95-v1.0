#ifndef VPG_HTTP_DOWNLOAD_H
#define VPG_HTTP_DOWNLOAD_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    VPG_DL_OK = 0,
    VPG_DL_FAIL_NETWORK,
    VPG_DL_FAIL_TIMEOUT,
    VPG_DL_FAIL_NO_SPACE,
    VPG_DL_FAIL_NO_PSRAM,
    VPG_DL_FAIL_HTTP_ERROR,
    VPG_DL_FAIL_WRITE_ERROR,
    VPG_DL_FAIL_USER_CANCEL,
    VPG_DL_FAIL_CANCELLED,
    VPG_DL_FAIL_UNKNOWN,
} vpg_dl_result_t;

typedef void (*vpg_dl_progress_cb_t)(uint8_t percent, uint8_t stage);
typedef void (*vpg_dl_done_cb_t)(const char *path, bool success);

void vpg_http_download(const char *url);
void vpg_http_download_cancel(void);
void vpg_http_download_set_progress_cb(vpg_dl_progress_cb_t cb);
void vpg_http_download_set_done_cb(vpg_dl_done_cb_t cb);

#ifdef __cplusplus
}
#endif

#endif