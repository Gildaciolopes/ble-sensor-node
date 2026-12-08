BUILD_DIR ?= build
CLANG_FORMAT ?= uvx clang-format==23.1.5
CPP_SOURCES := $(shell find core firmware/src tools -name '*.cpp' -o -name '*.hpp' -o -name '*.h' 2>/dev/null)

.PHONY: build test lint test-linux format firmware clean

build:
	cmake -S . -B $(BUILD_DIR) -DCMAKE_BUILD_TYPE=Debug
	cmake --build $(BUILD_DIR) --parallel

test: build
	ctest --test-dir $(BUILD_DIR) --output-on-failure

lint:
	$(CLANG_FORMAT) --dry-run --Werror $(CPP_SOURCES)

test-linux:
	docker compose run --rm --build linux-tests

format:
	$(CLANG_FORMAT) -i $(CPP_SOURCES)

firmware:
	@command -v pio >/dev/null 2>&1 || python3 -m pip install --user --quiet platformio
	cd firmware && pio run

clean:
	rm -rf $(BUILD_DIR) firmware/.pio
