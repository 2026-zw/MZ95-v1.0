#include "vpg_http_download.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "vpg_dl";

#define VPG_SAVE_PATH    "/assets1/lock_screen.vpg"
#define VPG_MAX_SIZE       (4 * 1024 * 1024)
#define VPG_INITIAL_ALLOC  (256 * 1024)
#define VPG_GROW_THRESHOLD (64 * 1024)
#define VPG_WRITE_CHUNK    (128 * 1024)

static vpg_dl_progress_cb_t s_progress_cb = NULL;
static vpg_dl_done_cb_t s_done_cb = NULL;
static TaskHandle_t s_dl_task;
static uint8_t *s_dl_buf = NULL;

void vpg_http_download_set_progress_cb(vpg_dl_progress_cb_t cb) {
    s_progress_cb = cb;
}

void vpg_http_download_set_done_cb(vpg_dl_done_cb_t cb) {
    s_done_cb = cb;
}

static void report_progress(uint8_t percent, uint8_t stage) {
    if (s_progress_cb) {
        s_progress_cb(percent, stage);
    }
}

typedef struct {
    uint8_t *buf;
    int total_len;
    int buf_capacity;
    int received;
    int last_reported;
    bool got_headers;
    bool growing;          /* true when content-length is unknown */
    vpg_dl_result_t error;
} dl_ctx_t;

static esp_err_t http_event_handler(esp_http_client_event_t *evt) {
    dl_ctx_t *ctx = (dl_ctx_t *)evt->user_data;

    switch (evt->event_id) {
    case HTTP_EVENT_ON_HEADER:
        if (!ctx->got_headers) {
            ctx->total_len = esp_http_client_get_content_length(evt->client);

            if (ctx->total_len > VPG_MAX_SIZE) {
                ESP_LOGE(TAG, "content too large: %d", ctx->total_len);
                ctx->error = VPG_DL_FAIL_HTTP_ERROR;
                return ESP_FAIL;
            }

            int alloc_size;
            if (ctx->total_len > 0) {
                alloc_size = ctx->total_len;
            } else {
                alloc_size = VPG_INITIAL_ALLOC;
                ctx->growing = true;
            }
            ESP_LOGI(TAG, "content-length: %d (alloc %d bytes%s)",
                     ctx->total_len, alloc_size,
                     ctx->growing ? ", growing" : "");

            size_t free_psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
            if ((size_t)alloc_size > free_psram) {
                ESP_LOGE(TAG, "not enough PSRAM: need %d, free %u",
                         alloc_size, (unsigned)free_psram);
                ctx->error = VPG_DL_FAIL_NO_PSRAM;
                return ESP_FAIL;
            }
            ctx->buf = heap_caps_malloc(alloc_size, MALLOC_CAP_SPIRAM);
            if (!ctx->buf) {
                ESP_LOGE(TAG, "PSRAM alloc failed for %d bytes", alloc_size);
                ctx->error = VPG_DL_FAIL_NO_PSRAM;
                return ESP_FAIL;
            }
            ctx->buf_capacity = alloc_size;
            s_dl_buf = ctx->buf;
            ctx->got_headers = true;
            ESP_LOGI(TAG, "downloading (content-length: %d)", ctx->total_len);
        }
        break;

    case HTTP_EVENT_ON_DATA:
        if (!ctx->got_headers || ctx->error != VPG_DL_OK) {
            return ctx->error != VPG_DL_OK ? ESP_FAIL : ESP_OK;
        }
        if (ctx->received + (int)evt->data_len > ctx->buf_capacity) {
            if (!ctx->growing) {
                ESP_LOGE(TAG, "data overflow: %d + %d > %d",
                         ctx->received, evt->data_len, ctx->buf_capacity);
                ctx->error = VPG_DL_FAIL_HTTP_ERROR;
                return ESP_FAIL;
            }
            int new_cap = ctx->buf_capacity;
            while (new_cap < ctx->received + (int)evt->data_len) {
                new_cap *= 2;
            }
            if (new_cap > VPG_MAX_SIZE) {
                ESP_LOGE(TAG, "grow exceeds limit: %d > %d", new_cap, (int)VPG_MAX_SIZE);
                ctx->error = VPG_DL_FAIL_NO_SPACE;
                return ESP_FAIL;
            }
            size_t free_psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
            if ((size_t)new_cap > free_psram) {
                ESP_LOGE(TAG, "not enough PSRAM to grow: need %d, free %u",
                         new_cap, (unsigned)free_psram);
                ctx->error = VPG_DL_FAIL_NO_PSRAM;
                return ESP_FAIL;
            }
            uint8_t *new_buf = heap_caps_malloc(new_cap, MALLOC_CAP_SPIRAM);
            if (!new_buf) {
                ESP_LOGE(TAG, "PSRAM grow alloc failed for %d bytes", new_cap);
                ctx->error = VPG_DL_FAIL_NO_PSRAM;
                return ESP_FAIL;
            }
            memcpy(new_buf, ctx->buf, ctx->received);
            heap_caps_free(ctx->buf);
            ctx->buf = new_buf;
            ctx->buf_capacity = new_cap;
            s_dl_buf = ctx->buf;
            ESP_LOGI(TAG, "buffer grown to %d bytes", new_cap);
        }
        memcpy(ctx->buf + ctx->received, evt->data, evt->data_len);
        ctx->received += evt->data_len;
        if (ctx->total_len > 0) {
            report_progress((uint8_t)(ctx->received * 100 / ctx->total_len), 0);
        } else {
            if (ctx->received - ctx->last_reported >= VPG_GROW_THRESHOLD || ctx->last_reported == 0) {
                ESP_LOGI(TAG, "received %d bytes...", ctx->received);
                if (ctx->buf_capacity > 0) {
                    report_progress((uint8_t)(ctx->received * 50 / ctx->buf_capacity), 0);
                }
                ctx->last_reported = ctx->received;
            }
        }
        break;

    default:
        break;
    }
    return ESP_OK;
}

static vpg_dl_result_t write_to_file(dl_ctx_t *ctx) {
    ESP_LOGI(TAG, "writing %d bytes to %s", ctx->received, VPG_SAVE_PATH);

    FILE *f = fopen(VPG_SAVE_PATH, "wb");
    if (!f) {
        ESP_LOGE(TAG, "failed to open %s for write", VPG_SAVE_PATH);
        return VPG_DL_FAIL_WRITE_ERROR;
    }

    int remaining = ctx->received;
    int offset = 0;
    int total_written = 0;

    while (remaining > 0) {
        int chunk = remaining > VPG_WRITE_CHUNK ? VPG_WRITE_CHUNK : remaining;
        int written = fwrite(ctx->buf + offset, 1, chunk, f);
        if (written != chunk) {
            ESP_LOGE(TAG, "write error at offset %d: wrote %d/%d", offset, written, chunk);
            fclose(f);
            remove(VPG_SAVE_PATH);
            return VPG_DL_FAIL_WRITE_ERROR;
        }
        offset += written;
        total_written += written;
        remaining -= written;
        if (ctx->received > 0) {
            report_progress((uint8_t)(total_written * 100 / ctx->received), 1);
        }
        if (written >= VPG_WRITE_CHUNK) {
            fflush(f);
        }
    }

    fclose(f);
    ESP_LOGI(TAG, "write complete: %d bytes", total_written);
    return VPG_DL_OK;
}

static bool check_file_size(const char *url) {
    esp_http_client_config_t head_cfg = {
        .url = url,
        .method = HTTP_METHOD_HEAD,
        .timeout_ms = 5000,
    };
    esp_http_client_handle_t client = esp_http_client_init(&head_cfg);
    if (!client) return false;

    esp_err_t err = esp_http_client_perform(client);
    int content_length = esp_http_client_get_content_length(client);
    esp_http_client_cleanup(client);

    if (err != ESP_OK || content_length <= 0) return false;

    if ((size_t)content_length > VPG_MAX_SIZE) {
        ESP_LOGE(TAG, "file too large: %d > %d", content_length, (int)VPG_MAX_SIZE);
        return true;
    }

    size_t free_psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    if ((size_t)content_length > free_psram) {
        ESP_LOGE(TAG, "not enough PSRAM for HEAD check: need %d, free %u", content_length, (unsigned)free_psram);
        return true;
    }

    return false;
}

static void download_task(void *params) {
    const char *url = (const char *)params;

    dl_ctx_t ctx = {
        .buf = NULL,
        .total_len = 0,
        .buf_capacity = 0,
        .received = 0,
        .last_reported = 0,
        .got_headers = false,
        .growing = false,
        .error = VPG_DL_OK,
    };

    if (check_file_size(url)) {
        ctx.error = VPG_DL_FAIL_NO_SPACE;
        goto done;
    }

    esp_http_client_config_t config = {
        .url = url,
        .event_handler = http_event_handler,
        .user_data = &ctx,
        .timeout_ms = 30000,
        .buffer_size = 16384,
        .keep_alive_enable = true,
    };

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) {
        ESP_LOGE(TAG, "failed to init http client");
        ctx.error = VPG_DL_FAIL_UNKNOWN;
        goto done;
    }

    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "HTTP perform failed: %s", esp_err_to_name(err));
        ctx.error = (err == ESP_ERR_HTTP_CONNECT) ? VPG_DL_FAIL_NETWORK : VPG_DL_FAIL_TIMEOUT;
    } else if (ctx.error != VPG_DL_OK) {
        // already set by event handler
    } else if (status < 200 || status >= 300) {
        ESP_LOGE(TAG, "HTTP status %d", status);
        ctx.error = VPG_DL_FAIL_HTTP_ERROR;
    } else if (!ctx.got_headers || ctx.received == 0) {
        ESP_LOGE(TAG, "no data received");
        ctx.error = VPG_DL_FAIL_HTTP_ERROR;
    } else {
        ctx.error = write_to_file(&ctx);
    }

    esp_http_client_cleanup(client);

    if (ctx.error == VPG_DL_OK) {
        ESP_LOGI(TAG, "download ok: %s", VPG_SAVE_PATH);
    } else {
        ESP_LOGE(TAG, "download failed: result=%d", ctx.error);
        remove(VPG_SAVE_PATH);
    }

done:
    if (s_done_cb) {
        s_done_cb(ctx.error == VPG_DL_OK ? VPG_SAVE_PATH : NULL, ctx.error == VPG_DL_OK);
    }

    if (ctx.buf) {
        heap_caps_free(ctx.buf);
        ctx.buf = NULL;
        s_dl_buf = NULL;
    }

    s_dl_task = NULL;
    free(params);
    vTaskDelete(NULL);
}

void vpg_http_download(const char *url) {
    if (!url || url[0] == '\0') {
        return;
    }

    if (s_dl_task) {
        ESP_LOGW(TAG, "download already in progress");
        return;
    }

    ESP_LOGI(TAG, "starting async download: %s", url);

    char *url_copy = strdup(url);
    if (!url_copy) {
        ESP_LOGE(TAG, "failed to duplicate URL");
        return;
    }
    if (xTaskCreate(&download_task, "vpg_dl", 8192, (void *)url_copy, 3, &s_dl_task) != pdPASS) {
        ESP_LOGE(TAG, "failed to create download task");
        free(url_copy);
    }
}

void vpg_http_download_cancel(void) {
    if (s_dl_task) {
        if (s_dl_buf) {
            heap_caps_free(s_dl_buf);
            s_dl_buf = NULL;
        }
        remove(VPG_SAVE_PATH);
        vTaskDelete(s_dl_task);
        s_dl_task = NULL;
        if (s_done_cb) {
            s_done_cb(NULL, false);
        }
    }
}