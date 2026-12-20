# MaxEco build.
#   make            tray without libc (x86_64) plus the root helper
#   make LIBC=1     tray linked to the system C library (any architecture)
#   make install DESTDIR=... PREFIX=/usr

PREFIX ?= /usr
BINDIR ?= $(PREFIX)/bin
LIBDIR ?= $(PREFIX)/lib
DATADIR ?= $(PREFIX)/share
UNITDIR ?= $(LIBDIR)/systemd/system
CC ?= cc
PKG_CONFIG ?= pkg-config
CXXFLAGS ?= -O2 -pipe

WARN = -Wall -Wextra -Wno-unused-function -Wshadow -Wformat=2
TRAY_BASE = -Os -std=gnu11 $(WARN) -fno-asynchronous-unwind-tables -fno-unwind-tables \
            -fno-ident -ffunction-sections -fdata-sections
ifeq ($(LIBC),1)
TRAY_CFLAGS = $(TRAY_BASE) -DMAXECO_LIBC -D_FORTIFY_SOURCE=2 -fstack-protector-strong
TRAY_LDFLAGS = -Wl,--gc-sections -Wl,-z,relro,-z,now -s
else
TRAY_CFLAGS = $(TRAY_BASE) -ffreestanding -fno-builtin -fno-stack-protector -fno-pie \
              -fno-tree-loop-distribute-patterns -fcf-protection=none
TRAY_LDFLAGS = -nostdlib -static -no-pie -Wl,--gc-sections -Wl,--build-id=none \
               -Wl,-z,noexecstack -Wl,-z,norelro -s
endif
HELPER_CFLAGS = -O2 -std=gnu11 $(WARN) -fstack-protector-strong -fPIE
ifeq ($(findstring FORTIFY,$(CPPFLAGS) $(CFLAGS)),)
HELPER_CFLAGS += -D_FORTIFY_SOURCE=2
endif
HELPER_LDFLAGS = -pie -Wl,-z,relro,-z,now -ldl

# The controls and update windows are short-lived Qt programs, built when Qt 6 Widgets
# is there. Ubuntu 22.04 has Qt 6 without .pc files, so the headers are looked up too. Without
# it the updater falls back on kdialog, zenity or a notification.
QT_CFLAGS := $(shell $(PKG_CONFIG) --cflags Qt6Widgets 2>/dev/null)
QT_LIBS := $(shell $(PKG_CONFIG) --libs Qt6Widgets 2>/dev/null)
ifeq ($(QT_LIBS),)
QT_INC := $(firstword $(patsubst %/QtWidgets,%,$(wildcard /usr/include/qt6/QtWidgets /usr/include/*/qt6/QtWidgets)))
ifneq ($(QT_INC),)
QT_CFLAGS := -I$(QT_INC) -I$(QT_INC)/QtWidgets -I$(QT_INC)/QtGui -I$(QT_INC)/QtCore
QT_LIBS := -lQt6Widgets -lQt6Gui -lQt6Core
endif
endif
DIALOG := $(if $(QT_LIBS),build/update-dialog build/controls)

all: build/maxeco build/maxeco-helper $(DIALOG)

build/maxeco: src/maxeco.c src/rt.h src/dbus.h src/profile.h
	@mkdir -p build
	$(CC) $(TRAY_CFLAGS) -o $@ src/maxeco.c $(TRAY_LDFLAGS)

build/maxeco-helper: src/maxeco-helper.c src/profile.h
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HELPER_CFLAGS) -o $@ src/maxeco-helper.c $(LDFLAGS) $(HELPER_LDFLAGS)

build/update-dialog build/controls: build/%: src/%.cpp src/profile.h
	@mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -std=c++17 -fPIC $(WARN) $(QT_CFLAGS) -o $@ $< $(LDFLAGS) $(QT_LIBS) -s

install: all
	install -Dm755 build/maxeco $(DESTDIR)$(BINDIR)/maxeco
	install -Dm755 build/maxeco-helper $(DESTDIR)$(LIBDIR)/maxeco/maxeco-helper
	install -Dm755 data/update.sh $(DESTDIR)$(LIBDIR)/maxeco/update.sh
	if [ -f build/update-dialog ]; then install -Dm755 build/update-dialog $(DESTDIR)$(LIBDIR)/maxeco/update-dialog; fi
	if [ -f build/controls ]; then install -Dm755 build/controls $(DESTDIR)$(LIBDIR)/maxeco/controls; fi
	install -Dm644 data/maxeco.service $(DESTDIR)$(UNITDIR)/maxeco.service
	install -Dm644 data/maxeco-level@.service $(DESTDIR)$(UNITDIR)/maxeco-level@.service
	install -Dm644 data/maxeco-resume.service $(DESTDIR)$(UNITDIR)/maxeco-resume.service
	for t in suspend hibernate hybrid-sleep suspend-then-hibernate; do \
	  install -dm755 $(DESTDIR)$(UNITDIR)/$$t.target.wants; \
	  ln -sf ../maxeco-resume.service $(DESTDIR)$(UNITDIR)/$$t.target.wants/maxeco-resume.service; \
	done
	install -Dm644 data/50-maxeco.rules $(DESTDIR)$(DATADIR)/polkit-1/rules.d/50-maxeco.rules
	install -Dm644 data/maxeco.desktop $(DESTDIR)$(DATADIR)/applications/maxeco.desktop
	for i in maxeco $(foreach p,0 10 20 30 40 50 60 70 80 90 100,maxeco-tray-$(p)); do \
	  install -Dm644 data/icons/$$i.svg $(DESTDIR)$(DATADIR)/icons/hicolor/scalable/apps/$$i.svg; \
	done
	install -Dm644 LICENSE $(DESTDIR)$(DATADIR)/licenses/maxeco/LICENSE

clean:
	rm -rf build

.PHONY: all install clean

build/t_controls: tests/t_controls.cpp src/controls.cpp src/profile.h
	@mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -std=c++17 -fPIC $(WARN) $(QT_CFLAGS) -o $@ $< $(LDFLAGS) $(QT_LIBS)
