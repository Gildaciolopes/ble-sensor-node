# Plan: Command result in the ACK

## Core
- `protocol.hpp`: `enum class AckResult : uint8_t { Ok, RejectedState, RejectedValue, Busy }`.
- `messages.hpp/.cpp`: `Ack{acked_seq, result}`, size 2, result > 3 → InvalidValue;
  `make_ack(seq, AckResult = Ok)`.
- `format.cpp`: `ACK seq=.. acked=.. result=NAME crc=OK`; `ack_result_name()`.
- `reliable.*`: `on_ack(seq, result)`; `last_result()` set before `finish(Delivered)`.
- `endpoint.*`: `MessageHandler::on_message` → `AckResult`; receive_reliable: decode → duplicate?
  re-ACK with `last_result_` : set last seq, call handler, store result, ACK. Reset clears it.
- `sensor.*`: `CommandResult { Accepted, RejectedState, RejectedValue }`.
- `device.cpp`: maps results; GET_LOG start failure → Busy.
- `c_api.*`: callback gains `uint8_t result`; `BSN_RESULT_*`; `bsn_ack_result_name`; `0.7.0`.
- Tests: messages (round trip, bad length 1/3, bad result), format, reliable (result exposed),
  endpoint (result in ACK, duplicate re-ACK same result, reset clears), sensor (codes), device
  (each command → code over a perfect link, lost ACK → same code, not re-applied), c_api (callback
  result for applied/rejected/busy), c_api_c_test, fault-link test with mixed results.
- CLI goldens with ACK frames regenerated (new CRC).

## Clients
- Swift `SensorClient`: callback `(seq, delivered, result)`; `CommandResult` enum;
  `CommandOutcome.result`, `description`. Controller sets it. Tests: applied, rejected state
  (fan in MONITORING via the real DeviceSimulator), rejected value.
- iOS `ContentView`: outcome text; HIL test expects "applied".
- sim-macos: compiles (device side has no client callback); its log shows the decoded ACK.
- Firmware: no code change beyond the core; Wokwi scenario waits for `result=OK`.

## Docs
- `docs/protocol.md`, `tools/cli/README.md`, `sim-macos/README.md` hex examples with ACKs,
  `ios-app/README.md` manual table wording, `docs/architecture.md` note.
