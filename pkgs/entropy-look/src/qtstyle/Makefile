# Builds the Qt 6 style plugin. Only public Qt API, so it lives through Qt updates.
# Qt's own headers are not ours to warn about.
FLAGS := $(patsubst -I%,-isystem%,$(shell pkg-config --cflags Qt6Widgets)) -std=c++23 -O2 -fPIC -fvisibility=hidden -DQT_NO_DEBUG \
	-Wall -Wextra -Wconversion -Wshadow -Wnon-virtual-dtor -Wno-deprecated-enum-enum-conversion $(CXXFLAGS)
OUT ?= .
$(OUT)/entropy.so: entropystyle.cpp entropy.json
	/usr/lib/qt6/moc -DQT_NO_DEBUG $(shell pkg-config --cflags-only-I Qt6Widgets) $< -o $(OUT)/entropystyle.moc
	$(CXX) $(FLAGS) -I$(OUT) -shared $< -o $@ $(LDFLAGS) $(shell pkg-config --libs Qt6Widgets) -Wl,--no-undefined
