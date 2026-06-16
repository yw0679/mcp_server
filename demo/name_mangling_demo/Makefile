CXX ?= g++
CC ?= gcc
CXXFLAGS ?= -std=c++17 -O0 -g -fPIC
CFLAGS ?= -O0 -g -fPIC

all: c_symbol_demo.o cpp_symbol_demo.o libc_symbol_demo.so libcpp_symbol_demo.so

c_symbol_demo.o: c_symbol_demo.c
	$(CC) $(CFLAGS) -c $< -o $@

cpp_symbol_demo.o: cpp_symbol_demo.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

libc_symbol_demo.so: c_symbol_demo.c
	$(CC) $(CFLAGS) -shared $< -o $@

libcpp_symbol_demo.so: cpp_symbol_demo.cpp
	$(CXX) $(CXXFLAGS) -shared $< -o $@

clean:
	rm -f c_symbol_demo.o cpp_symbol_demo.o libc_symbol_demo.so libcpp_symbol_demo.so
