SDK_PATH := $(shell xcrun --sdk iphoneos --show-sdk-path)
CXX := $(shell xcrun --sdk iphoneos -f clang++)

TARGET := so2_cheat.dylib
ARCH := arm64
MIN_IOS := 15.0

CXXFLAGS := -arch $(ARCH) \
            -isysroot $(SDK_PATH) \
            -miphoneos-version-min=$(MIN_IOS) \
            -std=c++17 \
            -fobjc-arc \
            -I. \
            -I./third_party/imgui \
            -I./third_party/Dobby

LDFLAGS := -arch $(ARCH) \
           -isysroot $(SDK_PATH) \
           -miphoneos-version-min=$(MIN_IOS) \
           -dynamiclib \
           -framework Foundation \
           -framework Metal \
           -framework QuartzCore \
           ./third_party/Dobby/libdobby.a

SRCS := main.mm \
        render_metal.mm \
        third_party/imgui/imgui.cpp \
        third_party/imgui/imgui_draw.cpp \
        third_party/imgui/imgui_tables.cpp \
        third_party/imgui/imgui_widgets.cpp \
        third_party/imgui/imgui_impl_metal.mm

OBJS := $(SRCS:.mm=.o)
OBJS := $(OBJS:.cpp=.o)

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(LDFLAGS) -o $@ $^

%.o: %.mm
	$(CXX) $(CXXFLAGS) -c $< -o $@

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)
