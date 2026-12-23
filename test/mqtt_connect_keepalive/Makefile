# Build the libraries with "make" in the top directory first.
ROOT   = ../..
CXX   ?= g++
CFLAGS = -g -O2 -Wall \
	-I$(ROOT)/lib_acl_cpp/include \
	-I$(ROOT)/lib_protocol/include \
	-I$(ROOT)/lib_acl/include
LIBS   = $(ROOT)/libacl_all.a -lz -lpthread -ldl
PROG   = mqtt_connect_keepalive

all: $(PROG)

$(PROG): main.cpp
	$(CXX) $(CFLAGS) main.cpp -o $(PROG) $(LIBS)

check: $(PROG)
	./$(PROG)

clean:
	rm -f $(PROG)

.PHONY: all check clean
