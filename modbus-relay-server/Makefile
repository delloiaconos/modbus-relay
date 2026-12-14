CPPFLAGS += $(shell pkg-config --cflags libmodbus)
LDLIBS += $(shell pkg-config --libs libmodbus)
CFLAGS ?= -O2 -Wall -Wextra -Wpedantic
TARGET = modbus-realy-server
SOURCES = main.c client.c server.c cache.c
HEADERS = client.h server.h cache.h

$(TARGET): $(SOURCES) $(HEADERS) Makefile
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -pthread $(SOURCES) $(LDFLAGS) $(LDLIBS) -o $@

.PHONY: test clean
test: $(TARGET)
	python3 test_server.py

clean:
	$(RM) $(TARGET)
