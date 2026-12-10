BUILD_DIR ?= build
CLANG_FORMAT ?= uvx clang-format==23.1.5
# Use an installed PlatformIO, else run it through uv (pip --user is blocked by PEP 668 on macOS).
PIO ?= $(shell command -v pio 2>/dev/null || echo uvx --from platformio pio)
CPP_SOURCES := $(shell find core firmware/src firmware/lib firmware/test tools -name '*.cpp' -o -name '*.hpp' -o -name '*.h' 2>/dev/null)

.PHONY: build test lint test-linux format firmware clean decode swift-test sim-macos ios-app ios-test hil-ios hil-gif demo demo-gif

build:
	cmake -S . -B $(BUILD_DIR) -DCMAKE_BUILD_TYPE=Debug
	cmake --build $(BUILD_DIR) --parallel

test: build
	ctest --test-dir $(BUILD_DIR) --output-on-failure

lint:
	$(CLANG_FORMAT) --dry-run --Werror $(CPP_SOURCES)

swift-test:
	swift test

# Unsigned build of the macOS simulator app (needs xcodegen); the .xcodeproj is generated, not committed.
sim-macos:
	cd sim-macos && xcodegen generate && xcodebuild -project BSNSimulator.xcodeproj -scheme BSNSimulator -configuration Debug -derivedDataPath ../build/sim-macos CODE_SIGNING_ALLOWED=NO build

# Unsigned simulator build of the iPhone app (needs xcodegen); the .xcodeproj is generated, not committed.
ios-app:
	cd ios-app && xcodegen generate && xcodebuild build -project BSNMonitor.xcodeproj -scheme BSNMonitor -sdk iphonesimulator -destination 'generic/platform=iOS Simulator' -derivedDataPath ../build/ios-app CODE_SIGNING_ALLOWED=NO

# Hardware-in-the-loop UI tests on a connected iPhone against sim-macos (see ios-app/README.md).
hil-ios:
	scripts/hil-ios.sh

# Rebuild docs/media/ios-hil.gif from the screenshots of the last `make hil-ios` run.
hil-gif:
	scripts/hil-gif.sh

# BSNKit tests on an iOS simulator (package scheme, run from the repo root).
IOS_SIM ?= $(shell xcrun simctl list devices available | grep -m1 iPhone | grep -oE '[0-9A-F-]{36}')
ios-test:
	$(if $(IOS_SIM),,$(error no available iPhone simulator; install one in Xcode or pass IOS_SIM=<udid>))
	xcodebuild test -scheme BSN-Package -destination id=$(IOS_SIM)

test-linux:
	docker compose run --rm --build linux-tests

# Decode a hex capture on Linux in Docker: `make decode FILE=capture.hex` (stdin when FILE is unset).
decode:
ifdef FILE
	docker compose run --rm --build -T decode < $(FILE)
else
	docker compose run --rm --build -T decode
endif

format:
	$(CLANG_FORMAT) -i $(CPP_SOURCES)

# Watch the 4 KB transfer survive 30% packet loss each way (deterministic, fixed seed).
demo: build
	$(BUILD_DIR)/tools/demo/bsn-faultdemo --speed 1

# Re-record docs/media/fault-demo.gif (needs vhs: brew install vhs).
demo-gif: build
	vhs docs/media/fault-demo.tape

firmware:
	cd firmware && $(PIO) run -e esp32dev -e esp32dev-ble && $(PIO) test -e native

clean:
	rm -rf $(BUILD_DIR) firmware/.pio
