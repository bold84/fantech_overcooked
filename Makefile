CC ?= clang
CFLAGS ?= -Wall -Wextra -Werror -O2 -mmacosx-version-min=13.0
LDFLAGS ?= -framework IOKit -framework CoreFoundation -lsqlite3

SRCS = src/main.c src/usb_wake.c src/dll_patch.c src/status.c
OUT = dist/fantech-overcooked

.PHONY: all clean universal native

all: universal

universal: $(SRCS) src/common.h
	@mkdir -p dist
	$(CC) $(CFLAGS) -arch arm64 -arch x86_64 $(SRCS) $(LDFLAGS) -o $(OUT)
	@file $(OUT)

native: $(SRCS) src/common.h
	@mkdir -p dist
	$(CC) $(CFLAGS) $(SRCS) $(LDFLAGS) -o $(OUT)
	@file $(OUT)

clean:
	rm -f $(OUT)
