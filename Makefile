# Linux and macOS. On Windows, use build.cmd.
PS5_PAYLOAD_SDK ?= /opt/ps5-payload-sdk
include $(PS5_PAYLOAD_SDK)/toolchain/prospero.mk

VERSION := 0.1.0
ELF := ps5-presence-server.elf

$(ELF): src/main.c Makefile
	$(CC) -O2 -Wall -Wextra -Werror -DVERSION='"$(VERSION)"' -o $@ $< -lSceSystemService
	$(STRIP) $@

clean:
	rm -f $(ELF)

.PHONY: clean
