CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -std=c11
PKG_CFLAGS := $(shell pkg-config --cflags gtk+-3.0)
PKG_LIBS := $(shell pkg-config --libs gtk+-3.0)

TARGET := ipch
SRC := src/main.c
OBJ := $(SRC:.c=.o)

PREFIX ?= /usr
DESTDIR ?=

.PHONY: all clean install uninstall

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CC) $(OBJ) -o $(TARGET) $(PKG_LIBS)

%.o: %.c
	$(CC) $(CFLAGS) $(PKG_CFLAGS) -c $< -o $@

install: $(TARGET)
	install -d "$(DESTDIR)$(PREFIX)/bin"
	install -m 755 $(TARGET) "$(DESTDIR)$(PREFIX)/bin/$(TARGET)"
	install -d "$(DESTDIR)$(PREFIX)/share/applications"
	install -m 644 ipch.desktop "$(DESTDIR)$(PREFIX)/share/applications/ipch.desktop"
	install -d "$(DESTDIR)$(PREFIX)/share/icons/hicolor/256x256/apps"
	@if [ -f ipch.png ]; then \
		install -m 644 ipch.png "$(DESTDIR)$(PREFIX)/share/icons/hicolor/256x256/apps/ipch.png"; \
	fi
	install -d "$(DESTDIR)$(PREFIX)/share/ipch"
	@for ref_dir in Papirus Oxylite; do \
		if [ -d "$$ref_dir" ]; then \
			cp -r "$$ref_dir" "$(DESTDIR)$(PREFIX)/share/ipch/"; \
		fi; \
	done

uninstall:
	rm -f "$(DESTDIR)$(PREFIX)/bin/$(TARGET)"
	rm -f "$(DESTDIR)$(PREFIX)/share/applications/ipch.desktop"
	rm -f "$(DESTDIR)$(PREFIX)/share/icons/hicolor/256x256/apps/ipch.png"
	rm -rf "$(DESTDIR)$(PREFIX)/share/ipch"

clean:
	rm -f $(OBJ) $(TARGET)
