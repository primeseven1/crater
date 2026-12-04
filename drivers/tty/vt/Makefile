ifeq ($(CONFIG_DRIVER_TTY_VT), y)

# Since flanterm uses standard headers, we want to disable the standard includes create our own headers to avoid conflicts
VT_CFLAGS := -nostdinc -I./drivers/tty/vt/include
FLANTERM_CFLAGS := -DFLANTERM_FB_DISABLE_BUMP_ALLOC \
		   -DFLANTERM_FB_WIDTH_LIMIT=0xffffffff \
		   -DFLANTERM_FB_HEIGHT_LIMIT=0xffffffff \
		   -Wno-implicit-fallthrough -Wno-missing-prototypes
C_SOURCE_FILES += $(shell find ./drivers/tty/vt/flanterm/src -type f -name '*.c')
C_SOURCE_FILES += ./drivers/tty/vt/term.c ./drivers/tty/vt/tty.c

./drivers/tty/vt/%.o: ./drivers/tty/vt/%.c
	@echo "[CC] $@"
	@sparse $(CFLAGS) $(SPARSE_CFLAGS) $(VT_CFLAGS) $(FLANTERM_CFLAGS) $<
	@$(CC) $(CFLAGS) $(VT_CFLAGS) $(FLANTERM_CFLAGS) $< -o $@

endif
