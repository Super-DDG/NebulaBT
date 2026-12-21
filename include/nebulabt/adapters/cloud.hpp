#pragma once
#include "nebulabt/sdk/adapter.hpp"
#include <algorithm>
#include <curl/curl.h>
#include <stdexcept>
#include <thread>

namespace nebulabt::cloud {
enum class Method { Get, Post };
struct HttpOptions {
  Method method = Method::Get;
  unsigned attempts = 1;
  std::chrono::milliseconds timeout{5000};
  size_t max_response_bytes = 1024 * 1024;
};

namespace detail {
inline WorkResult fail(const char* code, const std::string& message) {
  return {BT::NodeStatus::FAILURE, {{"__fail_code", code}, {"__fail_message", message}}};
}
struct Buffer {
  size_t limit;
  std::string data;
  bool overflow = false;
};
inline size_t receive(char* ptr, size_t size, size_t count, void* userdata) noexcept {
  auto& buffer = *static_cast<Buffer*>(userdata);
  if (size && count > (buffer.limit - buffer.data.size()) / size) {
    buffer.overflow = true;
    return 0;
  }
  try {
    buffer.data.append(ptr, size * count);
    return size * count;
  } catch (...) {
    return 0;
  }
}
inline int progress(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t) noexcept {
  return static_cast<const CancellationToken*>(user)->stopRequested() ? 1 : 0;
}
inline bool validKey(const std::string& key) {
  return !key.empty() && key.size() <= 128 &&
         key.find_first_not_of(
             "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._:-") ==
             std::string::npos;
}
inline bool transient(CURLcode code, long status) {
  if (code == CURLE_OK)
    return status == 502 || status == 503 || status == 504;
  return code == CURLE_COULDNT_CONNECT || code == CURLE_COULDNT_RESOLVE_HOST ||
         code == CURLE_RECV_ERROR || code == CURLE_SEND_ERROR || code == CURLE_GOT_NOTHING;
}
inline void validate(const std::string& url, const HttpOptions& opt, bool mqtt) {
  const bool scheme = mqtt ? url.rfind("mqtt://", 0) == 0
                           : (url.rfind("https://", 0) == 0 || url.rfind("http://", 0) == 0);
  if (!scheme || url.find_first_of("\r\n@") != std::string::npos ||
      url.find('\0') != std::string::npos || opt.timeout.count() <= 0 ||
      opt.timeout > std::chrono::hours(1) || !opt.attempts || opt.attempts > 5 ||
      !opt.max_response_bytes)
    throw std::invalid_argument("invalid cloud endpoint or limits");
  if (mqtt) {
    auto slash = url.find('/', 7);
    if (slash == std::string::npos || slash == 7 || slash + 1 == url.size() ||
        url.find_first_of("+#?%") != std::string::npos)
      throw std::invalid_argument("expected mqtt://host[:port]/literal-topic");
  }
}

// Host owns curl_global_init/cleanup. Never share an easy handle across activations.
inline WorkResult transfer(const WorkContext& ctx, const std::string& url, HttpOptions opt,
                           bool mqtt) {
  const bool post = opt.method == Method::Post;
  std::string payload, key;
  if (post || mqtt) {
    auto value = ctx.inputs.find("payload");
    if (value == ctx.inputs.end() || !value->is_string())
      return fail("CLOUD_PAYLOAD", "expected string payload");
    payload = value->get<std::string>();
  }
  if (post) {
    auto input = ctx.inputs.find("key");
    if (input != ctx.inputs.end()) {
      if (!input->is_string())
        return fail("HTTP_KEY", "invalid idempotency key");
      key = input->get<std::string>();
      if (!validKey(key))
        return fail("HTTP_KEY", "invalid idempotency key");
    } else if (opt.attempts > 1)
      return fail("HTTP_KEY", "POST retries require an idempotency key");
  }
  using Headers = std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)>;
  Headers headers(nullptr, curl_slist_free_all);
  if (!key.empty()) {
    headers.reset(curl_slist_append(nullptr, ("Idempotency-Key: " + key).c_str()));
    if (!headers)
      throw std::bad_alloc();
  }
  Buffer response{opt.max_response_bytes, {}};
  std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), curl_easy_cleanup);
  if (!handle)
    throw std::runtime_error("curl initialization failed");
  auto set = [&](CURLoption option, auto value) {
    if (curl_easy_setopt(handle.get(), option, value) != CURLE_OK)
      throw std::runtime_error("curl configuration failed");
  };
  set(CURLOPT_URL, url.c_str());
  set(CURLOPT_NOSIGNAL, 1L);
  set(CURLOPT_PATH_AS_IS, 1L);
  set(CURLOPT_NOPROGRESS, 0L);
  set(CURLOPT_XFERINFOFUNCTION, &progress);
  set(CURLOPT_XFERINFODATA, &ctx.cancellation);
  set(CURLOPT_WRITEFUNCTION, &receive);
  set(CURLOPT_WRITEDATA, &response);
  if (mqtt)
    set(CURLOPT_PROXY, "");
  if (headers)
    set(CURLOPT_HTTPHEADER, headers.get());
  if (post || mqtt) {
    set(CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(payload.size()));
    set(CURLOPT_POSTFIELDS, payload.c_str());
  }
  const auto end = std::chrono::steady_clock::now() + opt.timeout;
  for (unsigned attempt = 1; attempt <= opt.attempts; ++attempt) {
    if (ctx.cancellation.stopRequested())
      return fail("WORK_CANCELED", "transfer canceled");
    auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
        end - std::chrono::steady_clock::now());
    if (remaining.count() <= 0)
      break;
    set(CURLOPT_TIMEOUT_MS, static_cast<long>(remaining.count()));
    response.data.clear();
    auto code = curl_easy_perform(handle.get());
    if (response.overflow)
      return fail("HTTP_RESPONSE_LIMIT", "response exceeds configured limit");
    if (code == CURLE_OPERATION_TIMEDOUT)
      break;
    if (code == CURLE_ABORTED_BY_CALLBACK)
      return fail("WORK_CANCELED", "transfer canceled");
    if (mqtt)
      return code == CURLE_OK ? WorkResult{} : fail("MQTT_PUBLISH", curl_easy_strerror(code));
    long status = 0;
    curl_easy_getinfo(handle.get(), CURLINFO_RESPONSE_CODE, &status);
    if (code == CURLE_OK && status >= 200 && status < 300)
      return {BT::NodeStatus::SUCCESS,
              {{"body", response.data}, {"status", static_cast<int>(status)}}};
    if (attempt == opt.attempts || !transient(code, status)) {
      if (code != CURLE_OK)
        return fail("HTTP_TRANSPORT", curl_easy_strerror(code));
      return fail("HTTP_STATUS", std::to_string(status));
    }
    // Backoff occupies a bounded I/O worker, never the engine scheduler.
    auto wake = std::min(end, std::chrono::steady_clock::now() +
                                  std::chrono::milliseconds(50u << (attempt - 1)));
    while (std::chrono::steady_clock::now() < wake && !ctx.cancellation.stopRequested())
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return fail("WORK_DEADLINE", "cloud deadline exceeded");
}
} // namespace detail

inline void http(AdapterBuilder& b, std::string name, std::shared_ptr<Executor> pool,
                 std::string url, HttpOptions opt = {}) {
  detail::validate(url, opt, false);
  BT::PortsList ports{BT::OutputPort<std::string>("body"), BT::OutputPort<int>("status")};
  if (opt.method == Method::Post) {
    ports.insert(BT::InputPort<std::string>("payload"));
    ports.insert(BT::InputPort<std::string>("key"));
  }
  b.blocking(
      std::move(name), std::move(pool),
      [url, opt](const WorkContext& ctx) { return detail::transfer(ctx, url, opt, false); },
      std::move(ports), opt.timeout);
}

/// QoS 0, one attempt. Completion is local, without broker acknowledgement.
inline void mqttPublish(AdapterBuilder& b, std::string name, std::shared_ptr<Executor> pool,
                        std::string url,
                        std::chrono::milliseconds timeout = std::chrono::seconds(5)) {
  HttpOptions opt;
  opt.timeout = timeout;
  detail::validate(url, opt, true);
  b.blocking(
      std::move(name), std::move(pool),
      [url, opt](const WorkContext& ctx) { return detail::transfer(ctx, url, opt, true); },
      {BT::InputPort<std::string>("payload")}, timeout);
}
} // namespace nebulabt::cloud
