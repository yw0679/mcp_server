CXX ?= g++
CXXFLAGS ?= -std=c++17 -O0 -g -Wall -Wextra

TARGET = sht30_demo

all: $(TARGET)

$(TARGET): sht30_demo.cpp
	$(CXX) $(CXXFLAGS) -o $@ $<

clean:
	rm -f $(TARGET)

.PHONY: all clean
