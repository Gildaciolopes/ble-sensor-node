# tools/cli: `bsn-decode`

Turns hex text (a UART log, a BLE sniffer export, the apps' debug log) into one readable line per
protocol frame. The line format lives in the core (`core/include/bsn/format.hpp`) and is listed in
[`docs/protocol.md`](../../docs/protocol.md) ("Human-readable form").

```bash
make build
echo "A5 01 10 0C 02 00 5E 01 F9 08" | build/tools/cli/bsn-decode
# CMD SET_THRESHOLD seq=12 value=350ppm crc=OK
# (stderr) # frames=1 invalid=0 discarded_bytes=0

build/tools/cli/bsn-decode tools/cli/tests/all_types.hex
```

On Linux in Docker (no local toolchain needed; build output goes to stderr):

```bash
docker compose run --rm -T decode < tools/cli/tests/all_types.hex
make decode FILE=tools/cli/tests/all_types.hex      # same thing
```

## Input

Hex bytes separated by any whitespace, `:` or `,`; optional `0x` prefixes; `#` starts a comment
that runs to the end of the line. A token may hold several bytes (`A501 7E29`) but must have an
even number of hex digits. A frame may be split across lines. Any other character is a usage
error. Read from `FILE`, or from stdin when `FILE` is omitted or `-`.

## Output

- stdout: one line per valid frame, `INVALID reason=BAD_CRC|BAD_VERSION|BAD_LENGTH` for each
  rejected candidate, in stream order. Bad hex input prints nothing on stdout.
- stderr: the summary `# frames=N invalid=M discarded_bytes=K` (`invalid` counts rejected
  candidates; `discarded_bytes` counts bytes skipped while resynchronizing).

```text
$ bsn-decode tools/cli/tests/garbage_and_corruption.hex
TELEMETRY seq=40 ppm=180 state=MONITORING uptime=3605s crc=OK
INVALID reason=BAD_CRC
INVALID reason=BAD_VERSION
INVALID reason=BAD_LENGTH
CMD SET_THRESHOLD seq=12 value=350ppm crc=OK
# frames=2 invalid=3 discarded_bytes=28
```

A frame with a valid CRC but an invalid payload prints its type, `seq` and
`payload=INVALID(BAD_LENGTH|INVALID_VALUE)`; an unknown `TYPE` prints
`UNKNOWN type=0x55 seq=3 len=2 crc=OK`. A truncated frame at the end of the input produces no
line (the parser is still waiting for its bytes); stderr then adds
`# incomplete frame at end of input (N bytes)`.

## Exit codes

| Code | Meaning |
|---|---|
| 0 | input was read, even if it held invalid frames (also `--help`) |
| 1 | I/O error: the file does not exist, is a directory, or cannot be read |
| 2 | bad hex or bad arguments |

## Tests

`tools/cli/tests/*.hex` are inputs and `*.out` the expected stdout; `*.err` (stderr summary) and
`*.exit` (exit code, default 0) are optional. `run_golden.cmake` runs each case through CTest, both
with the file as an argument and on stdin, on macOS, in `make test-linux` and in CI.

Live BLE capture on Linux (BlueZ) is out of scope.
