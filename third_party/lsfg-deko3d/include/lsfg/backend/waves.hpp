/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <lsfg/common/image_graph.hpp>

#include <algorithm>
#include <cstdint>
#include <vector>

namespace lsfg::backend::waves {

struct Step {
  uint32_t dispatch = 0;    /* index into graph.dispatches */
  bool wait = false;        /* opens a new wave: emit a barrier before this dispatch */
  bool invalidate = false;  /* barrier must also invalidate the texture cache */
};

struct Access {
  const uint32_t *reads = nullptr;
  const uint32_t *writes = nullptr;
  uint32_t read_count = 0;
  uint32_t write_count = 0;
};

/* Returns the sampled and storage images bound by a dispatch at this phase. */
inline bool access_of(const graph::Graph &g, uint32_t dispatch, uint32_t phase, Access &out) {
  if (dispatch >= g.dispatches.size()) return false;
  const auto &entry = g.dispatches[dispatch];
  if (entry.variant_count == 0) return false;
  const uint64_t v = uint64_t(entry.variant_first) + (phase % entry.variant_count);
  if (v >= g.variants.size()) return false;
  const auto &variant = g.variants[size_t(v)];
  const uint64_t count = uint64_t(variant.texture_count) + variant.storage_count;
  if (uint64_t(variant.binding_first) + count > g.bindings.size()) return false;
  const uint32_t *b = g.bindings.data() + variant.binding_first;
  for (uint64_t i = 0; i < count; ++i)
    if (b[i] >= g.images.size()) return false;
  out.reads = b;
  out.read_count = variant.texture_count;
  out.writes = b + variant.texture_count;
  out.write_count = variant.storage_count;
  return true;
}

/* Groups dispatches for one phase into dependency waves respecting RAW, WAW,
 * and WAR ordering per image so output texels match graph order identically. */
inline bool build(const graph::Graph &g, uint32_t phase, std::vector<Step> &out) {
  out.clear();
  const uint32_t n = uint32_t(g.dispatches.size());
  if (n == 0) return false;
  constexpr int32_t kNone = -1;
  std::vector<int32_t> last_write(g.images.size(), kNone);
  std::vector<int32_t> last_read(g.images.size(), kNone);
  std::vector<int32_t> wave(n, 0);
  for (uint32_t d = 0; d < n; ++d) {
    Access a;
    if (!access_of(g, d, phase, a)) return false;
    int32_t w = 0;
    for (uint32_t i = 0; i < a.read_count; ++i)
      w = std::max(w, last_write[a.reads[i]] + 1);
    for (uint32_t i = 0; i < a.write_count; ++i) {
      w = std::max(w, last_write[a.writes[i]] + 1);
      w = std::max(w, last_read[a.writes[i]] + 1);
    }
    wave[d] = w;
    for (uint32_t i = 0; i < a.read_count; ++i)
      last_read[a.reads[i]] = std::max(last_read[a.reads[i]], w);
    for (uint32_t i = 0; i < a.write_count; ++i)
      last_write[a.writes[i]] = std::max(last_write[a.writes[i]], w);
  }
  std::vector<uint32_t> order(n);
  for (uint32_t d = 0; d < n; ++d) order[d] = d;
  std::stable_sort(order.begin(), order.end(),
      [&](uint32_t a, uint32_t b) { return wave[a] < wave[b]; });
  std::vector<uint8_t> dirty(g.images.size(), 0);
  out.reserve(n);
  for (uint32_t at = 0; at < n;) {
    uint32_t end = at;
    while (end < n && wave[order[end]] == wave[order[at]]) ++end;
    bool invalidate = false;
    for (uint32_t i = at; i < end; ++i) {
      Access a;
      (void)access_of(g, order[i], phase, a);
      for (uint32_t r = 0; r < a.read_count; ++r)
        invalidate = invalidate || dirty[a.reads[r]] != 0;
    }
    if (invalidate) std::fill(dirty.begin(), dirty.end(), uint8_t(0));
    for (uint32_t i = at; i < end; ++i) {
      Access a;
      (void)access_of(g, order[i], phase, a);
      for (uint32_t s = 0; s < a.write_count; ++s) dirty[a.writes[s]] = 1;
      out.push_back(Step{order[i], i == at && at != 0, i == at && at != 0 && invalidate});
    }
    at = end;
  }
  return true;
}

/* Raw graph order with sequential hazard barriers (reference for comparison). */
inline bool graph_order(const graph::Graph &g, uint32_t phase, std::vector<Step> &out) {
  out.clear();
  const uint32_t n = uint32_t(g.dispatches.size());
  if (n == 0) return false;
  constexpr uint8_t kRead = 1, kWritten = 2;
  std::vector<uint8_t> hazards(g.images.size(), 0);
  out.reserve(n);
  for (uint32_t d = 0; d < n; ++d) {
    Access a;
    if (!access_of(g, d, phase, a)) {
      out.clear();
      return false;
    }
    bool wait = false, invalidate = false;
    for (uint32_t i = 0; i < a.read_count; ++i)
      if (hazards[a.reads[i]] & kWritten) wait = invalidate = true;
    for (uint32_t i = 0; i < a.write_count; ++i)
      if (hazards[a.writes[i]] != 0) wait = true;
    if (wait) std::fill(hazards.begin(), hazards.end(), uint8_t(0));
    for (uint32_t i = 0; i < a.read_count; ++i) hazards[a.reads[i]] |= kRead;
    for (uint32_t i = 0; i < a.write_count; ++i) hazards[a.writes[i]] |= kWritten;
    out.push_back(Step{d, wait, invalidate});
  }
  return true;
}

inline uint32_t waits(const std::vector<Step> &steps) {
  uint32_t count = 0;
  for (const Step &s : steps) count += s.wait ? 1u : 0u;
  return count;
}

/* Verifies that executing 'steps' produces the exact same per-dispatch input
 * versions and final image writers as executing graph.dispatches sequentially. */
inline bool same_result(const graph::Graph &g, uint32_t phase, const std::vector<Step> &steps,
                        bool check_cache = true) {
  const uint32_t n = uint32_t(g.dispatches.size());
  if (steps.size() != n || n == 0) return false;
  constexpr uint32_t kBefore = 0xFFFFFFFFu;
  std::vector<uint32_t> writer(g.images.size(), kBefore);
  std::vector<std::vector<uint32_t>> want(n);
  for (uint32_t d = 0; d < n; ++d) {
    Access a;
    if (!access_of(g, d, phase, a)) return false;
    for (uint32_t i = 0; i < a.read_count; ++i) want[d].push_back(writer[a.reads[i]]);
    for (uint32_t i = 0; i < a.write_count; ++i) writer[a.writes[i]] = d;
  }
  const std::vector<uint32_t> want_final = writer;
  std::fill(writer.begin(), writer.end(), kBefore);
  std::vector<uint8_t> seen(n, 0);
  std::vector<uint8_t> read_now(g.images.size(), 0);
  std::vector<uint8_t> written_now(g.images.size(), 0);
  std::vector<uint8_t> dirty(g.images.size(), 0);
  for (const Step &s : steps) {
    if (s.dispatch >= n || seen[s.dispatch]) return false;
    seen[s.dispatch] = 1;
    if (s.wait) {
      std::fill(read_now.begin(), read_now.end(), uint8_t(0));
      std::fill(written_now.begin(), written_now.end(), uint8_t(0));
      if (s.invalidate) std::fill(dirty.begin(), dirty.end(), uint8_t(0));
    }
    Access a;
    if (!access_of(g, s.dispatch, phase, a)) return false;
    for (uint32_t i = 0; i < a.read_count; ++i) {
      const uint32_t image = a.reads[i];
      if (written_now[image] || (check_cache && dirty[image])) return false;
      if (writer[image] != want[s.dispatch][i]) return false;
    }
    for (uint32_t i = 0; i < a.write_count; ++i) {
      const uint32_t image = a.writes[i];
      if (written_now[image] || read_now[image]) return false;
    }
    for (uint32_t i = 0; i < a.read_count; ++i) read_now[a.reads[i]] = 1;
    for (uint32_t i = 0; i < a.write_count; ++i) {
      written_now[a.writes[i]] = 1;
      dirty[a.writes[i]] = 1;
      writer[a.writes[i]] = s.dispatch;
    }
  }
  return writer == want_final;
}

}  // namespace lsfg::backend::waves
