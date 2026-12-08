// bsn-decode: turns hex text (stdin or a file) into one human-readable line per frame.
// The line format lives in core (bsn/format.hpp); this tool only does the I/O.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include "bsn/format.hpp"
#include "bsn/parser.hpp"

namespace {

constexpr int kExitOk = 0;
constexpr int kExitIo = 1;
constexpr int kExitUsage = 2;

constexpr const char* kUsage =
    "Usage: bsn-decode [FILE]\n"
    "       bsn-decode --help\n"
    "\n"
    "Decodes BLE Sensor Node protocol frames from hex text and prints one line per frame.\n"
    "Reads FILE, or stdin when FILE is omitted or '-'.\n"
    "\n"
    "Input: hex bytes separated by whitespace, ':' or ','; optional 0x prefixes;\n"
    "       '#' starts a comment that runs to the end of the line.\n"
    "Output (stdout): one line per valid frame, e.g.\n"
    "       CMD SET_THRESHOLD seq=12 value=350ppm crc=OK\n"
    "       and 'INVALID reason=BAD_CRC|BAD_VERSION|BAD_LENGTH' per rejected candidate.\n"
    "Summary (stderr): # frames=N invalid=M discarded_bytes=K\n"
    "\n"
    "Exit codes: 0 input read (even with invalid frames), 1 I/O error, 2 bad hex or arguments.\n";

int hex_value(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  return -1;
}

bool is_separator(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ':' || c == ','; }

/// Parses the input format into bytes. On error returns false and fills `error`.
bool parse_hex(const std::string& text, std::vector<std::uint8_t>& bytes, std::string& error) {
  std::size_t line = 1;
  std::size_t i = 0;
  const std::size_t n = text.size();
  while (i < n) {
    const char c = text[i];
    if (c == '\n') {
      ++line;
      ++i;
    } else if (c == '#') {
      while (i < n && text[i] != '\n') {
        ++i;
      }
    } else if (is_separator(c)) {
      ++i;
    } else {
      std::size_t end = i;
      while (end < n && !is_separator(text[end]) && text[end] != '#') {
        ++end;
      }
      std::size_t start = i;
      if (end - start >= 2 && text[start] == '0' && (text[start + 1] == 'x' || text[start + 1] == 'X')) {
        start += 2;
      }
      const std::size_t digits = end - start;
      if (digits == 0 || digits % 2 != 0) {
        error = "line " + std::to_string(line) + ": '" + text.substr(i, end - i) +
                "' is not a whole number of hex bytes";
        return false;
      }
      for (std::size_t k = start; k < end; k += 2) {
        const int hi = hex_value(text[k]);
        const int lo = hex_value(text[k + 1]);
        if (hi < 0 || lo < 0) {
          error = "line " + std::to_string(line) + ": '" + text.substr(i, end - i) + "' is not hex";
          return false;
        }
        bytes.push_back(static_cast<std::uint8_t>(hi * 16 + lo));
      }
      i = end;
    }
  }
  return true;
}

class PrintSink final : public bsn::FrameSink {
 public:
  void on_frame(const bsn::FrameView& frame) override {
    char line[bsn::kFormatMaxLine];
    const std::size_t len = bsn::format_frame(frame, line, sizeof line);
    std::cout.write(line, static_cast<std::streamsize>(len));
    std::cout.put('\n');
  }

  void on_reject(bsn::RejectReason reason) override {
    std::cout << "INVALID reason=" << bsn::reject_reason_name(reason) << '\n';
  }
};

}  // namespace

int main(int argc, char** argv) {
  const char* path = nullptr;
  for (int i = 1; i < argc; ++i) {
    const char* arg = argv[i];
    if (std::strcmp(arg, "--help") == 0 || std::strcmp(arg, "-h") == 0) {
      std::cout << kUsage;
      return kExitOk;
    }
    if (std::strcmp(arg, "-") != 0 && arg[0] == '-') {
      std::cerr << "bsn-decode: unknown option '" << arg << "'\n" << kUsage;
      return kExitUsage;
    }
    if (path != nullptr) {
      std::cerr << "bsn-decode: too many arguments\n" << kUsage;
      return kExitUsage;
    }
    path = arg;
  }

  std::string text;
  if (path == nullptr || std::strcmp(path, "-") == 0) {
    text.assign(std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>());
    if (std::cin.bad()) {
      std::cerr << "bsn-decode: error reading stdin\n";
      return kExitIo;
    }
  } else {
    std::error_code ec;
    if (std::filesystem::is_directory(path, ec)) {
      std::cerr << "bsn-decode: '" << path << "' is a directory\n";
      return kExitIo;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
      std::cerr << "bsn-decode: cannot open '" << path << "'\n";
      return kExitIo;
    }
    text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    if (in.bad()) {
      std::cerr << "bsn-decode: error reading '" << path << "'\n";
      return kExitIo;
    }
  }

  // Parse everything first so bad input produces no partial stdout.
  std::vector<std::uint8_t> bytes;
  std::string error;
  if (!parse_hex(text, bytes, error)) {
    std::cerr << "bsn-decode: bad hex input, " << error << '\n';
    return kExitUsage;
  }

  bsn::FrameParser parser;
  PrintSink sink;
  parser.feed(bytes.data(), bytes.size(), sink);
  std::cout.flush();

  const bsn::ParserStats& s = parser.stats();
  std::cerr << "# frames=" << s.frames << " invalid=" << (s.bad_version + s.bad_length + s.bad_crc)
            << " discarded_bytes=" << s.bytes_discarded << '\n';
  if (parser.pending() > 0) {
    std::cerr << "# incomplete frame at end of input (" << parser.pending() << " bytes)\n";
  }
  return std::cout ? kExitOk : kExitIo;
}
