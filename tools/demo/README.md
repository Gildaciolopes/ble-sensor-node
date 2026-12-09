# tools/demo: `bsn-faultdemo`

Replays the reference reliable transfer of `core/tests/transfer_test.cpp` and prints every packet
put on the link: 4,096 bytes from a device endpoint to an app endpoint as 32 `LOG_CHUNK`s of
128 B, over the seeded fault-injection link of the test suite (10 ms delay, 100 ms timeout, up to
12 retries, simulated time).

```bash
make demo                                   # 30% drop each way, paced at real time
build/tools/demo/bsn-faultdemo              # same run, printed at once
build/tools/demo/bsn-faultdemo --drop 50 --seed 7
build/tools/demo/bsn-faultdemo --drop 90    # the retry budget runs out: FAILED, exit code 1
```

Each line is one packet: simulated time, direction, frame, `retry` when the device sends a chunk
again, and whether the link delivered it (`ok`) or dropped it (`DROPPED`). The summary checks
that every chunk was applied exactly once and that the received bytes equal the sent ones. With
the default seed it reports the documented result: 42 retransmissions, 26 of 74 data packets and
16 of 48 ACKs dropped, 4.840 s.

The run is deterministic, so CI compares the whole trace with `tests/reference.out` (default seed)
and `tests/no_loss.out` (`--drop 0`). After an intended change to the protocol timing, regenerate
them with `build/tools/demo/bsn-faultdemo > tools/demo/tests/reference.out` (and `--drop 0`) and
review the diff. Colours are added only when stdout is a terminal.

The GIF in the main README is recorded from `docs/media/fault-demo.tape` with
[vhs](https://github.com/charmbracelet/vhs): `make demo-gif`.
