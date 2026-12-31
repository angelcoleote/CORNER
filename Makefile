CXX = g++
CXXFLAGS = -std=c++17 -O2 -Wall -Wextra -Wpedantic
LDFLAGS_CONSOLE = -lhid -luser32
LDFLAGS_GUI = -mwindows -lhid -luser32 -lole32 -lwbemuuid -loleaut32

TARGET = touchpad_diag.exe
SRCS = main.cpp touchpad.cpp gesture_engine.cpp
OBJS = $(SRCS:.cpp=.o)

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDFLAGS_CONSOLE)

%.o: %.cpp touchpad.hpp gesture_engine.hpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	del /Q *.o *.exe 2>nul || exit 0
