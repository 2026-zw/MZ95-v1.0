#include "page_manager.h"

#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_lv_adapter.h"
#endif

static const char *TAG = "PageManager";

/* Producers (esp_timer / BLE / HTTP / protocol tasks) must never block on LVGL
 * for long: wait at most this long for the adapter lock. On timeout nothing is
 * lost -- the event is already in the lock-free queue and pm_drain_timer_cb()
 * delivers it from the LVGL thread. */
#define PM_LVGL_LOCK_TIMEOUT_MS 100

/* Period of the LVGL-thread safety net that drains the event queue. It makes
 * delivery independent of any producer managing to win the lock race.
 * 0 disables the timer (delivery then relies on lv_async_call() only). */
#define PM_EVENT_DRAIN_PERIOD_MS 20

/* ---- Platform: memory ---- */

static void *pm_alloc(size_t size) {
#ifdef ESP_PLATFORM
  void *p = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p)
    p = heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  return p;
#else
  return malloc(size);
#endif
}

/* ---- Internal data structures ---- */

typedef struct pm_page_t {
  char *name;
  pm_page_cbs_t callbacks;
  void *user_data;
  bool created;
  bool keep_alive;
  lv_obj_t *root;
  uint8_t *nav_data;
  size_t nav_data_len;
} pm_page_t;

typedef struct pm_event_node_t {
  int event_id;
  size_t data_len;
  uint8_t *data;
  bool broadcast;
  struct pm_event_node_t *next;
} pm_event_node_t;

/* ---- Lock-free MPSC event queue (Treiber stack) ---- */

#if defined(__STDC_VERSION__) && (__STDC_VERSION__ >= 201112L) && !defined(__STDC_NO_ATOMICS__)

#include <stdatomic.h>

typedef _Atomic(pm_event_node_t *) pm_atomic_event_ptr;

static pm_event_node_t *event_queue_drain(pm_atomic_event_ptr *head) {
  return atomic_exchange_explicit(head, NULL, memory_order_acq_rel);
}

static void event_queue_push(pm_atomic_event_ptr *head, pm_event_node_t *node) {
  pm_event_node_t *old;
  do {
    old = atomic_load_explicit(head, memory_order_acquire);
    node->next = old;
  } while (!atomic_compare_exchange_weak_explicit(
      head, &old, node, memory_order_acq_rel, memory_order_acquire));
}

#else

typedef pm_event_node_t *pm_atomic_event_ptr;

static pm_event_node_t *event_queue_drain(pm_atomic_event_ptr *head) {
  return __atomic_exchange_n(head, NULL, __ATOMIC_ACQ_REL);
}

static void event_queue_push(pm_atomic_event_ptr *head, pm_event_node_t *node) {
  pm_event_node_t *old;
  do {
    old = __atomic_load_n(head, __ATOMIC_ACQUIRE);
    node->next = old;
  } while (!__atomic_compare_exchange_n(
      head, &old, node, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));
}

#endif

static void event_node_free_chain(pm_event_node_t *node) {
  while (node) {
    pm_event_node_t *next = node->next;
    free(node->data);
    free(node);
    node = next;
  }
}

static pm_event_node_t *event_list_reverse(pm_event_node_t *list) {
  pm_event_node_t *prev = NULL;
  while (list) {
    pm_event_node_t *next = list->next;
    list->next = prev;
    prev = list;
    list = next;
  }
  return prev;
}

typedef struct pm_t {
  lv_display_t *disp;
  lv_obj_t *host;
  int disp_w;
  int disp_h;
  pm_page_t *stack[PM_MAX_STACK_DEPTH];
  int stack_depth;
  pm_page_t **registered;
  int reg_count;
  int reg_capacity;
  pm_atomic_event_ptr event_head;
  pm_action_cb_t action_handler;
  void *action_handler_ud;
  lv_timer_t *drain_timer;   /* LVGL-thread safety net for event delivery */
  unsigned lock_miss_count;  /* diagnostics only; rate-limits the warning below */
} pm_t;

/* ---- Internal helpers ---- */

static lv_obj_t *create_page_root(pm_t *pm) {
  lv_obj_t *root = lv_obj_create(pm->host);
  lv_obj_set_pos(root, 0, 0);
  lv_obj_set_size(root, pm->disp_w, pm->disp_h);
  lv_obj_set_style_pad_all(root, 0, 0);
  lv_obj_set_style_border_width(root, 0, 0);
  lv_obj_set_style_radius(root, 0, 0);
  lv_obj_set_style_bg_opa(root, LV_OPA_TRANSP, 0);
  lv_obj_set_scrollbar_mode(root, LV_SCROLLBAR_MODE_OFF);
  lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(root, LV_OBJ_FLAG_HIDDEN);
  return root;
}

static void page_do_destroy(pm_page_t *page) {
  if (!page->created) return;
  if (page->callbacks.on_hide && page->root)
    page->callbacks.on_hide(page->root, page->user_data);
  if (page->callbacks.on_destroy && page->root)
    page->callbacks.on_destroy(page->root, page->user_data);
  if (page->root) {
    lv_obj_del(page->root);
    page->root = NULL;
  }
  free(page->nav_data);
  page->nav_data = NULL;
  page->nav_data_len = 0;
  page->created = false;
}

static void page_do_create(pm_t *pm, pm_page_t *page) {
  if (page->created) return;
  lv_obj_t *root = create_page_root(pm);
  page->root = root;
  page->created = true;
  if (page->callbacks.on_create)
    page->callbacks.on_create(root, page->user_data);
}

static void page_do_show(pm_page_t *page) {
  if (page->root)
    lv_obj_remove_flag(page->root, LV_OBJ_FLAG_HIDDEN);
  if (page->callbacks.on_show && page->root)
    page->callbacks.on_show(page->root, page->user_data);
}

static void page_set_nav_data(pm_page_t *page, const void *data, size_t len) {
  if (!page) return;
  free(page->nav_data);
  page->nav_data = NULL;
  page->nav_data_len = 0;
  if (data && len > 0) {
    page->nav_data = (uint8_t *)pm_alloc(len);
    if (page->nav_data) {
      memcpy(page->nav_data, data, len);
      page->nav_data_len = len;
    }
  }
}

/* ---- Event system ---- */

static void pm_event_process_async(void *arg) {
  pm_t *pm = (pm_t *)arg;

  pm_event_node_t *batch = event_queue_drain(&pm->event_head);
  if (!batch)
    return;

  batch = event_list_reverse(batch);

  if (pm->stack_depth == 0) {
    event_node_free_chain(batch);
    return;
  }

  pm_event_node_t *node = batch;
  while (node) {
    pm_event_node_t *next = node->next;
    if (node->broadcast) {
      for (int i = 0; i < pm->stack_depth; i++) {
        pm_page_t *p = pm->stack[i];
        if (p && p->callbacks.on_event && p->root)
          p->callbacks.on_event(
            p->root, node->event_id, node->data, node->data_len, p->user_data);
      }
    } else {
      pm_page_t *top = pm->stack[pm->stack_depth - 1];
      if (top && top->callbacks.on_event && top->root)
        top->callbacks.on_event(
          top->root, node->event_id, node->data, node->data_len, top->user_data);
    }
    free(node->data);
    free(node);
    node = next;
  }
}

/*
 * lv_async_call() creates an LVGL timer and therefore mutates LVGL's global
 * timer list. Producers may call pm_send_event() from arbitrary tasks, so
 * serialize that operation with the adapter's LVGL worker. The adapter is
 * only available in the ESP-IDF build; the standalone simulator keeps its
 * original single-threaded behavior.
 *
 * The wait is deliberately bounded: a page callback that blocks the LVGL
 * worker (or a lock-order mistake elsewhere) must not be able to stall a
 * producer thread. Losing this race costs nothing, because the event is
 * already in the lock-free queue and pm_drain_timer_cb() picks it up.
 */
static void pm_schedule_event_processing(pm_t *pm) {
#ifdef ESP_PLATFORM
  if (esp_lv_adapter_lock(PM_LVGL_LOCK_TIMEOUT_MS) != ESP_OK) {
    /* Rate-limited: a busy worker would otherwise flood the log. */
    if ((pm->lock_miss_count++ % 16u) == 0u) {
      PM_LOGE(TAG, "LVGL busy > %d ms, event left for drain timer (miss #%u)",
              PM_LVGL_LOCK_TIMEOUT_MS, pm->lock_miss_count);
    }
    return;
  }
#endif

  lv_async_call(pm_event_process_async, pm);

#ifdef ESP_PLATFORM
  esp_lv_adapter_unlock();
#endif
}

/*
 * Safety net. Always runs in the LVGL worker thread (inside lv_timer_handler),
 * so it may touch LVGL directly and needs no lock. It guarantees that queued
 * events are delivered even when every producer failed to schedule an
 * lv_async_call() within the bounded wait above.
 */
static void pm_drain_timer_cb(lv_timer_t *timer) {
  /* 本仓库的 LVGL 里 lv_timer_t 是 opaque 类型（公开头文件不含结构体定义），
     取 user_data 必须走公开 API；user_data 就是 lv_timer_create() 的第三个参数 pm。 */
  pm_t *pm = (pm_t *)lv_timer_get_user_data(timer);
  if (pm) {
    pm_event_process_async(pm);
  }
}

void pm_send_event(pm_t *pm, int event_id, const void *data, size_t data_len) {
  if (!pm)
    return;

  pm_event_node_t *node = (pm_event_node_t *)pm_alloc(sizeof(pm_event_node_t));
  if (!node) {
    PM_LOGE(TAG, "post_event: alloc failed");
    return;
  }
  memset(node, 0, sizeof(pm_event_node_t));
  node->event_id = event_id;
  node->data_len = data_len;

  if (data && data_len > 0) {
    node->data = (uint8_t *)pm_alloc(data_len);
    if (!node->data) {
      PM_LOGE(TAG, "post_event: data alloc failed (%zu bytes)", data_len);
      free(node);
      return;
    }
    memcpy(node->data, data, data_len);
  }

  event_queue_push(&pm->event_head, node);

  pm_schedule_event_processing(pm);
}

void pm_on_action(pm_t *pm, pm_action_cb_t handler,
                           void *user_data) {
  if (!pm) return;
  pm->action_handler = handler;
  pm->action_handler_ud = user_data;
}

void pm_send_action(pm_t *pm, int action_id, const void *data,
                    size_t data_len) {
  if (!pm || !pm->action_handler)
    return;
  if (pm->stack_depth == 0)
    return;
  pm_page_t *top = pm->stack[pm->stack_depth - 1];
  pm->action_handler(top, action_id, data, data_len,
                     pm->action_handler_ud);
}

void *pm_get_page_user_data(pm_page_t *page) {
  if (!page)
    return NULL;
  return page->user_data;
}

void pm_page_set_keep_alive(pm_page_t *page, bool enable) {
  if (page) page->keep_alive = enable;
}

bool pm_page_get_keep_alive(pm_page_t *page) {
  return page ? page->keep_alive : false;
}

/* ---- Public API ---- */

pm_t *pm_create(lv_display_t *disp) {
  if (!disp) {
    disp = lv_display_get_default();
  }
  if (!disp) {
    PM_LOGE(TAG, "No display available");
    return NULL;
  }

  int w = lv_display_get_horizontal_resolution(disp);
  int h = lv_display_get_vertical_resolution(disp);

  pm_t *pm = (pm_t *)pm_alloc(sizeof(pm_t));
  if (!pm) {
    PM_LOGE(TAG, "Failed to allocate page manager");
    return NULL;
  }
  memset(pm, 0, sizeof(pm_t));

  pm->disp   = disp;
  pm->disp_w = w;
  pm->disp_h = h;

  pm->host = lv_obj_create(lv_screen_active());
  lv_obj_set_pos(pm->host, 0, 0);
  lv_obj_set_size(pm->host, w, h);
  lv_obj_set_style_pad_all(pm->host, 0, 0);
  lv_obj_set_style_border_width(pm->host, 0, 0);
  lv_obj_set_style_radius(pm->host, 0, 0);
  lv_obj_set_style_bg_opa(pm->host, LV_OPA_TRANSP, 0);
  lv_obj_set_scrollbar_mode(pm->host, LV_SCROLLBAR_MODE_OFF);
  lv_obj_remove_flag(pm->host, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

  pm->reg_capacity = 8;
  pm->registered   = (pm_page_t **)pm_alloc(sizeof(pm_page_t *) * (size_t)pm->reg_capacity);
  if (!pm->registered) {
    PM_LOGE(TAG, "Failed to allocate registered array");
    lv_obj_del(pm->host);
    free(pm);
    return NULL;
  }

#if PM_EVENT_DRAIN_PERIOD_MS > 0
  /* Safety net on the LVGL thread: delivers queued events even if no producer
   * managed to schedule an lv_async_call() within its bounded lock wait. */
  pm->drain_timer = lv_timer_create(pm_drain_timer_cb, PM_EVENT_DRAIN_PERIOD_MS, pm);
  if (!pm->drain_timer) {
    PM_LOGE(TAG, "Failed to create the event drain timer");
  }
#endif

  PM_LOGI(TAG, "Created page manager %dx%d", w, h);
  return pm;
}

void pm_destroy(pm_t *pm) {
  if (!pm)
    return;

#if PM_EVENT_DRAIN_PERIOD_MS > 0
  /* Delete the timer first so it cannot fire on a half-freed pm_t. NOTE: as
   * with the lv_obj_del() calls below, this expects the caller to hold the
   * LVGL lock while destroying the page manager. */
  if (pm->drain_timer) {
    lv_timer_delete(pm->drain_timer);
    pm->drain_timer = NULL;
  }
#endif

  for (int i = pm->stack_depth - 1; i >= 0; i--) {
    page_do_destroy(pm->stack[i]);
  }
  pm->stack_depth = 0;

  for (int i = 0; i < pm->reg_count; i++) {
    pm_page_t *page = pm->registered[i];
    if (page->nav_data) free(page->nav_data);
    if (page->name) free(page->name);
    free(page);
  }
  free(pm->registered);

  event_node_free_chain(event_queue_drain(&pm->event_head));

  if (pm->host) {
    lv_obj_del(pm->host);
  }

  free(pm);
}

pm_page_t *
pm_register_page(pm_t *pm, const char *name, const pm_page_cbs_t *callbacks, void *user_data) {
  if (!pm || !name || !callbacks) {
    PM_LOGE(TAG, "register_page: invalid args");
    return NULL;
  }

  pm_page_t *page = (pm_page_t *)pm_alloc(sizeof(pm_page_t));
  if (!page) {
    PM_LOGE(TAG, "Failed to allocate page");
    return NULL;
  }
  memset(page, 0, sizeof(pm_page_t));

  page->name = strdup(name);
  if (!page->name) {
    PM_LOGE(TAG, "Failed to strdup page name");
    free(page);
    return NULL;
  }
  page->callbacks = *callbacks;
  page->user_data = user_data;

  if (pm->reg_count >= pm->reg_capacity) {
    int new_cap         = pm->reg_capacity * 2;
    pm_page_t **new_arr = (pm_page_t **)pm_alloc(sizeof(pm_page_t *) * (size_t)new_cap);
    if (!new_arr) {
      PM_LOGE(TAG, "Failed to grow registered array");
      free(page->name);
      free(page);
      return NULL;
    }
    memcpy(new_arr, pm->registered, sizeof(pm_page_t *) * (size_t)pm->reg_count);
    free(pm->registered);
    pm->registered   = new_arr;
    pm->reg_capacity = new_cap;
  }

  pm->registered[pm->reg_count++] = page;

  PM_LOGI(TAG, "Registered page: %s", name);
  return page;
}

void pm_push(pm_t *pm, pm_page_t *page) {
  if (!pm || !page) {
    PM_LOGE(TAG, "push: invalid args");
    return;
  }
  if (pm->stack_depth >= PM_MAX_STACK_DEPTH) {
    PM_LOGE(TAG, "push: stack full (depth=%d)", pm->stack_depth);
    return;
  }

  /* Already top — no-op */
  if (pm->stack_depth > 0 && pm->stack[pm->stack_depth - 1] == page)
    return;

  /* Already somewhere in stack — pop back to it */
  if (pm_has_page(pm, page)) {
    pm_pop_to(pm, page);
    return;
  }

  /* Hide or destroy old top */
  if (pm->stack_depth > 0) {
    pm_page_t *old_top = pm->stack[pm->stack_depth - 1];
    if (old_top->keep_alive) {
      if (old_top->callbacks.on_hide && old_top->root)
        old_top->callbacks.on_hide(old_top->root, old_top->user_data);
      if (old_top->root)
        lv_obj_add_flag(old_top->root, LV_OBJ_FLAG_HIDDEN);
    } else {
      page_do_destroy(old_top);
    }
  }

  page_do_create(pm, page);

  pm->stack[pm->stack_depth++] = page;

  page_do_show(page);

  PM_LOGI(TAG, "Pushed page: %s (depth=%d)", page->name, pm->stack_depth);
}

bool pm_pop(pm_t *pm) {
  if (!pm)
    return false;
  if (pm->stack_depth <= 1) {
    PM_LOGW(TAG, "pop: can't pop last page (depth=%d)", pm->stack_depth);
    return false;
  }

  pm_page_t *top     = pm->stack[pm->stack_depth - 1];
  pm_page_t *new_top = pm->stack[pm->stack_depth - 2];

  page_do_destroy(top);
  pm->stack_depth--;

  page_do_create(pm, new_top);
  page_do_show(new_top);

  PM_LOGI(TAG, "Popped page: %s (depth=%d)", top->name, pm->stack_depth);
  return true;
}

bool pm_pop_to(pm_t *pm, pm_page_t *page) {
  if (!pm || !page)
    return false;

  int target_idx = -1;
  for (int i = 0; i < pm->stack_depth; i++) {
    if (pm->stack[i] == page) {
      target_idx = i;
      break;
    }
  }

  if (target_idx < 0) {
    PM_LOGW(TAG, "pop_to: page '%s' not in stack", page->name);
    return false;
  }

  for (int i = pm->stack_depth - 1; i > target_idx; i--) {
    page_do_destroy(pm->stack[i]);
  }

  pm->stack_depth = target_idx + 1;

  page_do_create(pm, page);
  page_do_show(page);

  PM_LOGI(TAG, "pop_to: '%s' (depth=%d)", page->name, pm->stack_depth);
  return true;
}

pm_page_t *pm_get_top_page(pm_t *pm) {
  if (!pm || pm->stack_depth == 0)
    return NULL;
  return pm->stack[pm->stack_depth - 1];
}

lv_obj_t *pm_get_page_root(pm_page_t *page) {
  if (!page)
    return NULL;
  return page->root;
}

int pm_get_stack_depth(pm_t *pm) {
  if (!pm)
    return 0;
  return pm->stack_depth;
}

const char *pm_get_page_name(pm_page_t *page) {
  if (!page)
    return NULL;
  return page->name;
}

bool pm_has_page(pm_t *pm, pm_page_t *page) {
  if (!pm || !page) return false;
  for (int i = 0; i < pm->stack_depth; i++) {
    if (pm->stack[i] == page) return true;
  }
  return false;
}

bool pm_is_top(pm_t *pm, pm_page_t *page) {
  if (!pm || !page || pm->stack_depth == 0) return false;
  return pm->stack[pm->stack_depth - 1] == page;
}

pm_page_t *pm_get_page_at(pm_t *pm, int index) {
  if (!pm || index < 0 || index >= pm->stack_depth) return NULL;
  return pm->stack[index];
}

void pm_replace_top(pm_t *pm, pm_page_t *page) {
  if (!pm || !page) return;
  if (pm->stack_depth == 0) {
    pm_push(pm, page);
    return;
  }
  pm_page_t *old = pm->stack[pm->stack_depth - 1];
  if (old == page) return;

  page_do_destroy(old);
  pm->stack_depth--;

  page_do_create(pm, page);
  pm->stack[pm->stack_depth++] = page;
  page_do_show(page);

  PM_LOGI(TAG, "replace_top: '%s' -> '%s' (depth=%d)",
          old->name, page->name, pm->stack_depth);
}

void pm_broadcast_event(pm_t *pm, int event_id, const void *data, size_t data_len) {
  if (!pm) return;

  pm_event_node_t *node = (pm_event_node_t *)pm_alloc(sizeof(pm_event_node_t));
  if (!node) {
    PM_LOGE(TAG, "broadcast_event: alloc failed");
    return;
  }
  memset(node, 0, sizeof(pm_event_node_t));
  node->event_id = event_id;
  node->data_len = data_len;
  node->broadcast = true;

  if (data && data_len > 0) {
    node->data = (uint8_t *)pm_alloc(data_len);
    if (!node->data) {
      PM_LOGE(TAG, "broadcast_event: data alloc failed (%zu bytes)", data_len);
      free(node);
      return;
    }
    memcpy(node->data, data, data_len);
  }

  event_queue_push(&pm->event_head, node);

  pm_schedule_event_processing(pm);
}

void pm_push_with_data(pm_t *pm, pm_page_t *page,
                       const void *data, size_t data_len) {
  if (!page) return;
  page_set_nav_data(page, data, data_len);
  pm_push(pm, page);
}

void pm_replace_top_with_data(pm_t *pm, pm_page_t *page,
                              const void *data, size_t data_len) {
  if (!page) return;
  page_set_nav_data(page, data, data_len);
  pm_replace_top(pm, page);
}

const void *pm_get_nav_data(pm_page_t *page, size_t *out_len) {
  if (!page || !page->nav_data || page->nav_data_len == 0) {
    if (out_len) *out_len = 0;
    return NULL;
  }
  if (out_len) *out_len = page->nav_data_len;
  return page->nav_data;
}
