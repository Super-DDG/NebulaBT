#pragma once

#include "nebulabt/core/executor.hpp"
#include <deque>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace nebulabt::testkit {

/// Deterministic dispatch for tests. Drive runNext() from a single test thread.
/// The test driver must drain accepted jobs, including canceled jobs.
class ManualExecutor final : public Executor {
public:
  explicit ManualExecutor(size_t capacity = 64) : capacity_(capacity) {
    if (!capacity_)
      throw std::invalid_argument("manual executor needs positive capacity");
  }

  Admission trySubmit(Job job) override {
    if (!job)
      throw std::invalid_argument("empty executor job");
    std::lock_guard<std::mutex> lock(mu_);
    if (jobs_.size() >= capacity_)
      return Admission::Full;
    jobs_.push_back(std::move(job));
    return Admission::Accepted;
  }

  bool runNext() {
    Job job;
    {
      std::lock_guard<std::mutex> lock(mu_);
      if (jobs_.empty())
        return false;
      job = std::move(jobs_.front());
      jobs_.pop_front();
    }
    job();
    return true;
  }

private:
  const size_t capacity_;
  std::mutex mu_;
  std::deque<Job> jobs_;
};
} // namespace nebulabt::testkit
