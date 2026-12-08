# tools/cli (planned)

`bsn-decode`: a C++ command-line tool that turns raw protocol bytes into human-readable lines.

```bash
echo "A5 01 10 0C 02 00 5E 01 xx xx" | bsn-decode
# CMD SET_THRESHOLD seq=12 value=350ppm crc=OK
```

- Input: hex text on stdin, or a binary capture file.
- Reports CRC errors, unknown types and truncated frames instead of crashing.
- Optional later: live capture from the BLE device through BlueZ (D-Bus) on Linux.
