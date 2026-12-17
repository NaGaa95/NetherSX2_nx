#include "dk_gpu.h"
#include "../saltynx.h"
#include <algorithm>

namespace nxdk {
Image *Gpu::backbuffer() {
  if (!m_swapchain) return nullptr;
  if (m_slot < 0) m_slot = m_queue.acquireImage(m_swapchain);
  if (m_slot < 0 || m_slot >= int(m_backbuffers.size())) return nullptr;
  return m_backbuffers[m_slot].get();
}

void Gpu::present() {
  Image *frame = backbuffer();
  if (!frame) return;
  const GeneratedFrame generated = lsfg_generate(*frame, m_backbuffers, m_slot);
  uint32_t presented_generated = 0;
  if (generated.count > 0 && generated.source) {
    m_swapchain.setSwapInterval(1);
    for (uint32_t i = 0; i < generated.count && i < generated.images.size(); ++i) {
      const Image *image = generated.images[i];
      if (!image) continue;
      if (i == 0 && image == frame) {
        image_written(frame);
        present_backbuffer();
      } else {
        present_image(*image);
      }
      ++presented_generated;
    }
    present_image(*generated.source);
    m_swapchain.setSwapInterval(m_swap_interval);
  } else {
    present_backbuffer();
  }
  saltynx_frame_count(1, 1u + presented_generated);
}

void Gpu::present_image(const Image &image) {
  Image *target = backbuffer();
  if (!target) return;
  const DkImageView source = image.view(), destination = target->view();
  const DkImageRect rect{0, 0, 0, image.width, image.height, 1};
  barrier(DkBarrier_Full, DkInvalidateFlags_Image);
  dkCmdBufBlitImage(commands(), &source, &rect, &destination, &rect, 0, 0);
  image_written(target);
  present_backbuffer();
}

void Gpu::present_backbuffer() {
  const int slot = m_slot;
  if (slot < 0) return;
  submit(!m_presented);
  m_queue.presentImage(m_swapchain, slot);
  m_presented = true;
  m_slot = -1;
}

void Gpu::set_swap_interval(int interval) {
  m_swap_interval = std::max(0, interval);
  if (m_swapchain) m_swapchain.setSwapInterval(m_swap_interval);
}
}
