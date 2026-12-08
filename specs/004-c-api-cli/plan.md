# Implementation Plan: C API and CLI Frame Decoder

**Branch**: `004-c-api-cli` | **Date**: 2026-12-08 | **Spec**: [spec.md](spec.md)

## Summary

Add a pure line formatter to the core (shared by CLI and C API), a parser rejection hook, the
`bsn-decode` CLI with golden-file tests run by CTest (macOS, Linux Docker, CI), and a C99 facade
(`c_api.h`) exposing a device handle (wraps `DeviceNode`) and a client handle (app endpoint + log
receiver) through callbacks, for the Swift apps in F5/F6.

## Technical Context

C++17 core + C99 header; CMake adds `LANGUAGES C CXX`; CLI is the only component with I/O
(`<iostream>`/`<fstream>`), living in `tools/cli/`, outside `core/`.

## Constitution Check

| Principle | Status |
|---|---|
| I. Honest README | Pass: "Linux CLI decoder" ticked after green CI; C API is not a roadmap item by itself |
| II. Portable core | Pass: formatter has no I/O; handles allocate only in `create` (documented, not the hot path); exceptions cannot occur (no throwing code, `new (std::nothrow)`) |
| III. Spec and code together | Pass: `docs/protocol.md` line formats updated |
| IV. Deterministic tests | Pass: golden files |
| V. Thin adapters | Pass: this feature *is* the boundary Swift will use |
| VI. No secrets | Pass |

## Design decisions

- **D1** Formatter writes into a caller buffer with snprintf-like return; implemented with a tiny
  internal appender (no `<cstdio>`).
- **D2** CTest golden runner: `cmake -P tools/cli/tests/run_golden.cmake` with `-DEXE -DIN -DOUT
  -DEXPECT_EXIT`, comparing stdout exactly.
- **D3** `bsn_format_frame` is added after both units merge (depends on `format.hpp`).

## Structure

```text
core/include/bsn/{format.hpp, c_api.h}   core/src/{format.cpp, c_api.cpp}
core/tests/{format_test.cpp, c_api_test.cpp, c_api_c_test.c}
tools/cli/{CMakeLists.txt, main.cpp, README.md, tests/*.hex, tests/*.out, tests/run_golden.cmake}
```
