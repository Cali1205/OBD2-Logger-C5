# Tests of the hardware-independent half on a PC:  make JOLT=/path/to/jolt
JOLT ?= ../../../../jolt
CORE = ../../components/core
test: vectors.h
	$(CC) -std=c11 -Wall -Wextra -O1 -g -fsanitize=address,undefined -I$(CORE)/include test_core.c $(CORE)/core.c $(CORE)/store.c $(CORE)/profile_meb.c $(CORE)/geoid.c -lm -o test_core
	./test_core
vectors.h: gen_vectors.py
	python3 gen_vectors.py $(JOLT)/tools/fixtures/meb_platform_baseline.json > vectors.h
clean:
	rm -f test_core
