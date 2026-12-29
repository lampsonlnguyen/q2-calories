SYSROOT ?= $(HOME)/.cache/q2/sysroot
Q2_CC ?= clang
Q2_LD ?= ld.lld
CFLAGS ?= -O2 -Wall -Wextra -Werror
Q2_FLAGS = --target=mipsel-linux-gnu --sysroot="$(SYSROOT)" -march=mips32r2 -mabi=32 -mfp64 -mnan=2008 -mabs=2008 \
	-fno-math-errno -fstack-protector-strong -D_FORTIFY_SOURCE=2 -ffunction-sections -fdata-sections
SHARED = src/app.c src/draw.c src/foods.c src/packs.c src/diary.c src/files.c src/look.c src/sync.c src/http.c src/json.c src/transfer.c
OBJECTS = $(patsubst src/%.c,build/q2/%.o,$(SHARED) src/platform_q2.c src/crt-q2.c)
CARD = dist/.calories
DATA = defaults/foods.fdb defaults/brands.fdb defaults/openfoodfacts.fdb
FILES = $(addprefix $(CARD)/,q2-calories q2app DATA-SOURCES.txt defaults/servers.example.ini $(DATA) defaults/foods.tsv icon.png icon-40.png pane.png LICENSE)

all: dist/q2-calories.zip

build/q2/%.o: src/%.c Makefile $(wildcard src/*.h)
	@test -r "$(SYSROOT)/lib/libc.so.6" || { echo 'No Q2 sysroot: run bash tools/sysroot.sh "$(SYSROOT)"' >&2; exit 1; }
	mkdir -p $(@D)
	$(Q2_CC) $(Q2_FLAGS) $(CFLAGS) -std=gnu11 -c $< -o $@

$(CARD)/q2-calories: $(OBJECTS)
	mkdir -p $(@D)
	$(Q2_LD) -m elf32ltsmip -e __start --dynamic-linker /lib/ld-linux-mipsn8.so.1 --image-base=0x400000 -z noexecstack \
		--gc-sections --hash-style=sysv --build-id=none -s -o $@ $^ "$(SYSROOT)/lib/libc.so.6" \
		"$(SYSROOT)/lib/libpthread.so.0" "$(SYSROOT)/lib/libcurl.so.4" "$(SYSROOT)/lib/libz.so.1" \
		--as-needed "$(SYSROOT)/lib/libm.so.6" "$(SYSROOT)/lib/libgcc_s.so.1" --no-as-needed "$(SYSROOT)/lib/ld-linux-mipsn8.so.1"

$(CARD)/%.png: assets/%.png
	mkdir -p $(@D)
	cp $< $@
$(CARD)/%: %
	mkdir -p $(@D)
	cp $< $@

dist/q2-calories.zip: $(FILES)
	cd dist && rm -f q2-calories.zip && zip -q q2-calories.zip $(patsubst dist/%,%,$(FILES))

# Downloads about 2 GB; needs openpyxl and xlrd
$(DATA) &: tools/fooddata.py
	python3 tools/fooddata.py build/fooddata defaults

build/sample/foods.fdb: tools/fooddata.py
	mkdir -p $(@D)
	python3 tools/fooddata.py --sample $(@D)

build/check: tests/check.c $(SHARED) $(wildcard src/*.h) Makefile
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -std=gnu11 -Isrc -o $@ tests/check.c $(SHARED) -lm -lcurl -lpthread -lz

# What the databases answer to typed keys, and how fast
build/query: tests/query.c src/foods.c src/packs.c src/files.c $(wildcard src/*.h)
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -std=gnu11 -Isrc -o $@ $(filter %.c,$^)

build/sync-once: tests/sync_once.c $(SHARED) $(wildcard src/*.h) Makefile
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -std=gnu11 -Isrc -o $@ tests/sync_once.c $(SHARED) -lm -lcurl -lpthread -lz

build/transfer-once: tests/transfer_once.c $(SHARED) $(wildcard src/*.h) Makefile
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -std=gnu11 -Isrc -o $@ tests/transfer_once.c $(SHARED) -lm -lcurl -lpthread -lz

check: build/check build/sync-once build/transfer-once build/sample/foods.fdb
	python3 tests/check_sync.py ./build/sync-once defaults/foods.tsv
	python3 tests/check_transfer.py ./build/transfer-once
	python3 tools/foods.py defaults/foods.tsv
	./build/check defaults/foods.tsv build/sample

# The README's pictures, drawn by the app itself
screenshots: build/check build/sample/foods.fdb
	mkdir -p build/pictures docs/screenshots
	./build/check defaults/foods.tsv build/sample build/pictures
	python3 tools/screenshots.py build/pictures docs/screenshots

clean:
	rm -rf build dist $(DATA)

.PHONY: all check clean screenshots
