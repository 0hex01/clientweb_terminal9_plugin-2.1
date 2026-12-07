CXX ?= g++
PKG_CONFIG ?= pkg-config
CXXFLAGS ?= -O2 -Wall -Wextra -std=c++20
CEF_ROOT ?= $(HOME)/.cache/clientweb/cef/cef_binary_156.0.31+ge603d97+chromium-156.0.8078.146_linux64_minimal
CEF_WRAPPER := $(CEF_ROOT)/build/libcef_dll_wrapper/libcef_dll_wrapper.a
GTK_VTE_CFLAGS := $(shell $(PKG_CONFIG) --cflags gtk+-3.0 vte-2.91)
GTK_VTE_LIBS := $(shell $(PKG_CONFIG) --libs gtk+-3.0 vte-2.91)
PLUGIN_CFLAGS := $(shell $(PKG_CONFIG) --cflags gtk+-3.0 vte-2.91 gmodule-2.0)
PLUGIN_LIBS := $(shell $(PKG_CONFIG) --libs gtk+-3.0 vte-2.91 gmodule-2.0)

.PHONY: all clean clientweb-native-plugin cef-browser-helper cef-socket-probe prepare-cef-runtime

all: clientweb-app cef-browser-helper

clientweb-native-plugin: clientweb-native.so

clientweb-app: clientweb-app.cpp terminal9-native-plugin.h cef-browser-helper.bin Makefile
	$(CXX) $(CXXFLAGS) $(GTK_VTE_CFLAGS) \
		-DCLIENTWEB_CEF_ROOT='"$(CEF_ROOT)"' \
		-I$(CEF_ROOT) -I$(CEF_ROOT)/include -I$(CEF_ROOT)/include/internal \
		-o $@ $< $(CEF_WRAPPER) -L$(CEF_ROOT)/Release \
		-Wl,-rpath,$(CEF_ROOT)/Release -lcef $(GTK_VTE_LIBS) -lX11 -ldl -pthread

clientweb-native.so: clientweb-app.cpp terminal9-native-plugin.h cef-browser-helper.bin Makefile
	$(CXX) $(CXXFLAGS) $(PLUGIN_CFLAGS) -fPIC -shared \
		-DCLIENTWEB_CEF_ROOT='"$(CEF_ROOT)"' \
		-I$(CEF_ROOT) -I$(CEF_ROOT)/include -I$(CEF_ROOT)/include/internal \
		-o $@ $< $(CEF_WRAPPER) -L$(CEF_ROOT)/Release \
		-Wl,-rpath,$(CEF_ROOT)/Release -lcef $(PLUGIN_LIBS) -lX11 -ldl -pthread

cef-browser-helper: cef-browser-helper.bin

prepare-cef-runtime:
	@for f in icudtl.dat chrome_100_percent.pak chrome_200_percent.pak resources.pak; do \
		test -e "$(CEF_ROOT)/Release/$$f" || \
			ln -s "../Resources/$$f" "$(CEF_ROOT)/Release/$$f"; \
	done
	@test -e "$(CEF_ROOT)/Release/locales" || \
		ln -s ../Resources/locales "$(CEF_ROOT)/Release/locales"

cef-browser-helper.bin: cef/cef_browser_helper.cpp Makefile | prepare-cef-runtime
	$(CXX) -O2 -Wall -Wextra -std=c++20 -fPIC $(GTK_VTE_CFLAGS) \
		-DCLIENTWEB_CEF_ROOT='"$(CEF_ROOT)"' \
		-I$(CEF_ROOT) -I$(CEF_ROOT)/include -I$(CEF_ROOT)/include/internal \
		-o $@ $< $(CEF_WRAPPER) -L$(CEF_ROOT)/Release -Wl,-rpath,$(CEF_ROOT)/Release \
		-lcef $(GTK_VTE_LIBS) -lX11 -ldl -pthread

cef-socket-probe: cef-socket-probe.bin

cef-socket-probe.bin: cef/cef_socket_probe.cpp
	$(CXX) -O2 -Wall -Wextra -std=c++17 $(GTK_VTE_CFLAGS) \
		-o $@ $< $(GTK_VTE_LIBS) -lX11

clean:
	rm -f clientweb-app clientweb-native.so cef-browser-helper.bin cef-socket-probe.bin
