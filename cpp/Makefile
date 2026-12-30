# make test   small tests, a few seconds, no Java needed
# make check  full comparison with the Java engine on the real timetable (about 2 minutes)
ROOT := ..
OUT  := $(ROOT)/out/cpp
DATE := 2025-05-27
NATIVE := $(if $(filter arm64 aarch64,$(shell uname -m)),-mcpu=native,-march=native)
CXXFLAGS := -std=c++20 -Wall -Wextra -pthread

.PHONY: test check clean

test: $(OUT)/test_csa $(OUT)/test_threads
	$(OUT)/test_csa
	$(OUT)/test_threads

check: $(OUT)/csa
	javac -d $(OUT)/java $$(find $(ROOT)/src/ch/epfl/rechor -name '*.java' -not -path '*/gui/*') Reference.java
	cd $(ROOT) && java -Xmx4g -cp out/cpp/java Reference
	$< $(ROOT)/timetable $(DATE) reference.txt

$(OUT)/csa: csa.cpp csa.hpp
	@mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -O3 $(NATIVE) -o $@ $<

# The tests also run with the address and undefined-behaviour sanitizers.
$(OUT)/test_csa: test_csa.cpp csa.hpp
	@mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -O1 -g -fsanitize=address,undefined -o $@ $<

# And once more with the thread sanitizer, which reports data races.
$(OUT)/test_threads: test_csa.cpp csa.hpp
	@mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -O1 -g -fsanitize=thread -o $@ $<

clean:
	rm -rf $(OUT)
