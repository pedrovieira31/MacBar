# Compilação cruzada (Linux/MSYS2) com mingw-w64:  make
ifeq ($(origin CXX),default)
CXX = x86_64-w64-mingw32-g++
endif
WINDRES ?= x86_64-w64-mingw32-windres
CXXFLAGS = -std=c++17 -O2 -municode -DUNICODE -D_UNICODE -Wall -Wno-unknown-pragmas -Wno-missing-braces -Wno-cast-function-type -ffunction-sections -fdata-sections
LDFLAGS  = -municode -mwindows -static -s -Wl,--gc-sections
LIBS     = -lgdiplus -ldwmapi -lshlwapi -lshell32 -lole32 -loleaut32 -luuid -lcomctl32 -lversion -lwlanapi \
           -liphlpapi -lws2_32 -lwbemuuid -ldxva2 -lpowrprof -lpropsys -lole32 -luser32 -lgdi32 -ladvapi32
SRC = src/main.cpp src/render.cpp src/system.cpp src/apps.cpp src/menubar.cpp src/dock.cpp src/cc.cpp src/menu.cpp src/menus.cpp src/tray.cpp src/monitor.cpp src/net.cpp src/audio.cpp src/input.cpp src/preview.cpp src/media.cpp
OBJ = $(SRC:src/%.cpp=build/%.o) build/res.o

all: MacBar.exe
build:
	mkdir -p build
build/%.o: src/%.cpp src/app.h | build
	$(CXX) $(CXXFLAGS) -c $< -o $@
build/res.o: res/MacBar.rc res/macbar.ico res/MacBar.manifest | build
	$(WINDRES) -c 65001 -I res res/MacBar.rc -O coff -o $@
MacBar.exe: $(OBJ)
	$(CXX) $(OBJ) -o $@ $(LDFLAGS) $(LIBS)
clean:
	rm -rf build MacBar.exe
