# Feature Specification: C API and CLI Frame Decoder

**Feature Branch**: `004-c-api-cli`

**Created**: 2026-12-08

**Status**: Draft

**Input**: User description: "F4: C API + CLI decoder (core/include/bsn/c_api.h, tools/cli/).
Stable `extern "C"` facade (no exceptions crossing the boundary) and `bsn-decode` (hex on stdin
or a file → readable lines, e.g. `CMD SET_THRESHOLD seq=12 value=350ppm crc=OK`). CLI tests with
golden files. Add to CMake, Docker Compose and CI."

## Clarifications

### Session 2026-12-08

- Q: What must the C API expose? → A: What the Swift apps need: a **device** handle (wraps
  `DeviceNode`, used by the macOS simulator) and a **client** handle (app endpoint + log
  receiver, used by the iOS app), plus stateless helpers: library version, CRC-16, and formatting
  a frame as a human-readable line. Transport and clock are callbacks with a user context.
- Q: Who allocates handles? → A: `bsn_*_create` allocates once with non-throwing `new`
  (returns `NULL` on failure) and `bsn_*_destroy` frees. This is setup, not the hot path; the
  firmware uses the C++ classes directly and never allocates.
- Q: What does the CLI print for invalid input? → A: One line per valid frame, ending in
  `crc=OK`; one line per rejected candidate: `INVALID reason=BAD_CRC|BAD_VERSION|BAD_LENGTH`; a
  final `# frames=N invalid=M discarded_bytes=K` summary on stderr. A frame with a valid CRC but
  an invalid payload prints its type, `seq` and `payload=INVALID(<reason>)`.
- Q: Input format? → A: Hex bytes separated by any whitespace, `:` or `,`; optional `0x` prefixes;
  `#` starts a comment to end of line. Any other character is a usage error (exit 2).
- Q: Exit codes? → A: 0 when the input was read (even if it held invalid frames), 1 on I/O
  errors (file not found), 2 on bad hex or bad arguments.

## User Scenarios & Testing *(mandatory)*

### User Story 1 - Decode a capture on Linux (Priority: P1)

A developer pastes a hex dump (from a UART log, a BLE sniffer or the apps' debug log) into
`bsn-decode` and reads one line per frame, with invalid frames flagged.

**Independent Test**: golden files: hex input → expected stdout, compared byte for byte.

**Acceptance Scenarios**:

1. **Given** `A5 01 10 0C 02 00 5E 01 F9 08` on stdin, **When** `bsn-decode` runs, **Then** it prints
   `CMD SET_THRESHOLD seq=12 value=350ppm crc=OK`.
2. **Given** a file with every message type, **When** run with the file path, **Then** each line
   matches the documented format.
3. **Given** garbage and a corrupted frame between valid frames, **When** decoded, **Then** valid
   frames print normally and the corrupted one prints `INVALID reason=BAD_CRC`.
4. **Given** a frame split across lines and comments, **When** decoded, **Then** it prints once.
5. **Given** non-hex text, **When** decoded, **Then** exit code 2 and an error on stderr.

---

### User Story 2 - Swift drives the device through C (Priority: P1)

The macOS simulator creates a device handle with write and clock callbacks, feeds received
bytes, sets the simulated reading, polls, changes the MTU, handles disconnects, and reads the
device state for its UI.

**Independent Test**: a C test (compiled as C) and a C++ test drive a device handle and a client
handle connected through their callbacks.

**Acceptance Scenarios**:

1. **Given** a device and a client wired through callbacks, **When** the client sends
   `SET_THRESHOLD 400`, **Then** the device state reports threshold 400 and the client gets a
   "delivered" outcome.
2. **Given** a reading above the threshold, **When** time passes, **Then** the client's telemetry
   callback reports `ALARM`.
3. **Given** the client requests the log, **When** the transfer completes, **Then** the client's
   log callback receives exactly the device's serialized log.
4. **Given** `NULL` handles or pointers, **When** any API function is called, **Then** it returns an
   error code and does not crash.

---

### User Story 3 - Swift drives the app side through C (Priority: P1)

The iOS app creates a client handle and receives telemetry, status, command outcomes and the log
through callbacks; it sends commands and requests the log.

**Independent Test**: covered by US2 tests from the client side.

### Edge Cases

- Output buffer too small for a formatted line: returns the required size, writes nothing beyond
  the buffer (snprintf-like contract).
- Client sends a command while another is in flight: `BSN_ERR_BUSY`.
- Callbacks re-entering the API from inside a callback (e.g. send next command from an outcome
  callback): allowed for send functions, documented as not allowed for `on_bytes`.
- Empty input to the CLI: prints nothing, summary with zeros, exit 0.

## Requirements *(mandatory)*

### Functional Requirements

- **FR-001**: `core/include/bsn/c_api.h` MUST be valid C99 and C++ (`extern "C"` guarded), use only
  fixed-width integer types, `bool`, `size_t`, opaque handle pointers and plain structs.
- **FR-002**: No C++ exception may cross the boundary; every function MUST be callable with
  `NULL` arguments and return a `bsn_status` code instead of crashing.
- **FR-003**: The device API MUST cover create/destroy, on_bytes, set_reading, poll,
  set_att_mtu, on_disconnect, send_status and a state snapshot (state, ppm, threshold, buzzer,
  fan, uptime, log records, rejected commands).
- **FR-004**: The client API MUST cover create/destroy, on_bytes, poll, reset, send set-threshold
  / fan / silence, request log, and callbacks for telemetry, status, command outcome and log
  result (with the bytes).
- **FR-005**: Helpers MUST include `bsn_version`, `bsn_crc16` and `bsn_format_frame` (one frame →
  the CLI's line format, snprintf-like).
- **FR-006**: The line format MUST be implemented once in the core (no I/O) and shared by the CLI
  and the C API.
- **FR-007**: `bsn-decode` MUST read hex from stdin or a file argument, follow the input format,
  output and exit codes in Clarifications, and print `--help`.
- **FR-008**: The parser MUST report rejected candidates to its sink (reason only) so the CLI can
  print `INVALID` lines; existing sinks keep working unchanged.
- **FR-009**: CLI tests MUST use golden files (input `.hex` + expected `.out`) run by CTest; the
  Docker Compose Linux run and CI MUST build and run them; Compose MUST offer a service to run
  `bsn-decode` on a file.
- **FR-010**: `docs/protocol.md` ("Human-readable form") MUST list the exact line for every type,
  and `tools/cli/README.md` MUST document usage.

### Key Entities

- **Device handle**, **client handle**, **callbacks struct** (`write`, `now_ms`, event callbacks,
  `ctx`), **status codes**, **line formatter**.

## Success Criteria *(mandatory)*

- **SC-001**: Every message type has a golden line; all golden tests pass on macOS and Linux.
- **SC-002**: A test compiled as plain C includes `c_api.h` and runs a device ↔ client exchange.
- **SC-003**: Every C API function is exercised with `NULL` arguments without crashing.
- **SC-004**: `docker compose run --rm decode < file.hex` prints the decoded lines.

## Assumptions

- The C API is versioned by `bsn_version()`; ABI stability is best effort in v0.x.
- Live BLE capture on Linux (BlueZ) stays out of scope (decision D7).
