# Tests of the hardware-independent half on a PC:  make JOLT=/path/to/jolt
JOLT ?= ../../../../jolt
CORE = ../../components/core
BUILD = $(CC) -std=gnu11 -Wall -Wextra -O1 -g -fsanitize=address,undefined -I$(CORE)/include
test: test_core test_v2x test_app test_net test_up
	./test_core
	./test_v2x
	./test_app
	./test_net
	./test_up
	node sniff_test.cjs
test_core: test_core.c vectors.h $(CORE)/*.c $(CORE)/include/*.h
	$(BUILD) test_core.c $(CORE)/*.c -lm -o $@
test_v2x: test_v2x.c v2x_frames.h $(CORE)/*.c $(CORE)/include/*.h
	$(BUILD) test_v2x.c $(CORE)/*.c -lm -o $@
test_app: test_app.c idf/*.h ../../main/app_main.c ../../main/obd_round.c ../../main/trips.c $(CORE)/*.c $(CORE)/include/*.h
	$(BUILD) -Wno-clobbered -Iidf -I../../main test_app.c $(CORE)/*.c -lm -o $@
test_net: test_net.c idf/*.h ../../main/net.c ../../main/influx.c ../../main/jolt_report.c ../../main/*.h $(CORE)/*.c $(CORE)/include/*.h
	$(BUILD) -Iidf -I../../main test_net.c $(CORE)/*.c -lm -o $@
test_up: test_up.c idf/*.h idf/*/*.h ../../main/ble_tx.c ../../main/*.h $(CORE)/*.c $(CORE)/include/*.h
	$(BUILD) -Iidf -I../../main test_up.c $(CORE)/*.c -lm -o $@
vectors.h: gen_vectors.py
	python3 gen_vectors.py $(JOLT)/tools/fixtures/meb_platform_baseline.json > vectors.h
clean:
	rm -f test_core test_v2x test_app test_net test_up
