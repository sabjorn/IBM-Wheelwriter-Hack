# Host-side tests for the hardware-independent parts of the Wheelwriter code:
# the bus framing (ww_codec) and the command/keystroke layer (ww_protocol).
#
#   make check
#
# The capture tests read the oscilloscope CSVs in software/python_scripts,
# decode them with the same code the ESP32 runs, and check that the keystrokes
# come back out.

SKETCH   := ../esp32_teletype
CAPTURES := ../../python_scripts/siglent_scope
CXXFLAGS := -std=c++17 -Wall -Wextra -O1 -Istubs

SRCS := test_ww.cpp stubs/ww_bus_stub.cpp $(SKETCH)/ww_codec.cpp $(SKETCH)/ww_protocol.cpp

test_ww: $(SRCS) $(SKETCH)/ww_codec.h $(SKETCH)/ww_protocol.h
	$(CXX) $(CXXFLAGS) $(SRCS) -o $@

check: test_ww
	./test_ww $(CAPTURES)

clean:
	rm -f test_ww

.PHONY: check clean
