CPPFLAGS += -Iinclude $(shell pkg-config --cflags libmodbus)
LDLIBS += $(shell pkg-config --libs libmodbus)
CFLAGS ?= -O2 -Wall -Wextra -Wpedantic
TARGET = modbus-realy-server
SOURCES := $(wildcard src/*.c)
HEADERS := $(wildcard include/*.h)

$(TARGET): $(SOURCES) $(HEADERS) Makefile
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -pthread $(SOURCES) $(LDFLAGS) $(LDLIBS) -o $@

.PHONY: test clean
test: $(TARGET)
	python3 test_server.py

clean:
	$(RM) $(TARGET)
