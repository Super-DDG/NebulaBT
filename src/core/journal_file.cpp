#include "nebulabt/core/journal_file.hpp"

#include <cstdint>
#include <array>
#include <vector>

#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace nebulabt {

namespace {

// CRC-32(IEEE 802.3,poly 0xEDB88320),查表实现,无外部依赖。
// 表在编译期生成:写侧(sink 回调)与读侧(恢复线程)可能首次并发
// 调用,运行期惰性初始化存在数据竞争
constexpr std::array<uint32_t, 256> makeCrcTable() {
  std::array<uint32_t, 256> table{};
  for (uint32_t i = 0; i < 256; ++i) {
    uint32_t c = i;
    for (int k = 0; k < 8; ++k) {
      c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
    }
    table[i] = c;
  }
  return table;
}
constexpr auto kCrcTable = makeCrcTable();

uint32_t crc32(const uint8_t* data, size_t len) {
  uint32_t c = 0xFFFFFFFFu;
  for (size_t i = 0; i < len; ++i) {
    c = kCrcTable[(c ^ data[i]) & 0xFFu] ^ (c >> 8);
  }
  return c ^ 0xFFFFFFFFu;
}

void putU32(std::vector<uint8_t>& buf, uint32_t v) {
  buf.push_back(static_cast<uint8_t>(v & 0xFF));
  buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
  buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
  buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

uint32_t getU32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

constexpr uint32_t kMaxFrameSize = 64u << 20;

struct JournalScan {
  int64_t validBytes = 0;
  bool damaged = false;
  bool repairable = false;
};

bool scanFrames(std::FILE* file, nlohmann::json* events, JournalScan& scan,
                std::string* error) {
#if defined(_WIN32)
  const auto seek = _fseeki64;
  const auto tell = _ftelli64;
#else
  const auto seek = ::fseeko;
  const auto tell = ::ftello;
#endif
  const auto readError = [&] {
    if (error) *error = "journal read failed";
    return false;
  };
  if (seek(file, 0, SEEK_END) != 0) return readError();
  const int64_t size = tell(file);
  if (size < 0 || seek(file, 0, SEEK_SET) != 0) return readError();

  while (scan.validBytes < size) {
    const auto remaining = size - scan.validBytes;
    std::array<uint8_t, 8> header{};
    if (remaining < static_cast<int64_t>(header.size())) {
      scan.damaged = scan.repairable = true;
      break;
    }
    if (std::fread(header.data(), 1, header.size(), file) != header.size()) {
      return readError();
    }
    const auto length = getU32(header.data());
    const auto expectedCrc = getU32(header.data() + 4);
    if (length == 0 || length > kMaxFrameSize) {
      scan.damaged = true;
      // An invalid length cannot delimit a corrupt frame from later valid data.
      scan.repairable = remaining == static_cast<int64_t>(header.size());
      break;
    }
    const int64_t frameSize = header.size() + length;
    if (remaining < frameSize) {
      scan.damaged = scan.repairable = true;
      break;
    }
    std::vector<uint8_t> payload(length);
    if (std::fread(payload.data(), 1, payload.size(), file) != payload.size()) {
      return readError();
    }
    if (crc32(payload.data(), payload.size()) != expectedCrc) {
      scan.damaged = true;
      scan.repairable = remaining == frameSize;
      break;
    }
    auto event = nlohmann::json::parse(payload.begin(), payload.end(), nullptr, false);
    if (event.is_discarded()) {
      scan.damaged = true;
      scan.repairable = remaining == frameSize;
      break;
    }
    if (events) events->push_back(std::move(event));
    scan.validBytes += frameSize;
  }
  return true;
}

} // namespace

// ============================================================================
// JournalFileWriter
// ============================================================================

JournalFileWriter::~JournalFileWriter() {
  close();
}

bool JournalFileWriter::open(const std::string& path, bool append,
                             JournalFsync fsync, std::string* error) {
  close();
  std::FILE* f = std::fopen(path.c_str(), append ? "a+b" : "wb");
  if (!f) {
    if (error) *error = "cannot open " + path;
    return false;
  }
  if (append) {
    JournalScan scan;
    if (!scanFrames(f, nullptr, scan, error)) {
      std::fclose(f);
      return false;
    }
    if (scan.damaged) {
      bool repaired = false;
#if !defined(_WIN32)
      if (scan.repairable && ::ftruncate(::fileno(f), scan.validBytes) == 0) {
        repaired = fsync != JournalFsync::PerEvent || ::fsync(::fileno(f)) == 0;
      }
#endif
      if (!repaired) {
        if (error) *error = "cannot repair damaged journal before append: " + path;
        std::fclose(f);
        return false;
      }
    }
  }
  f_ = f;
  fsync_ = fsync;
  failed_ = false;
  return true;
}

bool JournalFileWriter::append(const JournalEvent& e, std::string* error) {
  if (!f_ || failed_) {
    if (error) *error = failed_ ? "journal must be reopened after a write error"
                               : "journal file not open";
    return false;
  }
  const std::string payload = nlohmann::json(e).dump();
  if (payload.size() > kMaxFrameSize) {
    if (error) *error = "journal event exceeds the frame limit";
    return false;
  }
  std::vector<uint8_t> frame;
  frame.reserve(8 + payload.size());
  putU32(frame, static_cast<uint32_t>(payload.size()));
  putU32(frame, crc32(reinterpret_cast<const uint8_t*>(payload.data()),
                      payload.size()));
  frame.insert(frame.end(), payload.begin(), payload.end());

  if (std::fwrite(frame.data(), 1, frame.size(), f_) != frame.size()) {
    failed_ = true;
    if (error) {
      *error = "journal write failed";
    }
    return false;
  }
  if (std::fflush(f_) != 0) {
    failed_ = true;
    if (error) {
      *error = "journal flush failed";
    }
    return false;
  }
#if !defined(_WIN32)
  if (fsync_ == JournalFsync::PerEvent) {
    if (::fsync(::fileno(f_)) != 0) {
      failed_ = true;
      if (error) {
        *error = "journal fsync failed";
      }
      return false;
    }
  }
#endif
  return true;
}

void JournalFileWriter::close() {
  if (f_) {
    std::fclose(f_);
    f_ = nullptr;
  }
}

// ============================================================================
// readJournalFile
// ============================================================================

bool readJournalFile(const std::string& path, nlohmann::json& out_events,
                     JournalFileReadStats* stats, std::string* error) {
  out_events = nlohmann::json::array();
  std::FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) {
    if (error) *error = "cannot open " + path;
    return false;
  }
  JournalScan scan;
  const bool ok = scanFrames(f, &out_events, scan, error);
  std::fclose(f);
  if (stats) {
    stats->good_records = out_events.size();
    stats->torn_tail = scan.damaged;
  }
  return ok;
}

} // namespace nebulabt
