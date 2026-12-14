CC = gcc
CFLAGS = -std=c11 -O2 -Wall -Wextra -Wpedantic
CPPFLAGS = -D_POSIX_C_SOURCE=200809L -Iinclude
PROGRAMS = build/server build/participant build/observer

all: $(PROGRAMS)

build/server: build/server.o build/game.o build/common.o
build/participant: build/participant.o build/client.o build/common.o
build/observer: build/observer.o build/client.o build/common.o

$(PROGRAMS):
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -o $@

build/server.o build/game.o: include/game.h

build/%.o: src/%.c include/common.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

build:
	mkdir -p $@

run: all
	bash run.sh

test: all
	bash tests/integration.sh

verify: all
	python3 tests/verify.py

network: all
	bash tests/network.sh

sanitize:
	$(MAKE) clean
	ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 $(MAKE) \
		CFLAGS="$(CFLAGS) -O1 -g -Werror -fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie" \
		LDFLAGS="-fsanitize=address,undefined -no-pie" test verify
	$(MAKE) clean

clean:
	rm -f $(PROGRAMS) build/*.o
	if [ -d build ]; then rmdir --ignore-fail-on-non-empty build; fi

.PHONY: all run clean test verify network sanitize
