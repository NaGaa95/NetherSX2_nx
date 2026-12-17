#include "dk_gpu.h"
#include "dk_backend.h"
#include "../lsfg/SwitchLSFG.h"
#include "../lsfg/SwitchLSFGScheduler.h"
#include <lsfg/backend/binding.hpp>
#include <lsfg/backend/cache_load.hpp>
#include <lsfg/backend/schedule.hpp>
#include <lsfg/backend/waves.hpp>
#include <lsfg/common/dksh.hpp>
#include <lsfg/common/prepare.hpp>
#include <lsfg/common/version.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <memory>
#include <stdexcept>
#include <string>
#include <switch.h>
#include <sys/stat.h>
#include <vector>

extern "C" {
#include "../config.h"
}

namespace nxdk {
namespace {
namespace backend = lsfg::backend;
namespace graph = lsfg::graph;

#ifdef __SWITCH2__
constexpr uint64_t kImageBudgetBytes = 256ull * 1024 * 1024;
#else
constexpr uint64_t kImageBudgetBytes = 128ull * 1024 * 1024;
#endif
constexpr uint32_t kUniformRingSlots = 4;
constexpr size_t kPrepThreadStackBytes = 4 * 1024 * 1024;

double monotonic_sec() {
  timespec value{};
  clock_gettime(CLOCK_MONOTONIC, &value);
  return double(value.tv_sec) + double(value.tv_nsec) * 1e-9;
}

class Session {
public:
  graph::Config config{};
  bool use_fp16 = false;
  lsfg::cache::Loaded cache;
  backend::Schedule schedule{};
  backend::Plan plan;
  backend::DescriptorLayout descriptors;
  MemoryPtr code, image_memory, descriptor_memory, uniform_memory;
  std::vector<DkShader> shaders;
  std::vector<Image> images;
  std::vector<uint8_t> hazards;
  std::vector<std::vector<backend::waves::Step>> waves;
  static constexpr unsigned kMaxDirectOutputs = 3;
  std::array<const Image *, kMaxDirectOutputs> direct_outputs{};
  bool direct_ready = false;
  std::array<uint32_t, graph::max_generated_frames> generated_indices{};
  uint32_t generated_count = 0;
  uint32_t frame = 0, warmup = 0, uniform_ring_cursor = 0;
  uint32_t width = 0, height = 0;

  bool load_shaders() {
    backend::Arena arena;
    std::vector<uint32_t> offsets;
    offsets.reserve(cache.passes.size());
    for (const auto &pass : cache.passes) {
      lsfg::dksh::FileHeader header;
      memcpy(&header, pass.dksh.data(), sizeof(header));
      offsets.push_back(arena.place(header.code_size + DK_SHADER_CODE_UNUSABLE_SIZE,
                                    DK_SHADER_CODE_ALIGNMENT));
    }
    if (arena.overflowed()) return false;
    code = gpu().allocate(arena.block_size(), DkMemBlockFlags_CpuUncached |
        DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
    if (!code) return false;
    shaders.resize(cache.passes.size());
    for (unsigned i = 0; i < cache.passes.size(); ++i) {
      const auto &pass = cache.passes[i];
      lsfg::dksh::FileHeader header;
      memcpy(&header, pass.dksh.data(), sizeof(header));
      memcpy(static_cast<uint8_t *>(code->cpu()) + offsets[i],
             pass.dksh.data() + header.control_size, header.code_size);
      DkShaderMaker maker;
      dkShaderMakerDefaults(&maker, code->block, offsets[i]);
      maker.control = pass.dksh.data();
      dkShaderInitialize(&shaders[i], &maker);
      if (!dkShaderIsValid(&shaders[i])) return false;
    }
    return true;
  }

  bool initialize(const std::string &directory, uint32_t w, uint32_t h) {
    if (!w || !h) return false;
    if (!lsfg::succeeded(lsfg::cache::read(directory, cache))) return false;
    if (!lsfg::succeeded(graph::build(config, cache.graph))) return false;
    lsfg::cache::describe(cache.header, cache.graph);
    std::vector<lsfg::cache::PassEntry> passes;
    std::vector<lsfg::cache::SlotEntry> slots;
    passes.reserve(cache.passes.size());
    for (const auto &pass : cache.passes) {
      auto entry = pass.entry;
      entry.slot_first = uint32_t(slots.size());
      passes.push_back(entry);
      slots.insert(slots.end(), pass.slots.begin(), pass.slots.end());
    }
    if (!lsfg::succeeded(lsfg::cache::validate(cache.header, passes, slots, cache.graph)))
      return false;
    if (!lsfg::succeeded(backend::schedule(cache.graph, schedule)))
      return false;
    if (!load_shaders())
      return false;
    return allocate(w, h);
  }

  bool allocate(uint32_t w, uint32_t h) {
    gpu().finish();
    images.clear();
    image_memory.reset();
    descriptor_memory.reset();
    uniform_memory.reset();
    width = height = 0;
    const backend::Request request{
        .config = config,
        .precision = use_fp16 ? lsfg::cache::Precision::low : lsfg::cache::Precision::high,
        .output = {w, h},
        .memory_budget_bytes = kImageBudgetBytes,
    };
    backend::Rejection why;
    if (!backend::accept(cache, request, plan, why))
      return false;
    if (plan.max_scratch_bytes_per_warp > ScratchBytes ||
        !lsfg::succeeded(backend::describe(cache.graph, descriptors)))
      return false;

    backend::Arena arena;
    std::vector<dk::ImageLayout> layouts(plan.images.size());
    std::vector<uint32_t> offsets;
    offsets.reserve(plan.images.size());
    generated_indices.fill(UINT32_MAX);
    generated_count = 0;
    for (unsigned i = 0; i < plan.images.size(); ++i) {
      const auto &image = plan.images[i];
      const DkImageFormat format =
          image.format == graph::Format::rgba8 ? DkImageFormat_RGBA8_Unorm :
          image.format == graph::Format::r8 ? DkImageFormat_R8_Unorm :
          DkImageFormat_RGBA16_Float;
      uint32_t flags = DkImageFlags_UsageLoadStore |
          (image.role == graph::ImageRole::history || image.role == graph::ImageRole::generated
               ? DkImageFlags_Usage2DEngine : 0u);
      // deko3d lays out 6..8 rows with one-gob tiles but describes the image with two,
      // which would reach into the next image of the pool: request OneGob explicitly.
      if (image.extent.height <= 8)
        flags |= DkImageFlags_CustomTileSize;
      dk::ImageLayoutMaker{gpu().device()}
          .setFormat(format)
          .setFlags(flags)
          .setTileSize(DkTileSize_OneGob)
          .setDimensions(image.extent.width, image.extent.height)
          .initialize(layouts[i]);
      offsets.push_back(arena.place(layouts[i].getSize(), layouts[i].getAlignment()));
      if (image.role == graph::ImageRole::generated &&
          generated_count < graph::max_generated_frames) {
        generated_indices[generated_count++] = i;
      }
    }
    if (arena.overflowed() || arena.block_size() > request.memory_budget_bytes ||
        generated_count != config.generated_frames)
      return false;

    image_memory = gpu().allocate(arena.block_size(), DkMemBlockFlags_GpuCached |
                                  DkMemBlockFlags_Image | DkMemBlockFlags_ZeroFillInit);
    descriptor_memory = gpu().allocate(
        uint64_t(descriptors.image_descriptors + kMaxDirectOutputs +
                 backend::sampler_descriptor_count) * sizeof(DkImageDescriptor));
    if (plan.uniform_buffers) {
      uniform_memory = gpu().allocate(
          uint64_t(kUniformRingSlots) * plan.uniform_buffers * backend::uniform_buffer_stride);
    }
    if (!image_memory || !descriptor_memory || (plan.uniform_buffers && !uniform_memory))
      return false;

    images.resize(plan.images.size());
    auto *table = static_cast<DkImageDescriptor *>(descriptor_memory->cpu());
    memset(table, 0, size_t(descriptors.image_descriptors + kMaxDirectOutputs) *
                         sizeof(DkImageDescriptor));
    for (unsigned i = 0; i < images.size(); ++i) {
      const auto &layout = descriptors.images[i];
      auto &image = images[i];
      image.image.initialize(layouts[i], image_memory->block, offsets[i]);
      image.width = plan.images[i].extent.width;
      image.height = plan.images[i].extent.height;
      const auto view = image.view();
      if (layout.sampled != backend::no_descriptor)
        dkImageDescriptorInitialize(&table[layout.sampled], &view, false, false);
      if (layout.storage != backend::no_descriptor)
        dkImageDescriptorInitialize(&table[layout.storage], &view, true, false);
    }
    auto *samplers = reinterpret_cast<DkSamplerDescriptor *>(
        table + descriptors.image_descriptors + kMaxDirectOutputs);
    for (unsigned i = 0; i < backend::sampler_descriptor_count; ++i) {
      DkSampler sampler;
      dkSamplerDefaults(&sampler);
      sampler.minFilter = sampler.magFilter = DkFilter_Linear;
      sampler.mipFilter = DkMipFilter_Linear;
      const bool edge = i == unsigned(graph::Sampler::edge) || i == backend::introduced_sampler;
      for (auto &wrap : sampler.wrapMode)
        wrap = edge ? DkWrapMode_ClampToEdge : DkWrapMode_ClampToBorder;
      if (i == unsigned(graph::Sampler::border_white))
        for (auto &component : sampler.borderColor) component.value_f = 1.0f;
      dkSamplerDescriptorInitialize(&samplers[i], &sampler);
    }
    if (uniform_memory) {
      auto *bytes = static_cast<uint8_t *>(uniform_memory->cpu());
      const uint32_t slot_stride = plan.uniform_buffers * backend::uniform_buffer_stride;
      for (uint32_t ring = 0; ring < kUniformRingSlots; ++ring) {
        for (unsigned i = 0; i < plan.uniform_buffers; ++i) {
          const auto constants = graph::constant_buffer(i, config);
          memcpy(bytes + ring * slot_stride + i * backend::uniform_buffer_stride,
                 &constants, sizeof(constants));
        }
      }
    }
    hazards.assign(images.size(), 0);
    direct_outputs.fill(nullptr);
    direct_ready = false;
    waves.assign(schedule.cycle, {});
    for (unsigned p = 0; p < schedule.cycle; ++p) {
      std::vector<backend::waves::Step> plain;
      if (!backend::waves::build(cache.graph, p, waves[p]) ||
          !backend::waves::same_result(cache.graph, p, waves[p]) ||
          !backend::waves::graph_order(cache.graph, p, plain) ||
          backend::waves::waits(waves[p]) > backend::waves::waits(plain)) {
        waves.clear();
        break;
      }
    }
    frame = warmup = uniform_ring_cursor = 0;
    width = w;
    height = h;
    return true;
  }

  void sync_direct_outputs(const std::array<std::shared_ptr<Image>, 3> &backbuffers) {
    bool same = direct_ready;
    for (unsigned i = 0; i < kMaxDirectOutputs; ++i)
      same = same && direct_outputs[i] == backbuffers[i].get();
    if (same) return;
    direct_ready = false;
    direct_outputs.fill(nullptr);
    const uint32_t primary_generated = generated_indices[0];
    if (generated_count == 0 || primary_generated >= descriptors.images.size() ||
        descriptors.images[primary_generated].sampled != backend::no_descriptor ||
        descriptors.images[primary_generated].storage == backend::no_descriptor)
      return;
    for (unsigned i = 0; i < kMaxDirectOutputs; ++i)
      if (!backbuffers[i] || backbuffers[i]->width != width || backbuffers[i]->height != height)
        return;
    gpu().finish();
    auto *table = static_cast<DkImageDescriptor *>(descriptor_memory->cpu());
    for (unsigned i = 0; i < kMaxDirectOutputs; ++i) {
      const auto view = backbuffers[i]->view();
      dkImageDescriptorInitialize(&table[descriptors.image_descriptors + i], &view, true, false);
      direct_outputs[i] = backbuffers[i].get();
    }
    direct_ready = true;
  }

  void update_uniform_slot(uint32_t ring_slot, const float *timestamps, uint32_t count) {
    if (!uniform_memory || !plan.uniform_buffers) return;
    auto *bytes = static_cast<uint8_t *>(uniform_memory->cpu());
    const uint32_t slot_offset = ring_slot * plan.uniform_buffers * backend::uniform_buffer_stride;
    const uint32_t n = std::min(count, config.generated_frames);
    for (uint32_t i = 0; i < n; ++i) {
      const uint32_t buf_idx = 1u + i;
      if (buf_idx >= plan.uniform_buffers) break;
      auto constants = graph::constant_buffer(buf_idx, config);
      if (timestamps)
        constants.timestamp = std::clamp(timestamps[i], 0.05f, 0.95f);
      memcpy(bytes + slot_offset + buf_idx * backend::uniform_buffer_stride,
             &constants, sizeof(constants));
    }
  }

  void emit_dispatch(DkCmdBuf commands, const backend::DispatchBinding &binding,
                     int direct_slot, uint32_t ring_slot) {
    std::array<DkResHandle, backend::max_texture_slots> textures{};
    std::array<DkResHandle, backend::max_storage_slots> storages{};
    unsigned texture_slots = 0, storage_slots = 0;
    const uint32_t primary_generated = generated_indices[0];
    for (unsigned i = 0; i < binding.texture_count; ++i) {
      const auto &texture = binding.textures[i];
      textures[texture.slot] = dkMakeTextureHandle(texture.descriptor, texture.sampler);
      texture_slots = std::max(texture_slots, texture.slot + 1);
    }
    for (unsigned i = 0; i < binding.storage_count; ++i) {
      const auto &storage = binding.storages[i];
      const unsigned descriptor = (direct_slot >= 0 && storage.image == primary_generated)
          ? descriptors.image_descriptors + unsigned(direct_slot)
          : storage.descriptor;
      storages[storage.slot] = dkMakeImageHandle(descriptor);
      storage_slots = std::max(storage_slots, storage.slot + 1);
    }
    const DkShader *shader = &shaders[binding.pass];
    dkCmdBufBindShaders(commands, DkStageFlag_Compute, &shader, 1);
    if (texture_slots)
      dkCmdBufBindTextures(commands, DkStage_Compute, 0, textures.data(), texture_slots);
    if (storage_slots)
      dkCmdBufBindImages(commands, DkStage_Compute, 0, storages.data(), storage_slots);
    if (binding.uniform_slot != backend::no_slot) {
      const uint32_t slot_offset =
          ring_slot * plan.uniform_buffers * backend::uniform_buffer_stride;
      dkCmdBufBindUniformBuffer(
          commands, DkStage_Compute, binding.uniform_slot,
          uniform_memory->gpu() + slot_offset +
              binding.uniform_buffer * backend::uniform_buffer_stride,
          backend::uniform_buffer_stride);
    }
    dkCmdBufDispatchCompute(commands, binding.groups_x, binding.groups_y, 1);
  }

  void reset_history() { warmup = 0; }

  GeneratedFrame generate(const Image &source,
                          const std::array<std::shared_ptr<Image>, 3> &backbuffers,
                          int slot, const float *timestamps, uint32_t requested_count) {
    if ((source.width != width || source.height != height) &&
        !allocate(source.width, source.height))
      return {};
    sync_direct_outputs(backbuffers);

    const bool ready_after = (warmup + 1u) > schedule.warmup_frames;
    const uint32_t active_stages =
        ready_after ? std::min(requested_count, config.generated_frames) : 0u;
    const int active_direct =
        (active_stages > 0u && direct_ready && slot >= 0 && slot < int(kMaxDirectOutputs) &&
         direct_outputs[unsigned(slot)] == &source)
            ? slot : -1;

    const uint32_t ring_slot = uniform_ring_cursor;
    uniform_ring_cursor = (uniform_ring_cursor + 1u) % kUniformRingSlots;
    if (active_stages > 0u)
      update_uniform_slot(ring_slot, timestamps, active_stages);

    const auto src = source.view();
    const auto dst = images[frame % graph::history_image_count].view();
    const DkImageRect rect{0, 0, 0, width, height, 1};
    const DkCmdBuf commands = gpu().commands();
    gpu().barrier(DkBarrier_Full, DkInvalidateFlags_Image);
    dkCmdBufBlitImage(commands, &src, &rect, &dst, &rect, 0, 0);
    dkCmdBufBindImageDescriptorSet(
        commands, descriptor_memory->gpu(),
        descriptors.image_descriptors + (direct_ready ? kMaxDirectOutputs : 0u));
    dkCmdBufBindSamplerDescriptorSet(
        commands,
        descriptor_memory->gpu() +
            (descriptors.image_descriptors + kMaxDirectOutputs) * sizeof(DkImageDescriptor),
        backend::sampler_descriptor_count);
    gpu().barrier(DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);

    if (frame < waves.size() && waves[frame].size() == cache.graph.dispatches.size()) {
      bool pending_wait = false;
      uint32_t pending_invalidate = 0;
      for (const auto &step : waves[frame]) {
        if (step.wait) {
          pending_wait = true;
          if (step.invalidate) pending_invalidate |= DkInvalidateFlags_Image;
        }
        // Always run stage 0 (prepass: mipmaps/alpha/beta) so temporal optical-flow history
        // stays coherent; skip generation stages above active_stages.
        if (cache.graph.dispatches[step.dispatch].stage > active_stages)
          continue;
        if (pending_wait) {
          gpu().barrier(DkBarrier_Primitives, pending_invalidate);
          pending_wait = false;
          pending_invalidate = 0;
        }
        backend::DispatchBinding binding;
        if (!lsfg::succeeded(backend::bind(cache, plan, descriptors, step.dispatch, frame, binding))) {
          width = height = 0;
          return {};
        }
        emit_dispatch(commands, binding, active_direct, ring_slot);
      }
    } else {
      std::fill(hazards.begin(), hazards.end(), 0);
      for (unsigned dispatch = 0; dispatch < cache.graph.dispatches.size(); ++dispatch) {
        if (cache.graph.dispatches[dispatch].stage > active_stages)
          continue;
        backend::DispatchBinding binding;
        if (!lsfg::succeeded(backend::bind(cache, plan, descriptors, dispatch, frame, binding))) {
          width = height = 0;
          return {};
        }
        bool barrier = false;
        uint32_t invalidate = 0;
        for (unsigned i = 0; i < binding.texture_count; ++i)
          if (hazards[binding.textures[i].image] & 2) {
            barrier = true;
            invalidate |= DkInvalidateFlags_Image;
          }
        for (unsigned i = 0; i < binding.storage_count; ++i)
          if (hazards[binding.storages[i].image]) barrier = true;
        if (barrier) {
          gpu().barrier(DkBarrier_Primitives, invalidate);
          std::fill(hazards.begin(), hazards.end(), 0);
        }
        for (unsigned i = 0; i < binding.texture_count; ++i) hazards[binding.textures[i].image] |= 1;
        for (unsigned i = 0; i < binding.storage_count; ++i) hazards[binding.storages[i].image] |= 2;
        emit_dispatch(commands, binding, active_direct, ring_slot);
      }
    }
    gpu().barrier(active_direct >= 0 ? DkBarrier_Full : DkBarrier_Primitives,
                  DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
    invalidate_native_state();

    GeneratedFrame result{};
    if (active_stages > 0u) {
      result.count = active_stages;
      result.source = &images[frame % graph::history_image_count];
      result.images[0] = active_direct >= 0
          ? direct_outputs[unsigned(active_direct)]
          : &images[generated_indices[0]];
      for (uint32_t i = 1u; i < active_stages; ++i)
        result.images[i] = &images[generated_indices[i]];
    }
    frame = (frame + 1u) % schedule.cycle;
    ++warmup;
    return result;
  }
};

struct PrepJob {
  std::string dll_path;
  std::string cache_root;
  bool performance = true;
  bool request_fp16 = false;
  std::atomic<bool> cancel{false};
  std::atomic<bool> done{false};
  std::string directory;
  bool used_fp16 = false;
  bool cancelled = false;
  bool ok = false;
};

void prep_worker_entry(void *arg) {
  auto *job = static_cast<PrepJob *>(arg);
  if (R_FAILED(svcSetThreadCoreMask(CUR_THREAD_HANDLE, -1, 0x7)))
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, 0, 0x7);

  try {
    if (job->cancel.load(std::memory_order_acquire)) {
      job->cancelled = true;
      job->done.store(true, std::memory_order_release);
      return;
    }

    FILE *file = fopen(job->dll_path.c_str(), "rb");
    if (!file) {
      job->done.store(true, std::memory_order_release);
      return;
    }
    std::vector<uint8_t> dll;
    bool read_ok = false;
    if (fseek(file, 0, SEEK_END) == 0) {
      const long size = ftell(file);
      if (size > 0 && size <= 256L * 1024 * 1024 && fseek(file, 0, SEEK_SET) == 0) {
        dll.resize(size_t(size));
        read_ok = fread(dll.data(), 1, dll.size(), file) == dll.size();
      }
    }
    fclose(file);
    if (!read_ok || job->cancel.load(std::memory_order_acquire)) {
      job->cancelled = job->cancel.load(std::memory_order_acquire);
      job->done.store(true, std::memory_order_release);
      return;
    }

    const auto digest = lsfg::sha256(dll);
    auto try_precision = [&](lsfg::shaders::Precision shader_prec,
                             lsfg::cache::Precision cache_prec,
                             std::string &out_dir) -> bool {
      lsfg::prepare::Options options;
      options.precision = shader_prec;
      options.graph.performance = job->performance;
      const auto key = lsfg::cache::cache_key({
          dll,
          lsfg::cache::extractor_version,
          lsfg::version::spirv_cross_revision,
          lsfg::version::uam_revision,
          options.translation.glsl_version,
          lsfg::cache::pack_options(cache_prec, options.graph),
          lsfg::cache::backend_abi_version,
      });
      out_dir = lsfg::cache::directory_for(job->cache_root, key);
      lsfg::cache::Loaded cached;
      if (lsfg::succeeded(lsfg::cache::read(out_dir, cached)) &&
          cached.header.dll_hash == digest &&
          cached.header.dll_size == dll.size() &&
          cached.header.shader_precision == uint32_t(cache_prec) &&
          lsfg::cache::pack_options(cache_prec, lsfg::cache::configuration(cached.header)) ==
              lsfg::cache::pack_options(cache_prec, options.graph)) {
        return true;
      }

      lsfg::prepare::Result prepared;
      auto status = lsfg::prepare::run(dll, options, prepared, [&](const auto &) {
        if (job->cancel.load(std::memory_order_acquire))
          throw std::runtime_error("cancelled");
        // Yield briefly so GS thread shader compiles are not starved on UAM.
        svcSleepThread(1000000ULL);
      });
      if (job->cancel.load(std::memory_order_acquire))
        return false;
      if (!lsfg::succeeded(status))
        return false;
      mkdir(DATA_ROOT "/lsfg", 0777);
      status = lsfg::cache::write(out_dir, prepared.contents);
      if (!lsfg::succeeded(status))
        return false;
      status = lsfg::cache::read(out_dir, cached);
      if (!lsfg::succeeded(status) || !lsfg::cache::same_modules(cached, prepared.contents))
        return false;
      return true;
    };

#ifdef __SWITCH2__
    if (job->request_fp16) {
      std::string fp16_dir;
      if (try_precision(lsfg::shaders::Precision::low, lsfg::cache::Precision::low, fp16_dir)) {
        job->directory = std::move(fp16_dir);
        job->used_fp16 = true;
        job->ok = true;
        job->done.store(true, std::memory_order_release);
        return;
      }
      if (job->cancel.load(std::memory_order_acquire)) {
        job->cancelled = true;
        job->done.store(true, std::memory_order_release);
        return;
      }
    }
#endif

    std::string fp32_dir;
    if (try_precision(lsfg::shaders::Precision::high, lsfg::cache::Precision::high, fp32_dir)) {
      job->directory = std::move(fp32_dir);
      job->used_fp16 = false;
      job->ok = true;
    } else {
      job->cancelled = job->cancel.load(std::memory_order_acquire);
    }
  } catch (...) {
    job->cancelled = job->cancel.load(std::memory_order_acquire);
  }
  job->done.store(true, std::memory_order_release);
}

struct ShaderCacheSlot {
  std::string directory;
  bool used_fp16 = false;
  bool failed = false;
};

constexpr uint32_t shader_slot_index(bool performance, bool fp16) {
  return (performance ? 1u : 0u) | (fp16 ? 2u : 0u);
}

std::unique_ptr<Session> s_session;
SwitchLSFGScheduler s_scheduler;
std::array<ShaderCacheSlot, 4> s_shader_cache{};
std::string s_shader_directory;
bool s_prepared_fp16 = false;
bool s_failed = false;
bool s_generated_last = false;

bool s_cur_enabled = false;
bool s_cur_performance = true;
bool s_cur_fp16 = false;
uint32_t s_cur_flow_denom = 4;
uint32_t s_cur_capacity = 1;
uint32_t s_cur_speed_state = 0;

Thread s_prep_thread{};
std::unique_ptr<PrepJob> s_prep_job;
bool s_prep_running = false;

void destroy_session() {
  if (s_session && gpu().device())
    gpu().finish();
  s_session.reset();
  s_generated_last = false;
}

void join_prep_thread() {
  if (!s_prep_running) return;
  if (s_prep_job)
    s_prep_job->cancel.store(true, std::memory_order_release);
  threadWaitForExit(&s_prep_thread);
  threadClose(&s_prep_thread);
  s_prep_job.reset();
  s_prep_running = false;
}

void start_prep_thread(bool performance, bool request_fp16) {
  if (s_prep_running) return;
  auto job = std::make_unique<PrepJob>();
  job->dll_path = SwitchLSFG_DllPath();
  job->cache_root = SwitchLSFG_DekoCacheRoot();
  job->performance = performance;
#ifdef __SWITCH2__
  job->request_fp16 = request_fp16;
#else
  job->request_fp16 = false;
#endif
  if (R_SUCCEEDED(threadCreate(&s_prep_thread, prep_worker_entry, job.get(), nullptr,
                               kPrepThreadStackBytes, 0x3B, -2))) {
    if (R_SUCCEEDED(threadStart(&s_prep_thread))) {
      s_prep_job = std::move(job);
      s_prep_running = true;
      return;
    }
    threadClose(&s_prep_thread);
  }
  s_shader_cache[shader_slot_index(performance, job->request_fp16)].failed = true;
}

uint32_t flow_denominator_for(float scale) {
#ifdef __SWITCH2__
  if (scale >= 1.0f) return 1u;
#endif
  return scale >= 0.5f ? 2u : 4u;
}

} // namespace

void lsfg_shutdown() {
  join_prep_thread();
  destroy_session();
  s_scheduler.Reset();
  for (auto &slot : s_shader_cache)
    slot = {};
  s_shader_directory.clear();
  s_prepared_fp16 = false;
  s_failed = false;
  s_cur_enabled = false;
  s_cur_performance = true;
  s_cur_fp16 = false;
  s_cur_flow_denom = 4;
  s_cur_capacity = 1;
  s_cur_speed_state = 0;
  SwitchLSFG_SetStatus(false, false, false);
}

void lsfg_prepare() {
  lsfg_shutdown();
  if (!SwitchLSFG_IsConfigured())
    SwitchLSFG_Configure(true);
  if (!SwitchLSFG_IsPrepared())
    return;

  const SwitchLSFGState state = SwitchLSFG_PollState();
  s_cur_performance = state.performance;
  s_cur_fp16 = state.fp16;
  s_cur_flow_denom = flow_denominator_for(state.flow_scale);
  SwitchLSFGSchedulerConfig sched_cfg;
  sched_cfg.mode = state.mode;
  sched_cfg.multiplier = state.multiplier;
  sched_cfg.targetFps = state.target_fps;
  sched_cfg.displayRefreshHz = SwitchLSFG_DisplayRefreshHz();
  s_cur_capacity = SwitchLSFGScheduler::RequiredGeneratedCapacity(sched_cfg);
  s_scheduler.Configure(sched_cfg);

  SwitchLSFG_SetStatus(true, false, false);
  // Pre-warm shaders in the background during boot so enabling LSFG in-game is instant.
  start_prep_thread(state.performance, state.fp16);
}

GeneratedFrame lsfg_generate(const Image &source,
                             const std::array<std::shared_ptr<Image>, 3> &backbuffers,
                             int slot) {
  const bool prepared = SwitchLSFG_IsPrepared();
  if (!prepared) {
    if (s_session) destroy_session();
    SwitchLSFG_SetStatus(false, false, false);
    return {};
  }

  const SwitchLSFGState state = SwitchLSFG_PollState();
  SwitchLSFGSchedulerConfig sched_cfg;
  sched_cfg.mode = state.mode;
  sched_cfg.multiplier = state.multiplier;
  sched_cfg.targetFps = state.target_fps;
  sched_cfg.displayRefreshHz = SwitchLSFG_DisplayRefreshHz();
  s_scheduler.Configure(sched_cfg);

  const uint32_t capacity = SwitchLSFGScheduler::RequiredGeneratedCapacity(sched_cfg);
  const uint32_t flow_denom = flow_denominator_for(state.flow_scale);
  const bool want_fp16 = state.fp16;
  const uint32_t shader_slot = shader_slot_index(state.performance, want_fp16);

  const bool shader_opts_changed =
      (state.performance != s_cur_performance) || (want_fp16 != s_cur_fp16);
  const bool config_changed =
      shader_opts_changed || (flow_denom != s_cur_flow_denom) ||
      (capacity != s_cur_capacity) || (state.enabled != s_cur_enabled);
  const bool speed_changed = (state.speed_control_state != s_cur_speed_state);

  if (config_changed || s_failed)
    destroy_session();
  if (config_changed) {
    s_scheduler.Reset();
    s_failed = false;
  }
  if (shader_opts_changed) {
    if (s_prep_running && s_prep_job &&
        (s_prep_job->performance != state.performance ||
         s_prep_job->request_fp16 != want_fp16)) {
      s_prep_job->cancel.store(true, std::memory_order_release);
    }
    s_shader_directory.clear();
    s_prepared_fp16 = false;
  }

  s_cur_enabled = state.enabled;
  s_cur_performance = state.performance;
  s_cur_fp16 = want_fp16;
  s_cur_flow_denom = flow_denom;
  s_cur_capacity = capacity;
  s_cur_speed_state = state.speed_control_state;

  if (state.reset_session || speed_changed) {
    s_scheduler.Reset();
    if (state.reset_session) {
      s_failed = false;
      s_shader_cache[shader_slot].failed = false;
    }
    if (s_session) s_session->reset_history();
  }

  if (s_prep_running && s_prep_job && s_prep_job->done.load(std::memory_order_acquire)) {
    threadWaitForExit(&s_prep_thread);
    threadClose(&s_prep_thread);
    auto finished = std::move(s_prep_job);
    s_prep_running = false;
    if (!finished->cancelled) {
      const uint32_t finished_slot =
          shader_slot_index(finished->performance, finished->request_fp16);
      if (finished->ok) {
        s_shader_cache[finished_slot].directory = std::move(finished->directory);
        s_shader_cache[finished_slot].used_fp16 = finished->used_fp16;
        s_shader_cache[finished_slot].failed = false;
      } else {
        s_shader_cache[finished_slot].failed = true;
      }
    }
  }

  if (s_shader_directory.empty() && !s_shader_cache[shader_slot].directory.empty()) {
    s_shader_directory = s_shader_cache[shader_slot].directory;
    s_prepared_fp16 = s_shader_cache[shader_slot].used_fp16;
  }

  if (!s_prep_running && s_shader_directory.empty() && !s_failed &&
      !s_shader_cache[shader_slot].failed && (state.enabled || prepared)) {
    start_prep_thread(state.performance, want_fp16);
  }

  if (state.enabled && s_shader_directory.empty() && s_shader_cache[shader_slot].failed)
    s_failed = true;

  const bool ui_preparing = state.enabled && s_shader_directory.empty() && s_prep_running;
  if (!state.enabled || s_failed) {
    s_generated_last = false;
    SwitchLSFG_SetStatus(!s_failed, false, ui_preparing);
    return {};
  }

  if (s_shader_directory.empty()) {
    s_generated_last = false;
    SwitchLSFG_SetStatus(true, false, s_prep_running);
    return {};
  }

  const bool generated_last = s_generated_last;
  s_generated_last = false;

  const SwitchLSFGFramePlan plan = s_scheduler.Evaluate(
      monotonic_sec(), state.active, true, state.speed_control_state, state.reset_session);

  if (!state.active || !plan.updateHistory) {
    if (s_session && plan.resetHistory)
      s_session->reset_history();
    SwitchLSFG_SetStatus(true, plan.highRatePassthrough, false);
    return {};
  }

  if (!s_session) {
    auto created = std::make_unique<Session>();
    created->config.performance = state.performance;
    created->config.flow_numerator = 1;
    created->config.flow_denominator = flow_denom;
    created->config.generated_frames = capacity;
    created->use_fp16 = s_prepared_fp16;
    if (!created->initialize(s_shader_directory, source.width, source.height)) {
      s_failed = true;
      SwitchLSFG_SetStatus(false, false, false);
      return {};
    }
    s_session = std::move(created);
  } else if (!generated_last || plan.resetHistory) {
    s_session->reset_history();
  }

  SwitchLSFG_SetStatus(true, plan.highRatePassthrough, false);
  const GeneratedFrame result = s_session->generate(
      source, backbuffers, slot,
      plan.count > 0u ? plan.timestamps.data() : nullptr, plan.count);
  if (!s_session->width) {
    s_failed = true;
    destroy_session();
    SwitchLSFG_SetStatus(false, false, false);
    return {};
  }
  s_generated_last = true;
  return result;
}

} // namespace nxdk

extern "C" int dk_lsfg_is_available(void) { return SwitchLSFG_IsAvailable() ? 1 : 0; }
extern "C" int dk_lsfg_is_enabled(void) { return SwitchLSFG_IsEnabled() ? 1 : 0; }
extern "C" int dk_lsfg_is_high_fps_passthrough(void) {
  return SwitchLSFG_IsHighRatePassthrough() ? 1 : 0;
}
extern "C" void dk_lsfg_request_enabled(int enabled) {
  SwitchLSFG_RequestEnabled(enabled != 0);
}
