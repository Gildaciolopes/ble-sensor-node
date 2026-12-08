# Tasks: C API and CLI Frame Decoder

**Gate**: `make build && make test && make lint`; before the PR `make test-linux`, `make firmware`.

## Phase 1: User Story 1 — line format + CLI (P1)

- [ ] T001 [P] [US1] Parser rejection hook (`FrameSink::on_reject`, `RejectReason`) + tests in
  `core/tests/parser_test.cpp`
- [ ] T002 [P] [US1] `core/tests/format_test.cpp` then `core/include/bsn/format.hpp` +
  `core/src/format.cpp`: every row of the line-format table, buffer-too-small contract, no I/O
  headers (manual integer/hex formatting)
- [ ] T003 [US1] `tools/cli/main.cpp` (`bsn-decode`), `tools/cli/CMakeLists.txt`, golden tests in
  `tools/cli/tests/*.hex` + `*.out` run by a CTest CMake script (stdout compare, exit codes),
  `tools/cli/README.md`; root `CMakeLists.txt` adds `tools/cli`
- [ ] T004 [US1] `docker-compose.yml`: `decode` service (`bsn-decode` reading stdin); Makefile
  `decode` target; `docs/protocol.md` "Human-readable form" with every line

## Phase 2: User Stories 2–3 — C API (P1)

- [ ] T005 [P] [US2] `core/include/bsn/c_api.h` + `core/src/c_api.cpp` per contract;
  `core/tests/c_api_test.cpp` (device ↔ client over callbacks: threshold, alarm telemetry, log
  transfer bytes equal, NULL arguments for every function, busy); `core/tests/c_api_c_test.c`
  compiled as C (`project(... LANGUAGES C CXX)`), registered as its own CTest executable

## Phase 3: Polish

- [ ] T006 README: tick "Linux CLI decoder"; add C API note to architecture docs; CI already runs
  CTest (verify the CLI goldens run in CI and in `make test-linux`)
