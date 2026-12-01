SDK ?= $(CURDIR)/ps4-payload-sdk
CC := $(SDK)/bin/orbis-clang
LINKER := $(SDK)/ldscripts/elf_x86_64.x

CFLAGS := -O2 -Wall -fPIC -ffreestanding -fno-builtin \
          -DCURL_STATICLIB -I. -I$(SDK)/target/include
LDFLAGS := -T $(LINKER) -L$(SDK)/target/lib \
           -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lz \
           -lSceNet -lSceNetCtl -lSceAppInstUtil -lSceLibcInternal -lkernel

SRCS := main.c ps4_sys.c

all: ps4-catalog.elf

web_ui.h: web/index.html
	xxd -i web/index.html > web_ui.h

ps4-catalog.elf: web_ui.h $(SRCS)
	$(CC) $(CFLAGS) $(SRCS) -o $@ $(LDFLAGS)

clean:
	rm -f ps4-catalog.elf web_ui.h

.PHONY: all clean
