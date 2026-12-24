# Tests of the hardware-independent half on a PC:  make JOLT=/path/to/jolt
JOLT ?= ../../../../jolt
CORE = ../../components/core
BUILD = $(CC) -std=c11 -Wall -Wextra -O1 -g -fsanitize=address,undefined -I$(CORE)/include
test: test_core test_v2x
	./test_core
	./test_v2x
	node sniff_test.cjs
test_core: test_core.c vectors.h $(CORE)/*.c $(CORE)/include/*.h
	$(BUILD) test_core.c $(CORE)/*.c -lm -o $@
test_v2x: test_v2x.c v2x_frames.h $(CORE)/*.c $(CORE)/include/*.h
	$(BUILD) test_v2x.c $(CORE)/*.c -lm -o $@
vectors.h: gen_vectors.py
	python3 gen_vectors.py $(JOLT)/tools/fixtures/meb_platform_baseline.json > vectors.h
clean:
	rm -f test_core test_v2x
