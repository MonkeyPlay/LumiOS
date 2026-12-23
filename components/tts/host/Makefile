# From components/tts:  make -C host test   make -C host samples
# Needs ../voice/voice.bin (python3 fetch_voice.py).
CFLAGS = -O2 -fwrapv -std=gnu17 -Wall -I../include -I.. -I../pico -I. \
	-Wno-unused-but-set-variable -Wno-unused-function -Wno-self-assign
SAN = -g -fsanitize=address,undefined -fno-sanitize-recover=all
SRC = ../tts.c port_host.c $(wildcard ../pico/*.c)
DEP = $(SRC) $(wildcard ../*.h ../include/*.h ../pico/*.h *.h)

build/say: say.c $(DEP)
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ say.c $(SRC)

build/test: test.c $(DEP)
	@mkdir -p build
	$(CC) $(CFLAGS) $(SAN) -o $@ test.c $(SRC)

test: build/test
	cd .. && host/build/test host/build/damaged.bin

samples: build/say
	python3 check_samples.py

.PHONY: test samples
