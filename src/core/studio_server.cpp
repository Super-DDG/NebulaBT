#include "nebulabt/core/engine.hpp"
#include <stdexcept>
#ifdef NEBULABT_EMBED_STUDIO
#include "nebulabt/core/studio.hpp"
#ifdef NEBULABT_STUDIO_UI
#include "studio_template.hpp"
#endif
#include <array>
#include <atomic>
#include <chrono>
#include <netinet/in.h>
#include <poll.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <system_error>
#include <thread>
#include <unistd.h>

namespace nebulabt {
namespace {
using Clock = std::chrono::steady_clock;
struct Socket {
  int fd = -1;
  Socket() = default;
  Socket(const Socket&) = delete;
  Socket& operator=(const Socket&) = delete;
  ~Socket() { reset(); }
  void reset(int value = -1) {
    if (fd >= 0)
      ::close(fd);
    fd = value;
  }
};
void check(int result, const char* action) {
  if (result < 0)
    throw std::system_error(errno, std::generic_category(), action);
}
std::string sessionPath() {
  unsigned char bytes[24];
  auto count = getrandom(bytes, sizeof bytes, 0);
  if (count != sizeof bytes)
    throw std::runtime_error("Studio session generation failed");
  std::string path = "/";
  constexpr char hex[] = "0123456789abcdef";
  for (auto b : bytes) {
    path += hex[b >> 4];
    path += hex[b & 15];
  }
  return path + "/";
}
struct Client {
  Socket socket;
  bool streaming = false;
  std::string input, output;
  size_t offset = 0;
  Clock::time_point deadline;
  void start(int fd) {
    socket.reset(fd);
    streaming = false;
    input.clear();
    output.clear();
    offset = 0;
    deadline = Clock::now() + std::chrono::seconds(5);
  }
  bool ready() const { return streaming && output.empty(); }
  void enqueue(const std::string& data) {
    output = data;
    offset = 0;
    deadline = Clock::now() + std::chrono::seconds(5);
  }
  bool flush() {
    auto n = send(socket.fd, output.data() + offset, output.size() - offset, MSG_NOSIGNAL);
    if (n < 0)
      return errno == EAGAIN || errno == EINTR;
    offset += n;
    if (offset < output.size())
      return true;
    output.clear();
    return streaming;
  }
};
} // namespace

// A single nonblocking I/O worker shares each sample across all ready viewers.
// A lagging browser skips frames instead of queuing work on the scheduler.
struct Engine::StudioServer {
  Socket listener;
  std::array<Client, 8> clients;
  std::string authority, path = sessionPath(), url, page;
  std::atomic<bool> stopping{false};
  std::thread worker;
  StudioRecorder recorder;
  uint64_t sequence = 0, bad = 0;
  uint16_t port;

  StudioServer(const Engine& engine, uint16_t requested, const StudioOptions& options)
      : recorder(1, options), port(requested) {
    listener.reset(socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
    check(listener.fd, "Studio socket");
    int reuse = 1;
    check(setsockopt(listener.fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof reuse), "Studio reuse");
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    auto* address = reinterpret_cast<sockaddr*>(&addr);
    check(bind(listener.fd, address, sizeof addr), "Studio bind");
    check(listen(listener.fd, 8), "Studio listen");
    socklen_t size = sizeof addr;
    check(getsockname(listener.fd, address, &size), "Studio address");
    port = ntohs(addr.sin_port);
    authority = "127.0.0.1:" + std::to_string(port);
    url = "http://" + authority + path;
#ifdef NEBULABT_STUDIO_UI
    page = studioHtml;
    page.replace(page.find("<body>"), 6, "<body data-live=\"1\">");
    page.insert(page.find("default-src 'none';"), "connect-src 'self'; ");
#endif
    worker = std::thread([this, &engine] {
      try {
        run(engine);
      } catch (...) {
        listener.reset();
      }
    });
  }
  ~StudioServer() {
    stopping = true;
    worker.join();
  }

  bool readRequest(Client& client) const {
    char buf[2048];
    auto n = recv(client.socket.fd, buf, sizeof buf, 0);
    if (n < 0)
      return errno == EAGAIN || errno == EINTR;
    if (!n || client.streaming || !client.output.empty())
      return false;
    auto& input = client.input;
    input.append(buf, n);
    if (input.size() > 8192)
      return false;
    auto end = input.find("\r\n\r\n");
    if (end == std::string::npos)
      return true;
    auto line = input.substr(0, input.find("\r\n"));
    bool events = line == "GET " + path + "events HTTP/1.1";
    bool valid = end + 4 == input.size() && (events || line == "GET " + path + " HTTP/1.1");
    bool host = false;
    for (size_t pos = line.size() + 2; pos < end;) {
      auto next = input.find("\r\n", pos);
      auto field = input.substr(pos, next - pos);
      auto split = field.find(':');
      if (split == std::string::npos || field.empty() || field.front() <= ' ')
        return false;
      auto key = field.substr(0, split);
      for (auto& c : key)
        if (c >= 'A' && c <= 'Z')
          c += 'a' - 'A';
      if (key == "host") {
        valid = valid && !host && field.substr(split + 1) == " " + authority;
        host = true;
      }
      if (key == "origin" && field.substr(split + 1) != " http://" + authority)
        valid = false;
      pos = next + 2;
    }
    if (!valid || !host || (!events && page.empty())) {
      client.enqueue("HTTP/1.1 404 Not Found\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
      return true;
    }
    client.streaming = events;
    std::string headers = "HTTP/1.1 200 OK\r\nConnection: close\r\nCache-Control: "
                          "no-store\r\nReferrer-Policy: no-referrer\r\nX-Frame-Options: "
                          "DENY\r\nCross-Origin-Resource-Policy: same-origin\r\nContent-Type: ";
    client.enqueue(headers + (events ? "text/event-stream\r\n\r\n"
                                     : "text/html; charset=utf-8\r\n\r\n" + page));
    return true;
  }
  void sample(const Engine& engine) {
    std::string data;
    try {
      recorder.capture(engine, {}, {}, true);
      nlohmann::json payload = {{"records", nlohmann::json::array({recorder.report()})},
                                {"last", sequence + 1},
                                {"bad", bad}};
      data = payload.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    } catch (const std::exception&) {
      data.clear();
    }
    if (data.empty() || data.size() > 1024 * 1024) {
      data = "event: heartbeat\ndata: " + std::to_string(++bad) + "\n\n";
    } else {
      data = "id: " + std::to_string(++sequence) + "\ndata: " + data + "\n\n";
    }
    for (auto& c : clients)
      if (c.socket.fd >= 0 && c.ready())
        c.enqueue(data);
  }
  void run(const Engine& engine) {
    auto next = Clock::now();
    while (!stopping) {
      pollfd fds[9]{};
      fds[0] = {listener.fd, POLLIN, 0};
      for (size_t i = 0; i < clients.size(); ++i) {
        auto& c = clients[i];
        fds[i + 1] = {c.socket.fd, static_cast<short>(POLLIN | (c.output.empty() ? 0 : POLLOUT)),
                      0};
      }
      if (::poll(fds, 9, 50) < 0) {
        if (errno == EINTR)
          continue;
        throw std::runtime_error("Studio poll failed");
      }
      bool ready = false;
      for (size_t i = 0; i < clients.size(); ++i) {
        auto& c = clients[i];
        if (c.socket.fd < 0)
          continue;
        auto flags = fds[i + 1].revents;
        if ((flags & (POLLERR | POLLHUP | POLLNVAL)) || (!c.ready() && Clock::now() > c.deadline) ||
            ((flags & POLLIN) && !readRequest(c)) || ((flags & POLLOUT) && !c.flush())) {
          c.socket.reset();
          continue;
        }
        ready |= c.ready();
      }
      if (fds[0].revents & POLLIN) {
        Socket pending;
        pending.reset(accept4(listener.fd, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK));
        if (pending.fd >= 0) {
          for (auto& c : clients)
            if (c.socket.fd < 0) {
              c.start(pending.fd);
              pending.fd = -1;
              break;
            }
        } else if (errno != EINTR && errno != EAGAIN)
          std::this_thread::sleep_for(std::chrono::milliseconds(50));
      }
      if (ready && Clock::now() >= next) {
        sample(engine);
        next = Clock::now() + std::chrono::milliseconds(100);
      }
    }
  }
};

std::string Engine::enableStudio(uint16_t port) {
  if (!studio_)
    return enableStudio(port, StudioOptions{});
  if (port && port != studio_->port)
    throw std::logic_error("Disable Studio before changing ports");
  return studio_->url;
}
std::string Engine::enableStudio(uint16_t port, const StudioOptions& options) {
  if (studio_)
    throw std::logic_error("Disable Studio before changing options");
  studio_ = std::make_shared<StudioServer>(*this, port, options);
  return studio_->url;
}
#else
namespace nebulabt {
std::string Engine::enableStudio(uint16_t port, const StudioOptions&) { return enableStudio(port); }
std::string Engine::enableStudio(uint16_t) {
  throw std::runtime_error("Studio requires Lite or Full on Linux with NEBULABT_WITH_STUDIO=ON");
}
#endif
void Engine::disableStudio() noexcept { studio_.reset(); }
} // namespace nebulabt
