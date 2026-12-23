-- SPDX-License-Identifier: GPL-3.0-or-later
-- Translate native Wayland contacts into the same semantic events as Android.
local ffi = require('ffi')
ffi.cdef[[
struct input_event { int kind, x, y; };
int ds_panel_update(const char *socket_name);
int ds_panel_width(void);
int ds_panel_height(void);
int ds_panel_poll(struct input_event *event);
int ds_panel_ready(void);
int ds_panel_present(const void *rgba, size_t size, int w, int h);
void ds_panel_close(void);
]]
local path = assert(os.getenv('BALATRO_DS_PANEL'), 'No native panel library configured')
local native = ffi.load(path)
local socket = os.getenv('BALATRO_DS_SOCKET') or 'gamescope-secondary'
local event = ffi.new('struct input_event[1]')
local backend = {linux = true}
local snapshot = {cards = {}, generation = 0}
local gesture
local pending = {}
local present = false

function backend.available()
    if os.getenv('BALATRO_DS_DISABLE') == '1' then return false end
    present = native.ds_panel_update(socket) ~= 0
    return present
end

function backend.panel_size()
    if present then return ('%dx%d'):format(native.ds_panel_width(), native.ds_panel_height()) end
end

function backend.ready()
    return native.ds_panel_ready() ~= 0
end

function backend.push_snapshot(snap)
    snapshot = snap
    return true
end

function backend.push_pixels2(ptr, size, w, h)
    return native.ds_panel_present(ptr, size, w, h) ~= 0
end

-- The frame is fully rendered at surface dimensions, so no extra touch scaling.
local function card_at(x, y)
    for i = #snapshot.cards, 1, -1 do
        local c = snapshot.cards[i]
        if c.w and c.h and x >= c.x and x < c.x + c.w and y >= c.y and y < c.y + c.h then
            return i - 1
        end
    end
end

local function emit(name, arg)
    pending[#pending + 1] = ('%s:%s:%d'):format(name, arg or '', snapshot.generation)
end

local function finish(cancelled, x, y)
    if not gesture then return end
    if gesture.dragging then emit('DRAG_END') end
    emit('HOVER_END')
    if not cancelled and not gesture.dragging then emit('CLICK', x .. '|' .. y) end
    gesture = nil
end

function backend.poll()
    while #pending == 0 and native.ds_panel_poll(event) ~= 0 do
        local kind, x, y = tonumber(event[0].kind), tonumber(event[0].x), tonumber(event[0].y)
        if kind == 4 or not present or not DS.active then
            finish(true, x, y)
        elseif kind == 1 then
            finish(true, x, y)
            gesture = {x = x, y = y, card = card_at(x, y)}
            emit('HOVER_AT', x .. '|' .. y)
        elseif kind == 2 and gesture and gesture.card then
            local dx, dy = x - gesture.x, y - gesture.y
            if gesture.dragging or dx * dx + dy * dy >= 24 * 24 then
                gesture.dragging = true
                emit('DRAG_CARD', gesture.card .. '|' .. x .. '|' .. y)
            end
        elseif kind == 3 then
            finish(false, x, y)
        end
    end
    return table.remove(pending, 1)
end

function backend.close()
    native.ds_panel_close()
end

return backend
