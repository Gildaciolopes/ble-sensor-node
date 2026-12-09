# Tasks: Fault-injection demo

**Gates**: `make build && make test && make lint`, `make test-linux`.

- [x] T001 `tools/demo/main.cpp`, `tools/demo/CMakeLists.txt`, `tools/demo/tests/` (golden
  `reference.out`, `no_loss.out`, runner), root `CMakeLists.txt` `add_subdirectory(tools/demo)`.
- [x] T002 `docs/media/fault-demo.tape` + `fault-demo.gif`, Makefile `demo` / `demo-gif`.
- [x] T003 README (recording with caption, build line, layout), `tools/demo/README.md`,
  `docs/protocol.md` note; review gate; PR.
