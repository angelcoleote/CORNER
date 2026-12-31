CXX = g++
CXXFLAGS = -std=c++17 -O2 -Wall -Wextra -Wpedantic -Ithird_party
LDFLAGS_GUI = -mwindows -lhid -luser32 -lshell32 -lole32 -loleaut32 -lwbemuuid -luuid -lws2_32 -lcrypt32

TARGET = brink_touchpad.exe
SRCS = main.cpp touchpad.cpp gesture_engine.cpp config.cpp system_actions.cpp telemetry_server.cpp
OBJS = $(SRCS:.cpp=.o)

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDFLAGS_GUI)

%.o: %.cpp touchpad.hpp gesture_engine.hpp config.hpp system_actions.hpp telemetry_server.hpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	del /Q *.o *.exe 2>nul || exit 0
