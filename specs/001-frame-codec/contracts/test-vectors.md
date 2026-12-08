# Contract: fixed frame byte vectors

Computed with an independent Python implementation of the layout and CRC-16/CCITT-FALSE (not
with the encoder under test). The encoder output and these bytes must match exactly, and
decoding them must give back the listed message.

| Message | SEQ | Bytes |
|---|---:|---|
| `TELEMETRY` ppm=180 state=MONITORING(1) uptime_s=3605 | 40 | `A5 01 01 28 07 00 B4 00 01 15 0E 00 00 28 B8` |
| `STATUS` fw_version=0x0100 threshold_ppm=350 fan_on=1 | 1 | `A5 01 02 01 05 00 00 01 5E 01 01 04 66` |
| `CMD_SET_THRESHOLD` threshold_ppm=350 | 12 | `A5 01 10 0C 02 00 5E 01 F9 08` |
| `CMD_FAN` on=1 | 13 | `A5 01 11 0D 01 00 01 2C FB` |
| `CMD_SILENCE_ALARM` | 14 | `A5 01 12 0E 00 00 93 56` |
| `CMD_GET_LOG` | 255 | `A5 01 13 FF 00 00 45 F4` |
| `LOG_CHUNK` total_len=10 offset=4 data=`DE AD BE EF` | 7 | `A5 01 20 07 08 00 0A 00 04 00 DE AD BE EF B3 33` |
| `ACK` acked_seq=12 | 41 | `A5 01 7E 29 01 00 0C 1B AB` |
| `NACK` nacked_seq=12 reason=BAD_CRC(1) | 41 | `A5 01 7F 29 02 00 0C 01 DC D1` |
