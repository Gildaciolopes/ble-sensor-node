# Tasks: Command result in the ACK

**Gates**: `make build && make test && make lint`, `make test-linux`, `make firmware`,
`swift test`, `make ios-test`, `make ios-app`, `make sim-macos`; HIL on the owner's iPhone.

- [x] T001 Core + C API + tests + CLI goldens + `docs/protocol.md` (one change: spec and code move
  together).
- [x] T002 Swift BSNKit + tests; iOS outcome text + HIL expectation; sim-macos builds.
- [x] T003 Firmware build/tests, Wokwi scenario asserts the result.
- [ ] T004 READMEs, architecture note; review gate; PR; HIL run before any hardware claim.
