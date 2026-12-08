# State machines (draft)

Every state machine lives in `core/` as plain C++ with an injectable clock, so it is tested
with a fake time source and no hardware. Transitions not drawn here are invalid and must be
rejected (and tested).

## Sensor (device)

```mermaid
stateDiagram-v2
    [*] --> IDLE
    IDLE --> MONITORING: warm-up done
    MONITORING --> ALARM: ppm >= threshold
    ALARM --> VENTING: fan on
    VENTING --> COOLDOWN: ppm < threshold - hysteresis
    COOLDOWN --> MONITORING: cooldown elapsed
    COOLDOWN --> ALARM: ppm >= threshold
    ALARM --> ALARM: CMD_SILENCE_ALARM (buzzer off, fan unchanged)
```

Triggers and outputs (defaults in brackets):

| Transition | Trigger | Outputs after it |
|---|---|---|
| `IDLE → MONITORING` | warm-up elapsed [10 s]; readings during warm-up are ignored | buzzer off, fan off |
| `MONITORING → ALARM` | `ppm >= threshold` [300] | buzzer on, fan off |
| `ALARM → VENTING` | `CMD_FAN on=1`, or `auto_vent_ms` in `ALARM` [2 s] | buzzer on (unless silenced), fan on |
| `VENTING → COOLDOWN` | `ppm < threshold − hysteresis` [50] (strict) | buzzer off, fan on |
| `COOLDOWN → MONITORING` | `cooldown_ms` elapsed in `COOLDOWN` [30 s] and latest reading `< threshold` | buzzer off, fan off |
| `COOLDOWN → ALARM` | `ppm >= threshold` | buzzer on, fan off |
| `ALARM → ALARM` | `CMD_SILENCE_ALARM` | buzzer off; silence lasts until `COOLDOWN` |

At most one transition happens per reading: timers are checked first, then the reading (so a
reading that arrives exactly when warm-up ends is evaluated on the next one). `COOLDOWN →
MONITORING` also requires the latest reading to be below the threshold. A new threshold applies
from the next reading. Every transition appends a record to the event log. Commands whose transition is not drawn are
rejected without side effects (see `docs/protocol.md`, "Commands and device behaviour").

## BLE link (device side)

```mermaid
stateDiagram-v2
    [*] --> ADVERTISING
    ADVERTISING --> CONNECTED: central connects
    CONNECTED --> SUBSCRIBED: notify enabled on telemetry/response
    SUBSCRIBED --> CONNECTED: notify disabled
    CONNECTED --> ADVERTISING: disconnect
    SUBSCRIBED --> ADVERTISING: disconnect (abort in-flight transfer)
```

## Connection (iOS app, central)

```mermaid
stateDiagram-v2
    [*] --> IDLE
    IDLE --> SCANNING: user taps connect
    SCANNING --> CONNECTING: device found
    SCANNING --> IDLE: scan timeout
    CONNECTING --> DISCOVERING: connected
    CONNECTING --> RECONNECT_WAIT: failed
    DISCOVERING --> READY: services + characteristics found, notify on
    DISCOVERING --> RECONNECT_WAIT: discovery failed
    READY --> RECONNECT_WAIT: unexpected disconnect
    RECONNECT_WAIT --> SCANNING: backoff elapsed (1s, 2s, 4s… max 30s)
    READY --> IDLE: user disconnects
```

## Reliable transfer (sender, stop-and-wait)

```mermaid
stateDiagram-v2
    [*] --> IDLE
    IDLE --> WAIT_ACK: send frame(seq)
    WAIT_ACK --> IDLE: ACK(seq) and no more chunks
    WAIT_ACK --> WAIT_ACK: ACK(seq) and next chunk sent (seq+1)
    WAIT_ACK --> RETRY: timeout or NACK
    RETRY --> WAIT_ACK: resend same seq (retries < N)
    RETRY --> FAILED: retries == N
    WAIT_ACK --> FAILED: link lost
    FAILED --> IDLE: reported to caller
```

`RETRY` and `FAILED` are transient: the sender resends (or reports failure) in the same call.
A `NACK` for the in-flight `SEQ` is handled like a timeout. `ACK`/`NACK` for any other `SEQ` keep
the state unchanged. A reset aborts `WAIT_ACK` through `FAILED` and restarts `SEQ` at 0.

