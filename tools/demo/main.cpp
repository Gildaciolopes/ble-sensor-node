// bsn-faultdemo: watch the reliable transfer survive a lossy link.
//
// Runs the reference transfer of core/tests/transfer_test.cpp (4,096 bytes as 32 LOG_CHUNKs over
// the seeded fault-injection link, simulated time) and prints every packet put on the link: which
// side sent it, what it is, whether it is a retransmission, and whether the link dropped it.
// With the default seed the summary matches the documented result (42 retransmissions).
// Output is deterministic; colours are added only when stdout is a terminal.

#include <unistd.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "bsn/endpoint.hpp"
#include "bsn/frame.hpp"
#include "bsn/messages.hpp"
#include "bsn/reliable.hpp"
#include "support/fault_link.hpp"
#include "test_util.hpp"

namespace {

constexpr int kExitOk = 0;
constexpr int kExitFailed = 1;
constexpr int kExitUsage = 2;

constexpr std::uint64_t kDefaultSeed = 0x0002'4B00'0030ULL;  // transfer_test.cpp reference seed
constexpr std::size_t kTotal = 4096;
constexpr std::size_t kChunk = 128;
constexpr std::uint32_t kDelayMs = 10;
constexpr std::uint32_t kTimeoutMs = 100;
constexpr std::uint8_t kMaxRetries = 12;
constexpr std::uint32_t kPpm = 1'000'000;

constexpr const char* kUsage =
    "Usage: bsn-faultdemo [--drop PCT] [--seed N] [--speed X]\n"
    "       bsn-faultdemo --help\n"
    "\n"
    "Sends 4096 bytes as 32 LOG_CHUNKs of 128 B from a device endpoint to an app endpoint over\n"
    "the seeded fault-injection link (simulated time, 10 ms delay, 100 ms timeout, up to 12\n"
    "retries) and prints every packet put on the link.\n"
    "\n"
    "  --drop PCT   packets dropped in each direction, 0..90 (default 30)\n"
    "  --seed N     link seed, decimal or 0x hex (default 0x24b000030, the documented run)\n"
    "  --speed X    replay at X times real time (default 0: no waiting)\n"
    "\n"
    "Exit codes: 0 every chunk delivered once and the data is identical, 1 transfer failed,\n"
    "2 bad arguments.\n";

struct Style {
  const char* dim = "";
  const char* red = "";
  const char* yellow = "";
  const char* green = "";
  const char* bold = "";
  const char* reset = "";
};

Style make_style(bool color) {
  if (!color) {
    return {};
  }
  return Style{"\x1b[2m", "\x1b[31m", "\x1b[33m", "\x1b[32m", "\x1b[1m", "\x1b[0m"};
}

struct Options {
  std::uint32_t drop_pct = 30;
  std::uint64_t seed = kDefaultSeed;
  double speed = 0.0;
};

bool parse_uint(const char* s, std::uint64_t& out) {
  if (s == nullptr || *s == '\0' || *s == '-') {
    return false;
  }
  char* end = nullptr;
  const unsigned long long v = std::strtoull(s, &end, 0);
  if (end == nullptr || *end != '\0') {
    return false;
  }
  out = v;
  return true;
}

bool parse_args(int argc, char** argv, Options& opt, std::string& error) {
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    const char* value = (i + 1 < argc) ? argv[i + 1] : nullptr;
    if (arg == "--drop") {
      std::uint64_t v = 0;
      if (!parse_uint(value, v) || v > 90) {
        error = "--drop needs a whole percentage from 0 to 90";
        return false;
      }
      opt.drop_pct = static_cast<std::uint32_t>(v);
      ++i;
    } else if (arg == "--seed") {
      if (!parse_uint(value, opt.seed)) {
        error = "--seed needs a non-negative integer";
        return false;
      }
      ++i;
    } else if (arg == "--speed") {
      char* end = nullptr;
      const double v = value != nullptr ? std::strtod(value, &end) : -1.0;
      if (value == nullptr || end == nullptr || *end != '\0' || !(v >= 0.0)) {
        error = "--speed needs a number >= 0";
        return false;
      }
      opt.speed = v;
      ++i;
    } else {
      error = "unknown argument: " + arg;
      return false;
    }
  }
  return true;
}

/// Wraps one side of the link: prints each packet and whether the link dropped it.
class TracingTransport final : public bsn::Transport {
 public:
  TracingTransport(bsn::Transport& inner, const bsn_test::LinkStats& stats, const bsn::Clock& clock,
                   const char* direction, const Style& style, double speed)
      : inner_(inner), stats_(stats), clock_(clock), direction_(direction), style_(style), speed_(speed) {}

  bool write(const std::uint8_t* data, std::size_t len) noexcept override {
    const std::uint32_t dropped_before = stats_.dropped;
    const bool ok = inner_.write(data, len);
    const bool dropped = stats_.dropped != dropped_before;
    print(data, len, dropped);
    return ok;
  }

 private:
  void print(const std::uint8_t* data, std::size_t len, bool dropped) {
    pace();
    char what[64] = "?";
    bool retry = false;
    bsn::FrameView frame{};
    bsn::Message msg{};
    if (bsn::decode_frame(data, len, frame) == bsn::DecodeStatus::Ok &&
        bsn::decode_message(frame, msg) == bsn::PayloadError::Ok) {
      switch (msg.type) {
        case bsn::MsgType::LogChunk: {
          const unsigned offset = msg.log_chunk.offset;
          std::snprintf(what, sizeof what, "LOG_CHUNK seq=%-3u offset=%-4u", static_cast<unsigned>(frame.seq),
                        offset);
          retry = seen_offset(offset);
          break;
        }
        case bsn::MsgType::Ack:
          std::snprintf(what, sizeof what, "ACK       seq=%-3u", static_cast<unsigned>(msg.ack.acked_seq));
          break;
        case bsn::MsgType::Nack:
          std::snprintf(what, sizeof what, "NACK      seq=%-3u", static_cast<unsigned>(msg.nack.nacked_seq));
          break;
        default:
          std::snprintf(what, sizeof what, "type=0x%02X seq=%u", static_cast<unsigned>(frame.type),
                        static_cast<unsigned>(frame.seq));
          break;
      }
    }
    const std::uint32_t t = clock_.now_ms();
    std::printf("%s%3u.%03us%s  %-13s  %-31s ", style_.dim, static_cast<unsigned>(t / 1000),
                static_cast<unsigned>(t % 1000), style_.reset, direction_, what);
    if (retry) {
      std::printf("%sretry%s ", style_.yellow, style_.reset);
    } else {
      std::printf("      ");
    }
    if (dropped) {
      std::printf("%sDROPPED%s\n", style_.red, style_.reset);
    } else {
      std::printf("%sok%s\n", style_.green, style_.reset);
    }
    std::fflush(stdout);
  }

  bool seen_offset(unsigned offset) {
    for (unsigned o : offsets_) {
      if (o == offset) {
        return true;
      }
    }
    offsets_.push_back(offset);
    return false;
  }

  void pace() {
    const std::uint32_t now = clock_.now_ms();
    if (speed_ > 0.0 && now > last_ms_) {
      const double ms = static_cast<double>(now - last_ms_) / speed_;
      std::this_thread::sleep_for(std::chrono::microseconds(static_cast<long long>(ms * 1000.0)));
    }
    last_ms_ = now;
  }

  bsn::Transport& inner_;
  const bsn_test::LinkStats& stats_;
  const bsn::Clock& clock_;
  const char* direction_;
  const Style& style_;
  double speed_;
  std::uint32_t last_ms_ = 0;
  std::vector<unsigned> offsets_;
};

struct Outcomes final : bsn::SenderListener {
  void on_outcome(std::uint8_t /*seq*/, bsn::TransferOutcome outcome) override {
    if (outcome == bsn::TransferOutcome::Delivered) {
      ++delivered;
    } else {
      ++failed;
    }
  }
  std::uint32_t delivered = 0;
  std::uint32_t failed = 0;
};

struct Reassembler final : bsn::MessageHandler {
  Reassembler() : bytes(kTotal, 0), applied(kTotal / kChunk, 0) {}
  bsn::AckResult on_message(std::uint8_t /*seq*/, const bsn::Message& msg) override {
    if (msg.type != bsn::MsgType::LogChunk) {
      return bsn::AckResult::Ok;
    }
    const bsn::LogChunk& c = msg.log_chunk;
    for (std::size_t i = 0; i < c.data_len && c.offset + i < kTotal; ++i) {
      bytes[c.offset + i] = c.data[i];
    }
    if (c.offset / kChunk < applied.size()) {
      ++applied[c.offset / kChunk];
    }
    return bsn::AckResult::Ok;
  }
  std::vector<std::uint8_t> bytes;
  std::vector<std::uint32_t> applied;
};

struct Ignore final : bsn::MessageHandler {
  bsn::AckResult on_message(std::uint8_t /*seq*/, const bsn::Message& /*msg*/) override {
    return bsn::AckResult::Ok;
  }
};

}  // namespace

int main(int argc, char** argv) {
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
      std::fputs(kUsage, stdout);
      return kExitOk;
    }
  }
  Options opt;
  std::string error;
  if (!parse_args(argc, argv, opt, error)) {
    std::fprintf(stderr, "bsn-faultdemo: %s\n\n%s", error.c_str(), kUsage);
    return kExitUsage;
  }
  const Style style = make_style(isatty(STDOUT_FILENO) == 1);

  bsn_test::FaultConfig lossy;
  lossy.drop_ppm = opt.drop_pct * (kPpm / 100);
  lossy.delay_ms = kDelayMs;
  bsn::ReliableConfig cfg;
  cfg.timeout_ms = kTimeoutMs;
  cfg.max_retries = kMaxRetries;

  bsn_test::FakeClock clock;
  bsn_test::FaultyLink link(opt.seed, clock, lossy, lossy);
  TracingTransport device_tx(link.side_a(), link.stats_a_to_b(), clock, "device -> app", style, opt.speed);
  TracingTransport app_tx(link.side_b(), link.stats_b_to_a(), clock, "app -> device", style, opt.speed);
  Outcomes device_outcomes;
  Outcomes app_outcomes;
  Ignore device_handler;
  Reassembler app_handler;
  bsn::Endpoint device(device_tx, clock, device_handler, device_outcomes, cfg);
  bsn::Endpoint app(app_tx, clock, app_handler, app_outcomes, cfg);

  // Same content generator as transfer_test.cpp.
  std::vector<std::uint8_t> data(kTotal);
  bsn_test::SplitMix64 content(opt.seed ^ 0xC0FFEEULL);
  for (auto& b : data) {
    b = static_cast<std::uint8_t>(content.below(256));
  }

  std::printf("%sbsn-faultdemo%s: %zu bytes as %zu LOG_CHUNKs of %zu B, device -> app\n", style.bold,
              style.reset, kTotal, kTotal / kChunk, kChunk);
  std::printf("link: %u%% dropped each way, %u ms delay; sender: %u ms timeout, %u retries; seed 0x%llx\n\n",
              static_cast<unsigned>(opt.drop_pct), static_cast<unsigned>(kDelayMs),
              static_cast<unsigned>(kTimeoutMs), static_cast<unsigned>(kMaxRetries),
              static_cast<unsigned long long>(opt.seed));

  const std::size_t chunks = kTotal / kChunk;
  std::size_t next = 0;
  constexpr std::uint32_t kLimitMs = 10 * 60 * 1000;
  while (clock.now_ms() < kLimitMs) {
    if (device.sender().state() == bsn::SenderState::Idle) {
      if (device_outcomes.failed > 0 || next == chunks) {
        break;
      }
      const auto offset = static_cast<std::uint16_t>(next * kChunk);
      const bsn::Message m = bsn::make_log_chunk(static_cast<std::uint16_t>(kTotal), offset,
                                                 data.data() + offset, static_cast<std::uint16_t>(kChunk));
      if (device.send_reliable(m) != bsn::SendResult::Ok) {
        break;
      }
      ++next;
    }
    clock.advance(1);
    link.deliver([&](const std::uint8_t* p, std::size_t n) { device.on_bytes(p, n); },
                 [&](const std::uint8_t* p, std::size_t n) { app.on_bytes(p, n); });
    device.poll();
    app.poll();
  }

  bool applied_once = true;
  for (std::uint32_t a : app_handler.applied) {
    applied_once = applied_once && a == 1;
  }
  const bool identical = app_handler.bytes == data;
  const bool completed = device_outcomes.failed == 0 && device_outcomes.delivered == chunks;
  const bool ok = completed && applied_once && identical;

  const bsn::SenderStats& s = device.sender().stats();
  const bsn_test::LinkStats& ab = link.stats_a_to_b();
  const bsn_test::LinkStats& ba = link.stats_b_to_a();
  const std::uint32_t t = clock.now_ms();
  std::printf("\n%s%s%s: %u/%zu chunks delivered, %s, data %s\n", ok ? style.green : style.red,
              ok ? "result" : "FAILED", style.reset, static_cast<unsigned>(device_outcomes.delivered), chunks,
              applied_once ? "each applied exactly once" : "some chunk not applied exactly once",
              identical ? "identical" : "differs");
  std::printf("%s%u retransmissions%s; dropped: device -> app %u of %u, app -> device %u of %u\n", style.bold,
              static_cast<unsigned>(s.retransmissions), style.reset, static_cast<unsigned>(ab.dropped),
              static_cast<unsigned>(ab.sent), static_cast<unsigned>(ba.dropped),
              static_cast<unsigned>(ba.sent));
  std::printf("duplicates at the app (re-ACKed, not applied): %u; simulated time %u.%03u s\n",
              static_cast<unsigned>(app.receiver_stats().duplicates), static_cast<unsigned>(t / 1000),
              static_cast<unsigned>(t % 1000));
  return ok ? kExitOk : kExitFailed;
}
