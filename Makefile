CXX = g++
WINDRES = windres
CXXFLAGS = -std=c++17 -O2 -Wall -Wextra -Wpedantic -Ithird_party
LDFLAGS_GUI = -mwindows -static -lhid -luser32 -lshell32 -lole32 -loleaut32 -lwbemuuid -luuid -lws2_32 -lcrypt32

TARGET = corner.exe
SRCS = main.cpp touchpad.cpp gesture_engine.cpp config.cpp system_actions.cpp telemetry_server.cpp
OBJS = $(SRCS:.cpp=.o) corner_res.o

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDFLAGS_GUI)

corner_res.o: corner.rc resource.hpp assets/corner.ico assets/tray-active.ico assets/tray-paused.ico
	$(WINDRES) corner.rc -O coff -o corner_res.o

ui_asset.hpp: ui/index.html scripts/embed_ui.ps1
	powershell -NoProfile -ExecutionPolicy Bypass -File scripts/embed_ui.ps1 -InputPath ui/index.html -OutputPath ui_asset.hpp

main.o: main.cpp ui_asset.hpp resource.hpp touchpad.hpp gesture_engine.hpp config.hpp system_actions.hpp telemetry_server.hpp
	$(CXX) $(CXXFLAGS) -c main.cpp -o main.o

%.o: %.cpp touchpad.hpp gesture_engine.hpp config.hpp system_actions.hpp telemetry_server.hpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	del /Q *.o *.exe ui_asset.hpp 2>nul || exit 0
