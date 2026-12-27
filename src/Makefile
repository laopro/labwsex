# make            compila todo a ../bin          (make -j: mas rapido; solo se recompila lo que cambio)
# make asan       lo mismo en $(ASAN_DIR) con detectores de errores de memoria (./dev.sh asan)
# Los .c se encuentran solos: para agregar un archivo basta crearlo en la carpeta de su modulo.
BIN = ../bin
BUILD = ../build
OPT = -Os -flto=auto -pipe -fno-plt -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections
LINK = -s -Wl,-O1,--as-needed,--gc-sections,-z,now,-z,relro,--hash-style=gnu
CFLAGS_ALL = $(OPT) -Wall -Wno-unused-parameter -Wno-deprecated-declarations -I. -I$(BUILD)/proto -MMD -MP
GTK = gtk+-3.0 json-glib-1.0 gio-unix-2.0
SHELL_PKGS = wayland-client pixman-1 libpng libsystemd xkbcommon fontconfig
GTK_CFLAGS := $(shell pkg-config --cflags $(GTK))
SHELL_CFLAGS := $(shell pkg-config --cflags $(SHELL_PKGS))

# protocolos de Wayland: NOMBRE:ARCHIVO -> $(BUILD)/proto/NOMBRE.h y .c. Los estandar los trae el paquete wayland-protocols;
# en protocol/ solo estan los de wlroots, que no todas las distros empaquetan
XML = $(firstword $(wildcard protocol/$(1).xml $(WP)/*/*/$(1).xml) $(1).xml-falta-wayland-protocols)
WP := $(shell pkg-config --variable=pkgdatadir wayland-protocols)
PROTOS = wlr-foreign-toplevel:wlr-foreign-toplevel-management-unstable-v1 wlr-layer-shell:wlr-layer-shell-unstable-v1 \
         viewporter:viewporter xdg-shell:xdg-shell ext-idle-notify:ext-idle-notify-v1 ext-data-control:ext-data-control-v1 \
         cursor-shape:cursor-shape-v1 tablet:tablet-unstable-v2 ext-toplevel-list:ext-foreign-toplevel-list-v1 \
         wlr-output-power:wlr-output-power-management-unstable-v1 ext-capture-source:ext-image-capture-source-v1 \
         ext-copy-capture:ext-image-copy-capture-v1 wlr-gamma:wlr-gamma-control-unstable-v1 \
         virtual-keyboard:virtual-keyboard-unstable-v1 wlr-virtual-pointer:wlr-virtual-pointer-unstable-v1 \
         ext-session-lock:ext-session-lock-v1 wlr-screencopy:wlr-screencopy-unstable-v1
PROTO_NAMES = $(foreach p,$(PROTOS),$(word 1,$(subst :, ,$(p))))
PROTO_H = $(PROTO_NAMES:%=$(BUILD)/proto/%.h)

SETTINGS_SRC = $(wildcard settings/*.c)
SHELL_SRC = $(filter-out $(SETTINGS_SRC),$(wildcard */*.c))
SETTINGS_OBJ = $(SETTINGS_SRC:%.c=$(BUILD)/%.o) $(BUILD)/vendor/nanosvg.o
SHELL_OBJ = $(SHELL_SRC:%.c=$(BUILD)/%.o) $(PROTO_NAMES:%=$(BUILD)/proto/%.o)

all: $(BIN)/labwc-shell $(BIN)/labwc-settings $(BIN)/labwc-msg $(BIN)/labwsex-thunar.so

# el escritorio entero en un proceso, sin GTK
$(BIN)/labwc-shell: $(SHELL_OBJ) | $(BIN)
	$(CC) $(OPT) $(LINK) $^ -o $@ $(shell pkg-config --libs $(SHELL_PKGS)) -lfcft -lpam -lm
# ajustes graficos (GTK, solo mientras esta abierto)
$(BIN)/labwc-settings: $(SETTINGS_OBJ) | $(BIN)
	$(CC) $(OPT) $(LINK) $^ -o $@ $(shell pkg-config --libs $(GTK)) -lm
# atajos -> barra: solo libc, para que cada tecla cueste lo minimo
$(BIN)/labwc-msg: msg.c Makefile | $(BIN)
	$(CC) $(OPT) $(LINK) -Wall $< -o $@
# complemento de Thunar: Ctrl+Z compartido (install.sh lo copia a la carpeta de Thunar)
$(BIN)/labwsex-thunar.so: thunar.c Makefile | $(BIN)
	$(CC) $(OPT) -shared -fPIC -Wall -Wno-deprecated-declarations $(shell pkg-config --cflags gtk+-3.0) $(LINK) $< -o $@ $(shell pkg-config --libs gtk+-3.0)

$(BUILD)/settings/%.o: settings/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS_ALL) $(GTK_CFLAGS) -c $< -o $@
$(BUILD)/proto/%.o: $(BUILD)/proto/%.c Makefile
	$(CC) $(CFLAGS_ALL) $(SHELL_CFLAGS) -c $< -o $@
$(BUILD)/%.o: %.c Makefile | $(PROTO_H)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS_ALL) $(SHELL_CFLAGS) -c $< -o $@

define proto
$(BUILD)/proto/$(1).h: $(call XML,$(2))
	@mkdir -p $$(@D)
	wayland-scanner client-header $$< $$@
$(BUILD)/proto/$(1).c: $(call XML,$(2))
	@mkdir -p $$(@D)
	wayland-scanner private-code $$< $$@
endef
$(foreach p,$(PROTOS),$(eval $(call proto,$(word 1,$(subst :, ,$(p))),$(word 2,$(subst :, ,$(p))))))

$(BIN):
	mkdir -p $@
ASAN_DIR = ../asan
asan:
	$(MAKE) BIN=$(ASAN_DIR)/bin BUILD=$(ASAN_DIR)/build LINK= OPT="-O1 -g -w -fsanitize=address,undefined -fno-omit-frame-pointer"
clean:
	rm -rf $(BUILD)
.PHONY: all asan clean
.SECONDARY:
-include $(SHELL_OBJ:.o=.d) $(SETTINGS_OBJ:.o=.d)
