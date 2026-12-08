# Tasks: Frame Codec and Streaming Parser

**Input**: `specs/001-frame-codec/` (spec, plan, research, data-model, contracts)

**Tests**: required (constitution IV, test-first). Each test task is written before the matching
implementation and must fail first.

**Gate for every task**: `make build && make test && make lint` (warnings are errors).

## Phase 1: Setup

- [ ] T001 Add `src/frame.cpp`, `src/parser.cpp`, `src/messages.cpp` to `bsn_core` and
  `tests/frame_test.cpp`, `tests/parser_test.cpp`, `tests/messages_test.cpp`,
  `tests/fuzz_test.cpp` to `bsn_core_tests` in `core/CMakeLists.txt`
- [ ] T002 Create `core/tests/test_util.hpp`: SplitMix64 PRNG, `hex()` parser for vector strings
  (`"A5 01 ..."` → `std::vector<uint8_t>`), `CollectingSink` storing copies of delivered frames

## Phase 2: Foundational

- [ ] T003 Create `core/include/bsn/protocol.hpp` (constants, `MsgType`, `NackReason`,
  `SensorState`, `is_known_type`) per contracts/core-api.md

## Phase 3: User Story 1 — encode/decode a single frame (P1) MVP

- [ ] T004 [US1] Write `core/tests/frame_test.cpp`: raw-payload vectors from
  contracts/test-vectors.md, empty payload, `SEQ=255`, max payload 506 ok / 507
  `PayloadTooLarge`, `BufferTooSmall` writes nothing (canary bytes), decode errors `Incomplete`,
  `BadSof`, `BadVersion`, `BadLength`, `BadCrc` (incl. corrupted CRC bytes), `TrailingBytes`
- [ ] T005 [US1] Implement `core/include/bsn/frame.hpp` + `core/src/frame.cpp`

## Phase 4: User Story 2 — streaming parser with resync (P1)

- [ ] T006 [P] [US2] Write `core/tests/parser_test.cpp`: every vector fed whole and 1 byte at a
  time and in every 2-way split; back-to-back frames; garbage with stray `0xA5` before a frame;
  corrupted frame then valid frame; truncated frame (large `LEN`) then valid frames all
  delivered; bad version / `LEN > 506` rejected at header time (assert `pending()` drops);
  corrupted `SOF` loses only that frame; stream of only `0xA5` never stalls (`pending() <=
  kMaxFrameSize`); partial frame stays pending; `reset()` drops partial frame; stats per reason
- [ ] T007 [US2] Implement `core/include/bsn/parser.hpp` + `core/src/parser.cpp` (research R1–R3)

## Phase 5: User Story 3 — typed payloads (P2)

- [ ] T008 [P] [US3] Write `core/tests/messages_test.cpp`: each vector via `encode_message`
  equals bytes and `decode_message` round-trips; unknown type → `UnknownType` (seq still
  readable); wrong length per type → `BadLength`; `state=5`, `on=2`, `fan_on=2`, NACK reason 0
  and 6, `LOG_CHUNK` overflow → `InvalidValue`; empty `LOG_CHUNK` with `total_len=0` ok;
  `encode_message` rejects invalid values; `to_nack_reason` mapping
- [ ] T009 [US3] Implement `core/include/bsn/messages.hpp` + `core/src/messages.cpp`

## Phase 6: Polish and cross-cutting

- [ ] T010 Write `core/tests/fuzz_test.cpp` (research R6): fixed seed, ≥ 10,000 frames of
  random types/payloads, ≥ 20% damaged, random piece sizes 1..64; assert delivered == intact
  frames in order, zero damaged delivered; second run with the same seed gives identical stats
- [ ] T011 Update `docs/protocol.md`: max payload 506, sensor state codes, payload validation
  rules, parser resync rule, 16-bit CRC limit (FR-018)
- [ ] T012 Tick README roadmap item "Frame encoder/decoder with a streaming parser" (only after
  CI is green on the PR)
- [ ] T013 Run gates: `make build && make test && make lint && make test-linux && make firmware`

## Dependencies

T001–T003 → T004–T005 → {T006–T007, T008–T009} (parallel, disjoint files) → T010 → T011 →
T013 → T012.
