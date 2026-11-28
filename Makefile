# QNX Neutrino 8.0, x86_64
PLATFORM ?= x86_64

CC      = qcc -Vgcc_nto$(PLATFORM)
CFLAGS  = -Wall -Wextra -g
LDLIBS  = -lsocket

TARGET  = build/rtos_monitor
SRC     = src/rtos_monitor.c

all: $(TARGET)

$(TARGET): $(SRC)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

clean:
	rm -rf build

.PHONY: all clean
