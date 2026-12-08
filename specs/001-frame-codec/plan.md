# Implementation Plan: Frame Codec and Streaming Parser

**Branch**: `001-frame-codec` | **Date**: 2026-12-08 | **Spec**: [spec.md](spec.md)

**Input**: Feature specification from `/specs/001-frame-codec/spec.md`

## Summary

Add to `core/` the wire layer of the protocol: protocol constants and enums, a frame encoder and
single-frame decoder, a byte-stream parser that resynchronizes by rescanning its buffer from the
byte after a rejected `SOF`, and typed message structs with encode/decode and field validation
whose errors map one-to-one to NACK reasons. Everything is allocation-free, exception-free,
C++17, and tested with independent byte vectors plus a fixed-seed fuzz test using a portable
PRNG.

## Technical Context

**Language/Version**: C++17 (Clang/AppleClang on macOS, GCC 13 on Ubuntu 24.04)

**Primary Dependencies**: none in `core/`; GoogleTest 1.17.0 for tests (already fetched)

**Storage**: N/A

**Testing**: GoogleTest via CTest; `make test`, `make test-linux`

**Target Platform**: portable library; consumers on macOS, iOS, Linux, ESP32 (later features)

**Project Type**: library (`bsn_core`)

**Performance Goals**: parser O(1) amortized per byte for clean streams; whole feature test
suite < 5 s (SC-005)

**Constraints**: no heap allocation, no exceptions, no I/O, `-Wall -Wextra -Wpedantic
-Wconversion -Werror`; parser memory bounded by one max frame (514 bytes)

**Scale/Scope**: 9 message types, 1 parser, ~4 headers, ~4 sources, ~5 test files

## Constitution Check

*GATE: Must pass before Phase 0 research. Re-check after Phase 1 design.*

| Principle | Status |
|---|---|
| I. Honest README | Pass: checkbox "Frame encoder/decoder with a streaming parser" ticked only in the PR whose CI is green |
| II. Portable C++17 core | Pass: standard headers only (`<cstdint>`, `<cstddef>`, `<cstring>`, `<array>`); no I/O, threads, allocation or exceptions |
| III. Spec and code together | Pass: `docs/protocol.md` updated in the same change (FR-018) |
| IV. Deterministic tests first | Pass: vectors precomputed independently (contracts/test-vectors.md); fuzz uses an in-test SplitMix64 PRNG (portable, unlike `std::uniform_int_distribution`) |
| V. Thin adapters | N/A (no adapter in this feature) |
| VI. No secrets | Pass |

Post-design re-check: still passes; no violations, Complexity Tracking empty.

## Project Structure

### Documentation (this feature)

```text
specs/001-frame-codec/
├── plan.md
├── research.md
├── data-model.md
├── quickstart.md
├── contracts/
│   ├── core-api.md        # public C++ API of this feature
│   └── test-vectors.md    # independently computed byte vectors
└── tasks.md
```

### Source Code (repository root)

```text
core/
├── include/bsn/
│   ├── crc16.hpp          # existing
│   ├── protocol.hpp       # constants, MsgType, NackReason, SensorState
│   ├── frame.hpp          # FrameView, encode_frame, decode_frame
│   ├── parser.hpp         # FrameSink, FrameParser, ParserStats
│   └── messages.hpp       # typed payload structs, Message, encode/decode_message
├── src/
│   ├── crc16.cpp          # existing
│   ├── frame.cpp
│   ├── parser.cpp
│   └── messages.cpp
└── tests/
    ├── crc16_test.cpp     # existing
    ├── frame_test.cpp     # vectors, round-trip, encode/decode errors
    ├── parser_test.cpp    # chunking, resync scenarios, reset, stats
    ├── messages_test.cpp  # typed round-trip, validation reasons
    ├── fuzz_test.cpp      # fixed-seed stream fuzz
    └── test_util.hpp      # SplitMix64, hex helper, collecting sink
```

**Structure Decision**: extend the existing `core/` library; one header per concern so later
features (reliability, chunking, C API) include only what they need.

## Complexity Tracking

None.
