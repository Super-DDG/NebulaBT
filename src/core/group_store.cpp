#include "nebulabt/core/group_store.hpp"
#include "nebulabt/core/journal_file.hpp"
#include <filesystem>
#include <stdexcept>
#include <system_error>
#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace nebulabt {
namespace {
#if !defined(_WIN32)
[[noreturn]] void ioError(const char* what) {
  throw std::system_error(errno, std::generic_category(), what);
}
struct Descriptor {
  explicit Descriptor(int value) : fd(value) {
    if (fd < 0)
      ioError("open group storage");
  }
  Descriptor(const Descriptor&) = delete;
  Descriptor& operator=(const Descriptor&) = delete;
  ~Descriptor() { ::close(fd); }
  int fd;
};

class LocalSession final : public GroupSession {
  std::string path;
  Descriptor guard;

public:
  explicit LocalSession(std::string p)
      : path(std::move(p)),
        guard(::open((path + ".lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600)) {
    // The lock lives on a separate inode because rename replaces the data inode.
    if (::flock(guard.fd, LOCK_EX | LOCK_NB) != 0)
      ioError("group store busy");
  }
  std::optional<nlohmann::json> load() override {
    struct stat info {};
    if (::lstat(path.c_str(), &info) != 0) {
      if (errno == ENOENT)
        return {};
      ioError("stat group snapshot");
    }
    if (!S_ISREG(info.st_mode))
      throw std::runtime_error("expected regular group snapshot");
    nlohmann::json records;
    JournalFileReadStats stats;
    std::string error;
    if (!readJournalFile(path, records, &stats, &error))
      throw std::runtime_error(error);
    if (stats.torn_tail || records.size() != 1 || records.at(0).at("event") != "group_snapshot")
      throw std::runtime_error("damaged group snapshot");
    return records.at(0).at("data");
  }
  void save(const nlohmann::json& snapshot) override {
    auto dir = std::filesystem::path(path).parent_path();
    Descriptor parent(::open(dir.empty() ? "." : dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    std::string temp = path + ".tmp.XXXXXX";
    Descriptor file(::mkstemp(temp.data()));
    try {
      JournalEvent record;
      record.event = "group_snapshot";
      record.data = snapshot;
      JournalFileWriter writer;
      std::string error;
      if (!writer.open(temp, false, JournalFsync::PerEvent, &error) ||
          !writer.append(record, &error))
        throw std::runtime_error(error);
      writer.close();
      if (::rename(temp.c_str(), path.c_str()) != 0)
        ioError("replace group snapshot");
    } catch (...) {
      ::unlink(temp.c_str());
      throw;
    }
    if (::fsync(parent.fd) != 0)
      ioError("sync group directory");
  }
};
#endif
class LocalStore final : public GroupStore {
  std::string path;

public:
  explicit LocalStore(std::string p) : path(std::move(p)) {}
  std::unique_ptr<GroupSession> open() override {
#if !defined(_WIN32)
    if (path.empty())
      throw std::invalid_argument("missing group path");
    return std::make_unique<LocalSession>(std::filesystem::absolute(path).string());
#else
    throw std::runtime_error("fileGroupStore requires POSIX");
#endif
  }
};
} // namespace
std::shared_ptr<GroupStore> fileGroupStore(std::string path) {
  return std::make_shared<LocalStore>(std::move(path));
}
} // namespace nebulabt
