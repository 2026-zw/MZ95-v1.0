#ifndef PAGE_MANAGER_H
#define PAGE_MANAGER_H

#ifdef __cplusplus
extern "C" {
#endif

#include "lvgl.h"
#include <stdbool.h>
#include <stddef.h>

/* ---- Platform abstraction ---- */
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#define PM_LOGI(tag, fmt, ...) ESP_LOGI(tag, fmt, ##__VA_ARGS__)
#define PM_LOGE(tag, fmt, ...) ESP_LOGE(tag, fmt, ##__VA_ARGS__)
#define PM_LOGW(tag, fmt, ...) ESP_LOGW(tag, fmt, ##__VA_ARGS__)
#else
#include <stdio.h>
#define PM_LOGI(tag, fmt, ...) printf("[I] %s: " fmt "\n", tag, ##__VA_ARGS__)
#define PM_LOGE(tag, fmt, ...) printf("[E] %s: " fmt "\n", tag, ##__VA_ARGS__)
#define PM_LOGW(tag, fmt, ...) printf("[W] %s: " fmt "\n", tag, ##__VA_ARGS__)
#endif

/* Stack configuration */
#ifndef PM_MAX_STACK_DEPTH
#define PM_MAX_STACK_DEPTH 16
#endif

/* Animation configuration */
#ifndef PM_ANIM_DURATION_MS
#define PM_ANIM_DURATION_MS 0
#endif

/* Opaque types */
typedef struct pm_t pm_t;
typedef struct pm_page_t pm_page_t;

/**
 * Page lifecycle callbacks.
 * - root:      the page's full-screen lv_obj_t container (pre-created by manager)
 * - user_data: user-provided pointer from pm_register_page()
 */
typedef struct {
    void (*on_create)(lv_obj_t *root, void *user_data);
    void (*on_show)(lv_obj_t *root, void *user_data);
    void (*on_hide)(lv_obj_t *root, void *user_data);
    void (*on_destroy)(lv_obj_t *root, void *user_data);
    void (*on_event)(lv_obj_t *root, int event_id, const void *data,
                     size_t data_len, void *user_data);
} pm_page_cbs_t;

/**
 * Create a page manager bound to the given display.
 * Creates a full-screen host container on the display's active screen.
 *
 * NOTE: Caller must hold LVGL lock before calling this and all other pm_*
 * functions (EXCEPT pm_send_event which is thread-safe).
 *
 * @param disp  LVGL display to bind to (NULL for default display)
 * @return Page manager handle, or NULL on error
 */
pm_t *pm_create(lv_display_t *disp);

/**
 * Destroy page manager. Pops all pages, frees all resources.
 * After this call, the handle is invalid.
 */
void pm_destroy(pm_t *pm);

/**
 * Register a page type (does NOT push it onto the stack).
 * @param name       Debug name (logged on transitions). Copied internally.
 * @param callbacks  Lifecycle callbacks (copied internally)
 * @param user_data  Passed to all callbacks
 * @return Page handle, or NULL on error
 */
pm_page_t *pm_register_page(pm_t *pm, const char *name,
                             const pm_page_cbs_t *callbacks,
                             void *user_data);

/** Push a page onto the stack. Slide-in animation from right. */
void pm_push(pm_t *pm, pm_page_t *page);

/**
 * Push a page with navigation data.
 * Data is dynamically allocated and copied. The page can retrieve it via
 * pm_get_nav_data() in on_create/on_show.
 */
void pm_push_with_data(pm_t *pm, pm_page_t *page,
                       const void *data, size_t data_len);

/**
 * Replace the top page with a new one, carrying navigation data.
 * Equivalent to pm_replace_top() but sets nav_data before creation.
 */
void pm_replace_top_with_data(pm_t *pm, pm_page_t *page,
                              const void *data, size_t data_len);

/**
 * Retrieve the navigation data stored on this page.
 * @param page    Page handle
 * @param out_len If non-NULL, receives the data length
 * @return Pointer to internal buffer (valid while page is alive), or NULL
 */
const void *pm_get_nav_data(pm_page_t *page, size_t *out_len);

/**
 * Pop the top page off the stack. Slide-out animation to right.
 * Returns false if only one page left (can't pop last page).
 */
bool pm_pop(pm_t *pm);

/** Pop all pages above the specified page, making it the top. */
bool pm_pop_to(pm_t *pm, pm_page_t *page);

/** Get current top page handle, or NULL if stack is empty. */
pm_page_t *pm_get_top_page(pm_t *pm);

/** Get the page's root lv_obj_t. */
lv_obj_t *pm_get_page_root(pm_page_t *page);

/** Get current stack depth. */
int pm_get_stack_depth(pm_t *pm);

/** Get page name. */
const char *pm_get_page_name(pm_page_t *page);

/** Check if a page is currently in the stack. */
bool pm_has_page(pm_t *pm, pm_page_t *page);

/** Check if a page is the current top of the stack. */
bool pm_is_top(pm_t *pm, pm_page_t *page);

/** Get page at given stack index (0 = bottom). Returns NULL if out of range. */
pm_page_t *pm_get_page_at(pm_t *pm, int index);

/** Pop the top page and immediately push a new one (atomic replace). */
void pm_replace_top(pm_t *pm, pm_page_t *page);

/** Send event to ALL pages in the stack (bottom to top), not just the top. */
void pm_broadcast_event(pm_t *pm, int event_id, const void *data, size_t data_len);

/**
 * Post an event to the page manager (thread-safe).
 * Data is dynamically allocated and queued. The event will be dispatched
 * asynchronously to the current top page's on_event callback on the LVGL thread.
 *
 * Safe to call from any thread (esp_timer, FreeRTOS task, pthread, etc.)
 * No LVGL lock needed — the caller must NOT hold the LVGL lock.
 *
 * @param pm        Page manager handle
 * @param event_id  User-defined event identifier
 * @param data      Event data to copy (NULL if no data)
 * @param data_len  Size of data
 */
void pm_send_event(pm_t *pm, int event_id, const void *data, size_t data_len);

/* ---- Page action (outward data flow) ---- */

/**
 * Action callback for pages to notify external code of user actions.
 * @param page       The page that sent the action (current top page)
 * @param action_id  User-defined action identifier
 * @param data       Action data (NULL if no data)
 * @param data_len   Size of data
 * @param user_data  User-provided pointer from pm_on_action()
 */
typedef void (*pm_action_cb_t)(pm_page_t *page, int action_id,
                                     const void *data, size_t data_len,
                                     void *user_data);

/**
 * Register a global action callback. Called when a page invokes pm_send_action().
 * @param pm         Page manager handle
 * @param handler    Callback function (NULL to unregister)
 * @param user_data  Passed to handler on each call
 */
void pm_on_action(pm_t *pm, pm_action_cb_t handler,
                          void *user_data);

/**
 * Send an action from the current top page to the registered action callback.
 * Must be called on the LVGL thread (e.g. from within a page callback or
 * an LVGL event handler). The caller must hold the LVGL lock.
 *
 * @param pm         Page manager handle
 * @param action_id  User-defined action identifier
 * @param data       Action data to pass (NULL if no data)
 * @param data_len   Size of data
 */
void pm_send_action(pm_t *pm, int action_id, const void *data,
                    size_t data_len);

/** Get page's user_data pointer (set during pm_register_page). */
void *pm_get_page_user_data(pm_page_t *page);

/**
 * Set whether a page should stay alive in the background when another page
 * is pushed on top. Default: false (page is destroyed when leaving, recreated when returning).
 * Set true for pages that must preserve state across navigation.
 */
void pm_page_set_keep_alive(pm_page_t *page, bool enable);

/** Query whether a page has keep_alive enabled. */
bool pm_page_get_keep_alive(pm_page_t *page);

#ifdef __cplusplus
}
#endif

#endif /* PAGE_MANAGER_H */
