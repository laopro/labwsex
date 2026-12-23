# compila los programas propios: make -C ~/.config/labwc/src
# labwc-shell: barra, ventanas, bandeja, avisos, fondo, automontaje, inactividad y portapapeles (sin GTK)
PKGS = gtk+-3.0 json-glib-1.0 gio-unix-2.0
SPKGS = wayland-client pixman-1 libsystemd xkbcommon fontconfig
FLAGS = -Os -flto -pipe -fno-plt -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections -Wall -Wno-unused-parameter -Wno-deprecated-declarations
LINK = -s -Wl,-O1,--as-needed,--gc-sections,-z,now,-z,relro,--hash-style=gnu
PROTOS = wlr-foreign-toplevel:wlr-foreign-toplevel-management-unstable-v1 wlr-layer-shell:wlr-layer-shell-unstable-v1 \
         viewporter:viewporter xdg-shell:xdg-shell ext-idle-notify:ext-idle-notify-v1 ext-data-control:ext-data-control-v1 \
         cursor-shape:cursor-shape-v1 tablet:tablet-unstable-v2 ext-toplevel-list:ext-foreign-toplevel-list-v1 \
         wlr-output-power:wlr-output-power-management-unstable-v1 ext-capture-source:ext-image-capture-source-v1 \
         ext-copy-capture:ext-image-copy-capture-v1 wlr-gamma:wlr-gamma-control-unstable-v1 \
         virtual-keyboard:virtual-keyboard-unstable-v1 wlr-virtual-pointer:wlr-virtual-pointer-unstable-v1 \
         ext-session-lock:ext-session-lock-v1
GEN_H = $(foreach p,$(PROTOS),$(word 1,$(subst :, ,$(p))).h)
GEN_C = $(GEN_H:.h=.c)
SRC = main.c conf.c draw.c bar.c tray.c notify.c mount.c misc.c pane.c launcher.c screens.c snip.c desk.c preview.c lock.c emoji.c

all: ../bin/labwc-shell ../bin/labwc-settings ../bin/labwc-msg

# labwc-msg (atajos -> barra): solo libc, sin sh ni pgrep en cada tecla
../bin/labwc-msg: msg.c
	@mkdir -p ../bin
	$(CC) $(FLAGS) $(LINK) $< -o $@

# labwc-settings: ajustes graficos (GTK, solo mientras esta abierto)
../bin/labwc-settings: settings.c keyboard.h
	@mkdir -p ../bin
	$(CC) $(FLAGS) $(shell pkg-config --cflags $(PKGS)) $(LINK) $< -o $@ $(shell pkg-config --libs $(PKGS)) -lm

define proto
$(1).h: protocol/$(2).xml
	wayland-scanner client-header $$< $$@
$(1).c: protocol/$(2).xml
	wayland-scanner private-code $$< $$@
endef
$(foreach p,$(PROTOS),$(eval $(call proto,$(word 1,$(subst :, ,$(p))),$(word 2,$(subst :, ,$(p))))))

../bin/labwc-shell: $(SRC) shell.h emoji.h $(GEN_H) $(GEN_C)
	@mkdir -p ../bin
	$(CC) $(FLAGS) $(shell pkg-config --cflags $(SPKGS)) $(LINK) $(SRC) $(GEN_C) -o $@ $(shell pkg-config --libs $(SPKGS)) -lfcft -lpam -lz -lm

clean:
	rm -f $(GEN_H) $(GEN_C)
