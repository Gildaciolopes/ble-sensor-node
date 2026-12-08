# Quickstart: Frame Codec and Streaming Parser

```bash
make build && make test && make lint   # macOS / Clang
make test-linux                        # Ubuntu 24.04 / GCC in Docker Compose (colima start)
ctest --test-dir build -R 'Frame|Parser|Messages|Fuzz' --output-on-failure
```

Usage sketch:

```cpp
#include "bsn/messages.hpp"
#include "bsn/parser.hpp"

bsn::Message m{};
m.type = bsn::MsgType::CmdSetThreshold;
m.set_threshold.threshold_ppm = 350;
std::array<std::uint8_t, bsn::kMaxFrameSize> buf{};
auto r = bsn::encode_message(m, /*seq=*/12, buf.data(), buf.size());
// r.status == EncodeStatus::Ok, r.size == 10: A5 01 10 0C 02 00 5E 01 F9 08

struct Printer : bsn::FrameSink {
  void on_frame(const bsn::FrameView& f) override {
    bsn::Message msg{};
    if (bsn::decode_message(f, msg) != bsn::PayloadError::Ok) { /* NACK */ }
  }
} sink;
bsn::FrameParser parser;
parser.feed(buf.data(), r.size, sink);
```
