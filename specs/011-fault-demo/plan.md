# Plan: Fault-injection demo

- `tools/demo/main.cpp`: same setup as `core/tests/transfer_test.cpp` (`FaultyLink`, `FakeClock`,
  two `bsn::Endpoint`s, same content generator), so the default run reproduces the reference
  numbers. A `TracingTransport` wraps each link side: it forwards the write, detects a drop by
  comparing the link's `dropped` counter before and after, decodes the frame with
  `decode_frame` + `decode_message`, and marks a chunk offset already seen as `retry`.
- `--speed X` sleeps the simulated time between printed lines divided by X (recording only; not
  used by tests). Colours only when stdout is a TTY, so golden output is plain.
- CMake: `tools/demo/CMakeLists.txt`, include dir `core/tests` (header-only support, no gtest),
  golden runner `tests/run_golden.cmake`.
- Recording: vhs tape `docs/media/fault-demo.tape` → `docs/media/fault-demo.gif`, waits for the
  summary line.
- No core change: `make firmware` not needed; `make build test lint`, `make test-linux`.
