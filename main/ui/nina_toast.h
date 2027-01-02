#pragma once

/**
 * @file nina_toast.h
 * @brief Transient stacking toast notifications (thread-safe).
 *
 * nina_toast_show() / nina_toast_show_fmt() / nina_toast_show_timed() are
 * safe to call from ANY FreeRTOS task (WebSocket handler, data task, etc.).
 * They buffer the request in a spinlock-protected pending queue; an LVGL
 * timer drains the queue and creates the pill widgets in the LVGL context.
 */

#ifdef __cplusplus
extern "C" {
#endif

#include "lvgl.h"
#include <stdint.h>

typedef enum {
    TOAST_INFO,
    TOAST_SUCCESS,
    TOAST_WARNING,
    TOAST_ERROR
} toast_severity_t;

/** Create the toast container and tick timer.  Call once from LVGL context. */
void nina_toast_init(lv_obj_t *screen);

/** Show a toast notification.  Thread-safe: callable from any task. */
void nina_toast_show(toast_severity_t sev, const char *msg);

/** Printf-style wrapper around nina_toast_show().  Thread-safe. */
void nina_toast_show_fmt(toast_severity_t sev, const char *fmt, ...);

/**
 * Printf-style toast with an explicit on-screen lifetime.  Thread-safe.
 *
 * @param duration_ms  Lifetime override in ms, clamped to 1000..120000.
 *                     Pass 0 to use the configured default (toast_duration_s,
 *                     doubled for WARNING/ERROR) exactly like nina_toast_show().
 *
 * The per-toast countdown label ticks down the overridden lifetime.  If the
 * toast is deduplicated against an identical visible one, the newest request's
 * duration wins.
 */
void nina_toast_show_timed(toast_severity_t sev, uint32_t duration_ms, const char *fmt, ...);

/**
 * Printf-style error toast for unsafe conditions.  Thread-safe.
 *
 * Never waits: with every bar taken it replaces the oldest other one, which
 * comes back for the rest of its time when a bar is free.
 */
void nina_toast_show_safety(const char *fmt, ...);

/**
 * A setting was changed from outside the panel.  Thread-safe.
 *
 * Shows "name: value" for 3 seconds.  A value of the form "NN%" (0 to 100) is
 * drawn as a slider with the number.  One bar per setting: a new value for a
 * setting already on screen takes over its bar.  @p name must hold no colon.
 */
void nina_toast_show_setting(const char *name, const char *value);

/** Re-apply current theme colors to visible toasts (LVGL context only). */
void nina_toast_apply_theme(void);

#ifdef __cplusplus
}
#endif
