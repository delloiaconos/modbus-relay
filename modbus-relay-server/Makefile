CPPFLAGS += $(shell pkg-config --cflags libmodbus)
LDLIBS += $(shell pkg-config --libs libmodbus)
CFLAGS ?= -O2 -Wall -Wextra -Wpedantic
TARGET = modbus-realy-server

$(TARGET): server.c Makefile
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -pthread $< $(LDFLAGS) $(LDLIBS) -o $@

.PHONY: test clean
test: $(TARGET)
	python3 test_server.py

clean:
	$(RM) $(TARGET)
