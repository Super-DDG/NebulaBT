#include "engine_core.hpp"

#include <cstdio>

namespace nebulabt::detail {

std::array<int, 3> EngineCore::parseVersion(const std::string& v) {
  std::array<int, 3> out{0, 0, 0};
  std::sscanf(v.c_str(), "%d.%d.%d", &out[0], &out[1], &out[2]);
  return out;
}

bool EngineCore::versionLess(const std::string& a, const std::string& b) {
  return parseVersion(a) < parseVersion(b);
}

// Keep bucket assignments stable across restarts and toolchains.
uint64_t EngineCore::hashId(const std::string& s) {
  uint64_t h = 1469598103934665603ull;
  for (const char c : s) {
    h ^= static_cast<uint64_t>(static_cast<unsigned char>(c));
    h *= 1099511628211ull;
  }
  return h;
}

std::shared_ptr<const EngineCore::PackEntry>
EngineCore::resolveTask(const std::string& taskType, const std::string& packName,
                        const std::string& explicitVersion, const std::string& taskId) {
  std::lock_guard<std::mutex> lk(mu);
  std::shared_ptr<const PackEntry> best;
  std::shared_ptr<const PackEntry> canaryHit;
  for (const auto& p : packs) {
    const auto& manifest = p->manifest;
    if (!manifest.tasks.count(taskType) || (!packName.empty() && manifest.name != packName) ||
        (!explicitVersion.empty() && manifest.version != explicitVersion)) {
      continue;
    }
    if (explicitVersion.empty() && canary.percent > 0 && canary.pack == manifest.name &&
        canary.version == manifest.version &&
        hashId(taskId) % 100 < static_cast<uint64_t>(canary.percent)) {
      canaryHit = p;
    }
    const auto pinned = active_pack_versions.find(manifest.name);
    if (explicitVersion.empty() && pinned != active_pack_versions.end() &&
        pinned->second != manifest.version)
      continue;
    if (!best || versionLess(best->manifest.version, manifest.version))
      best = p;
  }
  return canaryHit ? canaryHit : best;
}

} // namespace nebulabt::detail
