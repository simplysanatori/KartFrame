#pragma once

#include "foveation.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

// The density maps of one eye, by key (foveation::MapKey: target size, texel size, rings, gaze texel),
// in a bounded least-recently-used cache. A map is immutable and usable only once its upload has
// completed, so a gaze moving between texels it has visited before rebinds a ready map at once, and a
// new texel gets a new map while the previous one stays bound until it is ready. At most one upload is
// in flight per eye: each costs a queue submission, and the gaze outruns them during a saccade anyway.
//
// The GPU side is a template parameter, so the cache is tested without a device:
//   uint64_t create(const MapKey&);  // 0 when it could not be made
//   bool ready(uint64_t);
//   void release(uint64_t);
namespace aurora::gfx::foveation {

class MapCache {
public:
  using Clock = std::chrono::steady_clock;

  // 64 maps of a 1728 x 1888 eye at 32 pixels a texel (54 x 59 texels, 6.4 KB each): 400 KB per eye.
  static constexpr size_t kDefaultCapacity = 64;

  struct Stats {
    uint64_t created = 0;      // maps uploaded
    uint64_t failed = 0;       // create returned 0
    uint64_t reused = 0;       // a map used before, rebound from the cache
    uint64_t evicted = 0;
    uint64_t trailing = 0;     // selections that were not the wanted key's map (still uploading)
    uint64_t selections = 0;
    uint64_t readyCount = 0;   // uploads seen ready, and how long each took to be seen so
    double readyTotalMs = 0.0;
    double readyMaxMs = 0.0;
  };

  MapCache() = default;
  explicit MapCache(size_t capacity) : capacity_(std::max<size_t>(capacity, 2)) {}

  // The map to bind for `key` this frame, or 0 when none fits (draw at full rate).
  template <class Backend>
  uint64_t select(const MapKey& key, Clock::time_point now, Backend& backend) {
    ++stats_.selections;
    ++tick_;
    poll(now, backend);
    Entry* entry = find(key);
    if (entry == nullptr && pending_ == 0) {
      const uint64_t map = backend.create(key);
      if (map == 0) {
        ++stats_.failed;
      } else {
        ++stats_.created;
        entries_.push_back(Entry{key, map, false, false, now, tick_});
        pending_ = map;
        evict(backend);
        entry = find(key);
      }
    }
    if (entry != nullptr) {
      entry->lastUse = tick_;
      if (entry->ready) {
        if (current_ != entry->map && entry->used) {
          ++stats_.reused;
        }
        entry->used = true;
        current_ = entry->map;
        return current_;
      }
    }
    ++stats_.trailing;
    // The previous map stays bound until the new one is ready, as long as it was made for this target.
    const Entry* previous = by_map(current_);
    if (previous != nullptr && previous->key.same_target(key)) {
      return current_;
    }
    return 0;
  }

  // Releases every map (the eye target goes away or changes).
  template <class Backend>
  void clear(Backend& backend) {
    for (const Entry& entry : entries_) {
      backend.release(entry.map);
    }
    entries_.clear();
    pending_ = 0;
    current_ = 0;
  }

  size_t size() const noexcept { return entries_.size(); }
  size_t capacity() const noexcept { return capacity_; }
  uint64_t current() const noexcept { return current_; }
  bool uploading() const noexcept { return pending_ != 0; }
  const Stats& stats() const noexcept { return stats_; }
  // Ends a logging window: the counters start again from zero.
  Stats take_stats() noexcept {
    const Stats out = stats_;
    stats_ = {};
    return out;
  }

private:
  struct Entry {
    MapKey key;
    uint64_t map = 0;
    bool ready = false;
    bool used = false;
    Clock::time_point requested{};
    uint64_t lastUse = 0;
  };

  template <class Backend>
  void poll(Clock::time_point now, Backend& backend) {
    if (pending_ == 0) {
      return;
    }
    Entry* entry = by_map(pending_);
    if (entry == nullptr) {
      pending_ = 0;
      return;
    }
    if (backend.ready(entry->map)) {
      entry->ready = true;
      pending_ = 0;
      const double ms = std::chrono::duration<double, std::milli>(now - entry->requested).count();
      ++stats_.readyCount;
      stats_.readyTotalMs += ms;
      stats_.readyMaxMs = std::max(stats_.readyMaxMs, ms);
    }
  }

  // Never the bound map (releasing it would unbind the eye) nor the one uploading.
  template <class Backend>
  void evict(Backend& backend) {
    while (entries_.size() > capacity_) {
      auto victim = entries_.end();
      for (auto it = entries_.begin(); it != entries_.end(); ++it) {
        if (it->map == current_ || it->map == pending_) {
          continue;
        }
        if (victim == entries_.end() || it->lastUse < victim->lastUse) {
          victim = it;
        }
      }
      if (victim == entries_.end()) {
        return;
      }
      backend.release(victim->map);
      entries_.erase(victim);
      ++stats_.evicted;
    }
  }

  Entry* find(const MapKey& key) noexcept {
    for (Entry& entry : entries_) {
      if (entry.key == key) {
        return &entry;
      }
    }
    return nullptr;
  }
  Entry* by_map(uint64_t map) noexcept {
    if (map == 0) {
      return nullptr;
    }
    for (Entry& entry : entries_) {
      if (entry.map == map) {
        return &entry;
      }
    }
    return nullptr;
  }

  size_t capacity_ = kDefaultCapacity;
  std::vector<Entry> entries_;
  uint64_t pending_ = 0;
  uint64_t current_ = 0;
  uint64_t tick_ = 0;
  Stats stats_{};
};

} // namespace aurora::gfx::foveation
