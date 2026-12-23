/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A private Wayland client for Armada's existing secondary compositor. */
#define _GNU_SOURCE
#include <wayland-client.h>
#include "xdg-shell-client.h"
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

/* Events consumed by the Lua adapter. One active contact, like Android. */
enum { DOWN = 1, MOVE, UP, CANCEL };
struct input_event { int kind, x, y; };
struct slot { struct wl_buffer *buffer; };
static struct {
    struct wl_display *display;
    struct wl_registry *registry;
    struct wl_compositor *compositor;
    struct wl_shm *shm;
    struct wl_output *output;
    struct wl_seat *seat;
    struct wl_touch *touch;
    struct wl_pointer *pointer;
    struct xdg_wm_base *shell;
    struct wl_surface *surface;
    struct xdg_surface *xdg;
    struct xdg_toplevel *top;
    struct wl_shm_pool *pool;
    struct wl_callback *frame;
    struct slot slots[3];
    uint32_t output_id, seat_id;
    uint32_t *pixels;
    int width, height, pending_w, pending_h, output_w, output_h;
    int configured, failed, closed, abgr, shown, active, touch_id, x, y;
    int pointer_x, pointer_y;
    size_t bytes;
    int64_t deadline;
} panel;
static struct input_event events[64];
static unsigned head, count;
static int64_t retry_at;
static int stopped;

static int64_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void emit(int kind, int x, int y)
{
    if (kind == MOVE && count && events[(head + count - 1) % 64].kind == MOVE) {
        events[(head + count - 1) % 64] = (struct input_event){kind, x, y};
        return;
    }
    if (count == 64) {
        head = count = 0;
        events[count++] = (struct input_event){CANCEL, 0, 0};
        panel.active = 0;
        return;
    }
    events[(head + count++) % 64] = (struct input_event){kind, x, y};
}

static void cancel(void)
{
    if (panel.active) emit(CANCEL, panel.x, panel.y);
    panel.active = 0;
}

static void contact(int kind, int x, int y)
{
    panel.x = x;
    panel.y = y;
    emit(kind, x, y);
}

static void touch_down(void *data, struct wl_touch *touch, uint32_t serial,
                       uint32_t time, struct wl_surface *surface, int32_t id,
                       wl_fixed_t x, wl_fixed_t y)
{
    if (panel.active || surface != panel.surface || !panel.shown) return;
    panel.active = 1;
    panel.touch_id = id;
    contact(DOWN, wl_fixed_to_int(x), wl_fixed_to_int(y));
}
static void touch_motion(void *data, struct wl_touch *touch, uint32_t time,
                         int32_t id, wl_fixed_t x, wl_fixed_t y)
{
    if (panel.active == 1 && id == panel.touch_id)
        contact(MOVE, wl_fixed_to_int(x), wl_fixed_to_int(y));
}
static void touch_up(void *data, struct wl_touch *touch, uint32_t serial,
                     uint32_t time, int32_t id)
{
    if (panel.active != 1 || id != panel.touch_id) return;
    contact(UP, panel.x, panel.y);
    panel.active = 0;
}
static void touch_frame(void *data, struct wl_touch *touch) {}
static void touch_cancel(void *data, struct wl_touch *touch) { cancel(); }
static const struct wl_touch_listener touch_events = {
    .down = touch_down, .up = touch_up, .motion = touch_motion,
    .frame = touch_frame, .cancel = touch_cancel,
};

/* Some Gamescope touch modes emulate a left mouse button. */
static void pointer_motion(void *data, struct wl_pointer *pointer, uint32_t time,
                           wl_fixed_t x, wl_fixed_t y)
{
    panel.pointer_x = wl_fixed_to_int(x);
    panel.pointer_y = wl_fixed_to_int(y);
    if (panel.active == 2) contact(MOVE, panel.pointer_x, panel.pointer_y);
}
static void pointer_enter(void *data, struct wl_pointer *pointer, uint32_t serial,
                          struct wl_surface *surface, wl_fixed_t x, wl_fixed_t y)
{
    wl_pointer_set_cursor(pointer, serial, NULL, 0, 0);
    pointer_motion(data, pointer, 0, x, y);
}
static void pointer_leave(void *data, struct wl_pointer *pointer, uint32_t serial,
                          struct wl_surface *surface)
{
    if (panel.active == 2) cancel();
}
static void pointer_button(void *data, struct wl_pointer *pointer, uint32_t serial,
                           uint32_t time, uint32_t button, uint32_t state)
{
    if (button != 0x110 || !panel.shown) return;
    if (state == WL_POINTER_BUTTON_STATE_PRESSED && !panel.active) {
        panel.active = 2;
        contact(DOWN, panel.pointer_x, panel.pointer_y);
    } else if (state == WL_POINTER_BUTTON_STATE_RELEASED && panel.active == 2) {
        contact(UP, panel.pointer_x, panel.pointer_y);
        panel.active = 0;
    }
}
static void pointer_axis(void *data, struct wl_pointer *pointer, uint32_t time,
                         uint32_t axis, wl_fixed_t value) {}
static const struct wl_pointer_listener pointer_events = {
    .enter = pointer_enter, .leave = pointer_leave, .motion = pointer_motion,
    .button = pointer_button, .axis = pointer_axis,
};
static void seat_caps(void *data, struct wl_seat *seat, uint32_t caps)
{
    if ((caps & WL_SEAT_CAPABILITY_TOUCH) && !panel.touch) {
        panel.touch = wl_seat_get_touch(seat);
        wl_touch_add_listener(panel.touch, &touch_events, NULL);
    } else if (!(caps & WL_SEAT_CAPABILITY_TOUCH) && panel.touch) {
        if (panel.active == 1) cancel();
        wl_touch_destroy(panel.touch);
        panel.touch = NULL;
    }
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !panel.pointer) {
        panel.pointer = wl_seat_get_pointer(seat);
        wl_pointer_add_listener(panel.pointer, &pointer_events, NULL);
    } else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && panel.pointer) {
        if (panel.active == 2) cancel();
        wl_pointer_destroy(panel.pointer);
        panel.pointer = NULL;
    }
}
static const struct wl_seat_listener seat_events = { .capabilities = seat_caps };
static void output_geometry(void *data, struct wl_output *output, int32_t x,
                            int32_t y, int32_t pw, int32_t ph, int32_t subpixel,
                            const char *make, const char *model, int32_t transform) {}
static void output_mode(void *data, struct wl_output *output, uint32_t flags,
                        int32_t w, int32_t h, int32_t refresh)
{
    if (flags & WL_OUTPUT_MODE_CURRENT) {
        panel.output_w = w;
        panel.output_h = h;
    }
}
static const struct wl_output_listener output_events = {
    .geometry = output_geometry, .mode = output_mode,
};
static void shm_format(void *data, struct wl_shm *shm, uint32_t format)
{
    if (format == WL_SHM_FORMAT_XBGR8888) panel.abgr = 1;
}
static const struct wl_shm_listener shm_events = { .format = shm_format };
static void ping(void *data, struct xdg_wm_base *shell, uint32_t serial)
{
    xdg_wm_base_pong(shell, serial);
}
static const struct xdg_wm_base_listener shell_events = { .ping = ping };
static void global(void *data, struct wl_registry *registry, uint32_t id,
                   const char *name, uint32_t version)
{
    if (!strcmp(name, wl_compositor_interface.name)) {
        panel.compositor = wl_registry_bind(registry, id, &wl_compositor_interface, 1);
    } else if (!strcmp(name, wl_shm_interface.name)) {
        panel.shm = wl_registry_bind(registry, id, &wl_shm_interface, 1);
        wl_shm_add_listener(panel.shm, &shm_events, NULL);
    } else if (!strcmp(name, wl_output_interface.name) && !panel.output) {
        panel.output_id = id;
        panel.output = wl_registry_bind(registry, id, &wl_output_interface, 1);
        wl_output_add_listener(panel.output, &output_events, NULL);
    } else if (!strcmp(name, wl_seat_interface.name) && !panel.seat) {
        panel.seat_id = id;
        panel.seat = wl_registry_bind(registry, id, &wl_seat_interface, 1);
        wl_seat_add_listener(panel.seat, &seat_events, NULL);
    } else if (!strcmp(name, xdg_wm_base_interface.name)) {
        panel.shell = wl_registry_bind(registry, id, &xdg_wm_base_interface, 1);
        xdg_wm_base_add_listener(panel.shell, &shell_events, NULL);
    }
}
static void global_remove(void *data, struct wl_registry *registry, uint32_t id)
{
    if (id == panel.output_id || id == panel.seat_id) panel.failed = 1;
}
static const struct wl_registry_listener registry_events = {
    .global = global, .global_remove = global_remove,
};
static void configure(void *data, struct xdg_surface *surface, uint32_t serial)
{
    xdg_surface_ack_configure(surface, serial);
    panel.configured = 1;
}
static const struct xdg_surface_listener surface_events = { .configure = configure };
static void top_configure(void *data, struct xdg_toplevel *top, int32_t w,
                          int32_t h, struct wl_array *states)
{
    if (w > 0 && h > 0) {
        panel.pending_w = w;
        panel.pending_h = h;
    }
}
static void top_close(void *data, struct xdg_toplevel *top) { panel.closed = 1; }
static const struct xdg_toplevel_listener top_events = {
    .configure = top_configure, .close = top_close,
};
static void release_buffer(void *data, struct wl_buffer *buffer)
{
    /* Gamescope caches shm textures by wl_buffer identity. */
    wl_buffer_destroy(buffer);
    ((struct slot *)data)->buffer = NULL;
}
static const struct wl_buffer_listener buffer_events = { .release = release_buffer };
static void frame_done(void *data, struct wl_callback *callback, uint32_t time)
{
    wl_callback_destroy(callback);
    panel.frame = NULL;
    if (!panel.shown) fprintf(stderr, "Balatro DS: secondary frame %dx%d\n", panel.width, panel.height);
    panel.shown = 1;
    panel.deadline = 0;
}
static const struct wl_callback_listener frame_events = { .done = frame_done };

static void free_buffers(void)
{
    if (panel.frame) wl_callback_destroy(panel.frame);
    panel.frame = NULL;
    for (int i = 0; i < 3; ++i) {
        if (panel.slots[i].buffer) wl_buffer_destroy(panel.slots[i].buffer);
        panel.slots[i].buffer = NULL;
    }
    if (panel.pool) wl_shm_pool_destroy(panel.pool);
    if (panel.pixels) munmap(panel.pixels, panel.bytes * 3);
    panel.pool = NULL;
    panel.pixels = NULL;
    panel.shown = 0;
}
static void disconnect_panel(void)
{
    cancel();
    if (!panel.display) return;
    free_buffers();
    if (panel.touch) wl_touch_destroy(panel.touch);
    if (panel.pointer) wl_pointer_destroy(panel.pointer);
    if (panel.seat) wl_seat_destroy(panel.seat);
    if (panel.top) xdg_toplevel_destroy(panel.top);
    if (panel.xdg) xdg_surface_destroy(panel.xdg);
    if (panel.surface) wl_surface_destroy(panel.surface);
    if (panel.shell) xdg_wm_base_destroy(panel.shell);
    if (panel.output) wl_output_destroy(panel.output);
    if (panel.shm) wl_shm_destroy(panel.shm);
    if (panel.compositor) wl_compositor_destroy(panel.compositor);
    if (panel.registry) wl_registry_destroy(panel.registry);
    wl_display_flush(panel.display);
    wl_display_disconnect(panel.display);
    memset(&panel, 0, sizeof(panel));
}
static int allocate(int w, int h)
{
    if (w < 1 || h < 1 || w > 4096 || h > 4096) return 0;
    cancel();
    free_buffers();
    size_t bytes = (size_t)w * h * 4;
    int fd = memfd_create("balatro-bottom", MFD_CLOEXEC);
    if (fd < 0) return 0;
    if (ftruncate(fd, bytes * 3) != 0) { close(fd); return 0; }
    void *map = mmap(NULL, bytes * 3, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) { close(fd); return 0; }
    panel.pixels = map;
    panel.bytes = bytes;
    panel.width = w;
    panel.height = h;
    panel.pool = wl_shm_create_pool(panel.shm, fd, bytes * 3);
    close(fd);
    panel.deadline = now_ms() + 5000;
    return panel.pool != NULL;
}

static void connect_panel(const char *name)
{
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    int n;
    if (name[0] == '/') n = snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", name);
    else if (runtime) n = snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/%s", runtime, name);
    else return;
    if (n < 0 || (size_t)n >= sizeof(addr.sun_path)) return;
    /* Explicit socket: inherited WAYLAND_SOCKET must never redirect us to top. */
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return;
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) { close(fd); return; }
    panel.display = wl_display_connect_to_fd(fd);
    if (!panel.display) return;
    panel.registry = wl_display_get_registry(panel.display);
    wl_registry_add_listener(panel.registry, &registry_events, NULL);
    panel.deadline = now_ms() + 5000;
}

/* Called once per game update. No blocking Wayland round trips. */
int ds_panel_update(const char *socket_name)
{
    int64_t now = now_ms();
    if (stopped) return 0;
    if (!panel.display) {
        if (now < retry_at) return 0;
        retry_at = now + 2000;
        connect_panel(socket_name);
        if (!panel.display) return 0;
    }
    if (wl_display_dispatch_pending(panel.display) < 0) goto failed;
    if (wl_display_flush(panel.display) < 0 && errno != EAGAIN) goto failed;
    struct pollfd fd = { .fd = wl_display_get_fd(panel.display), .events = POLLIN };
    if (poll(&fd, 1, 0) > 0) {
        if (fd.revents & (POLLHUP | POLLERR | POLLNVAL)) goto failed;
        if ((fd.revents & POLLIN) && wl_display_dispatch(panel.display) < 0) goto failed;
    }
    if (panel.closed) { stopped = 1; goto failed; }
    if (panel.failed || (panel.deadline && now > panel.deadline)) goto failed;
    if (!panel.surface && panel.compositor && panel.shell && panel.shm && panel.output) {
        panel.surface = wl_compositor_create_surface(panel.compositor);
        panel.xdg = xdg_wm_base_get_xdg_surface(panel.shell, panel.surface);
        xdg_surface_add_listener(panel.xdg, &surface_events, NULL);
        panel.top = xdg_surface_get_toplevel(panel.xdg);
        xdg_toplevel_add_listener(panel.top, &top_events, NULL);
        xdg_toplevel_set_title(panel.top, "Balatro Dual Screen");
        xdg_toplevel_set_app_id(panel.top, "org.balatro.dualscreen");
        xdg_toplevel_set_fullscreen(panel.top, panel.output);
        wl_surface_commit(panel.surface);
    }
    if (panel.configured) {
        int w = panel.pending_w ? panel.pending_w : panel.output_w;
        int h = panel.pending_h ? panel.pending_h : panel.output_h;
        if (w > 0 && h > 0 && (!panel.pool || w != panel.width || h != panel.height)) {
            if (!allocate(w, h)) goto failed;
        }
    }
    return panel.pool != NULL;
failed:
    disconnect_panel();
    retry_at = now + 2000;
    return 0;
}
int ds_panel_width(void) { return panel.width; }
int ds_panel_height(void) { return panel.height; }
int ds_panel_poll(struct input_event *event)
{
    if (!count) return 0;
    *event = events[head];
    head = (head + 1) % 64;
    --count;
    return 1;
}
static int free_slot(void)
{
    if (!panel.pool || panel.frame) return -1;
    for (int i = 0; i < 3; ++i) if (!panel.slots[i].buffer) return i;
    return -1;
}
int ds_panel_ready(void) { return free_slot() >= 0; }
int ds_panel_present(const void *rgba, size_t size, int w, int h)
{
    int slot = free_slot();
    if (slot < 0 || !rgba || w != panel.width || h != panel.height || size != panel.bytes) return 0;
    uint32_t *dst = panel.pixels + (size_t)slot * w * h;
    if (panel.abgr) memcpy(dst, rgba, size);
    else {
        const uint32_t *src = rgba;
        for (size_t i = 0; i < size / 4; ++i) {
            uint32_t p = src[i];
            dst[i] = (p & 0xff00ff00u) | ((p & 0xffu) << 16) | ((p >> 16) & 0xffu);
        }
    }
    struct slot *s = &panel.slots[slot];
    s->buffer = wl_shm_pool_create_buffer(panel.pool, slot * panel.bytes, w, h, w * 4,
        panel.abgr ? WL_SHM_FORMAT_XBGR8888 : WL_SHM_FORMAT_XRGB8888);
    wl_buffer_add_listener(s->buffer, &buffer_events, s);
    panel.frame = wl_surface_frame(panel.surface);
    wl_callback_add_listener(panel.frame, &frame_events, NULL);
    wl_surface_attach(panel.surface, s->buffer, 0, 0);
    wl_surface_damage(panel.surface, 0, 0, w, h);
    wl_surface_commit(panel.surface);
    if (wl_display_flush(panel.display) < 0 && errno != EAGAIN) panel.failed = 1;
    return 1;
}
void ds_panel_close(void) { disconnect_panel(); stopped = 1; }
