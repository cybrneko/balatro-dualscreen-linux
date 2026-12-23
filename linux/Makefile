# SPDX-License-Identifier: GPL-3.0-or-later
CC ?= cc
PKG_CONFIG ?= pkg-config
WAYLAND_SCANNER ?= wayland-scanner
XDG_SHELL_XML ?= $(shell $(PKG_CONFIG) --variable=pkgdatadir wayland-protocols)/stable/xdg-shell/xdg-shell.xml
BUILD ?= ../build/linux
CFLAGS ?= -O2 -g
WAYLAND_CFLAGS = $(shell $(PKG_CONFIG) --cflags wayland-client)
WAYLAND_LIBS = $(shell $(PKG_CONFIG) --libs wayland-client)

all: $(BUILD)/libds-panel.so

$(BUILD):
	mkdir -p $@
$(BUILD)/xdg-shell-client.h: $(XDG_SHELL_XML) | $(BUILD)
	$(WAYLAND_SCANNER) client-header $< $@
$(BUILD)/xdg-shell.c: $(XDG_SHELL_XML) | $(BUILD)
	$(WAYLAND_SCANNER) private-code $< $@
$(BUILD)/libds-panel.so: panel.c $(BUILD)/xdg-shell-client.h $(BUILD)/xdg-shell.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -Wall -Wextra -Wno-unused-parameter -fPIC -shared -I$(BUILD) $(WAYLAND_CFLAGS) panel.c $(BUILD)/xdg-shell.c $(LDFLAGS) $(WAYLAND_LIBS) -o $@
.PHONY: all
