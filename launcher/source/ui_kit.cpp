#include "ui_kit.h"

#include <SDL2/SDL_image.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <map>
#include <unordered_map>
#include <utility>

namespace ui {
namespace {

// 24 by 24 drawings, in the order of Icon.
constexpr const char *ICONS[] = {
  R"(<path d="M7 4.5v15l12-7.5z"/>)",
  R"(<path d="M4 7h9M17 7h3M4 12h3M11 12h9M4 17h11M19 17h1"/><circle cx="15" cy="7" r="2"/><circle cx="9" cy="12" r="2"/><circle cx="17" cy="17" r="2"/>)",
  R"(<rect x="3" y="4.5" width="18" height="12" rx="1.5"/><path d="M9 20.5h6M12 16.5v4"/>)",
  R"(<path d="M4 9.5v5h3.5L12 18.5v-13L7.5 9.5z"/><path d="M15.5 9a4 4 0 0 1 0 6M18 6.5a8 8 0 0 1 0 11"/>)",
  R"(<path d="M7.5 7h9a5 5 0 0 1 4.9 4.1l.6 4a2.6 2.6 0 0 1 -4.6 2L15.5 15h-7l-1.9 2.1a2.6 2.6 0 0 1 -4.6 -2l.6 -4A5 5 0 0 1 7.5 7z"/><path d="M8 9.8v3.4M6.3 11.5h3.4M15.4 10.6h.2M17.5 12.4h.2"/>)",
  R"(<path d="M3 9.5a13 13 0 0 1 18 0M6 13a8.6 8.6 0 0 1 12 0M9 16.4a4.4 4.4 0 0 1 6 0M11.9 19.6h.2"/>)",
  R"(<rect x="6.5" y="6.5" width="11" height="11" rx="1.5"/><path d="M9.5 3v3.5M14.5 3v3.5M9.5 17.5V21M14.5 17.5V21M3 9.5h3.5M3 14.5h3.5M17.5 9.5H21M17.5 14.5H21"/>)",
  R"(<path d="M7.5 4h9v5.5a4.5 4.5 0 0 1 -9 0z"/><path d="M7.5 5.5H4.2V7a3.3 3.3 0 0 0 3.4 3.3M16.5 5.5h3.3V7a3.3 3.3 0 0 1 -3.4 3.3M12 14v3.5M8.5 20.5h7M9.5 20.5c0 -2 1 -3 2.5 -3s2.5 1 2.5 3"/>)",
  R"(<path d="M5 19L15.5 8.5M14 4v3M18.5 8.5h3M17.8 5.2L19.6 3.4M18.2 12.2l1.6 1.6M9.8 5.8L8.4 4.4"/>)",
  R"(<path d="M13.5 4H6a1 1 0 0 0 -1 1v14a1 1 0 0 0 1 1h7.5M10 12h10.5M17 8.5l3.5 3.5l-3.5 3.5"/>)",
  R"(<rect x="3" y="7" width="12" height="11" rx="1.5"/><path d="M8 7V5.5A1.5 1.5 0 0 1 9.5 4h10A1.5 1.5 0 0 1 21 5.5v8a1.5 1.5 0 0 1 -1.5 1.5H15"/>)",
  R"(<path d="M4.5 6.5h15M9.5 6.5V4h5v2.5M6.5 6.5L7.5 20h9l1 -13.5M10.5 10.5v5.5M13.5 10.5v5.5"/>)",
  R"(<circle cx="12" cy="12" r="8.5"/><circle cx="12" cy="12" r="2.5"/><path d="M12 6.5a5.5 5.5 0 0 1 5.5 5.5"/>)",
  R"(<circle cx="12" cy="12" r="8.5"/><path d="M12 11v5M11.9 8h.2"/>)",
  R"(<circle cx="9" cy="8.5" r="3"/><path d="M3.5 19a5.5 5.5 0 0 1 11 0M15.5 5.8a3 3 0 0 1 0 5.4M17 14a5.5 5.5 0 0 1 3.5 5"/>)",
  R"(<path d="M15 5L8 12l7 7"/>)",
  R"(<path d="M9 5l7 7l-7 7"/>)",
  R"(<path d="M5 12.5l4.5 4.5L19 7.5"/>)",
  R"(<path d="M4.5 12a7.5 7.5 0 1 0 2.4 -5.5"/><path d="M4.5 4v4h4"/>)",
  R"(<circle cx="12" cy="12" r="8.5"/><path d="M12 7v5.2l3.5 2"/>)",
  R"(<rect x="4" y="5" width="4.5" height="4.5" rx="1"/><rect x="9.75" y="5" width="4.5" height="4.5" rx="1"/><rect x="15.5" y="5" width="4.5" height="4.5" rx="1"/><rect x="4" y="13.5" width="4.5" height="4.5" rx="1"/><rect x="9.75" y="13.5" width="4.5" height="4.5" rx="1"/><rect x="15.5" y="13.5" width="4.5" height="4.5" rx="1"/>)",
  R"(<path d="M12 4v10M8 10.5l4 4l4 -4M4.5 16v3a1 1 0 0 0 1 1h13a1 1 0 0 0 1 -1v-3"/>)",
  R"(<path d="M12 3.8l2.5 5.2l5.7 .8l-4.1 4l1 5.7l-5.1 -2.7l-5.1 2.7l1 -5.7l-4.1 -4l5.7 -.8z"/>)",
  R"(<path d="M3.5 6.5a1 1 0 0 1 1 -1h5l2 2.5h8a1 1 0 0 1 1 1v9a1 1 0 0 1 -1 1h-15a1 1 0 0 1 -1 -1z"/>)",
  R"(<path d="M14.5 4.5L19.5 9.5L11 18l-5 -5zM6 13c-2 .5 -2.5 3 -2.5 6.5c3.5 0 6 -.5 7.5 -1.5"/>)",
  R"(<path d="M4 11.5l8 -7l8 7M6 10v9.5h12V10M10 19.5V14h4v5.5"/>)",
  R"(<path d="M5 19l1 -4L16.5 4.5l3 3L9 18zM14 7l3 3"/>)",
  R"(<rect x="3.5" y="5" width="17" height="14" rx="1.5"/><circle cx="9" cy="10" r="1.6"/><path d="M5 17.5l4.5 -4l3 2.5l3 -3.5l4 4"/>)",
  R"(<path d="M14 4L11 12M7 12h9l1.5 7.5h-13zM9 19.5v-3M12.5 19.5v-3"/>)",
  R"(<path d="M6 3.5h8.5L18 7v13a1 1 0 0 1 -1 1H6a1 1 0 0 1 -1 -1V4.5a1 1 0 0 1 1 -1zM8.5 4v4M11.5 4v4"/>)",
  R"(<rect x="7" y="9" width="10" height="11.5" rx="1.5"/><path d="M9 9V4h6v5M10.9 6.5h.2M12.9 6.5h.2"/>)",
  R"(<path d="M12 5v14M5 12h14"/>)",
  R"(<path d="M7 3.5h7l4 4V20a1 1 0 0 1 -1 1H7a1 1 0 0 1 -1 -1V4.5a1 1 0 0 1 1 -1zM14 3.5V8h4"/>)",
  R"(<path d="M5 3h11l4 4v13a1 1 0 0 1 -1 1H5a1 1 0 0 1 -1 -1V4a1 1 0 0 1 1 -1z"/><path d="M8 3v5h7V3M7 21v-7h10v7"/>)",
  R"(<path d="M19.6 7.4a4.8 4.8 0 0 1 -6.3 6L7.6 19.1a1.9 1.9 0 0 1 -2.7 -2.7l5.7 -5.7a4.8 4.8 0 0 1 6 -6.3l-2.8 2.8l.5 2.5l2.5 .5z"/>)",
};
static_assert(std::size(ICONS) == (size_t)Icon::None);

constexpr int ROUND_SIZES[] = {32, 96};
constexpr float INSET = 10, HEADING = 34, GROUP_GAP = 14, ROW_PADDING = 16, ARROW = 34;
constexpr int ROW_TEXT = 20;

// An image out of focus, kept for as long as it's shown.
struct Blur {
  SDL_Texture *texture = nullptr;
  unsigned frame = 0;
};

struct Marquee {
  std::string text;
  Uint32 since = 0;
  unsigned frame = 0;
};

Host g_host;
float g_width = 1280, g_height = 720, g_scale = 1;
bool g_animations = true, g_moving = false;
unsigned g_frame = 0;
SDL_Texture *g_round[2] = {};
SDL_Texture *g_shrunk[3] = {};
std::map<std::pair<std::uintptr_t, int>, Blur> g_blurs;
std::map<std::pair<int, int>, SDL_Texture *> g_symbols;
std::map<std::pair<int, int>, Marquee> g_marquees;
std::unordered_map<std::string, std::vector<std::string>> g_wrapped;
std::unordered_map<std::string, std::string> g_shortened;

SDL_Texture *RoundTexture(float radius) {
  // Large circles have their own, so their edges stay sharp.
  const int index = radius * g_scale > ROUND_SIZES[0] * .6f;
  if (!g_round[index]) {
    const int size = ROUND_SIZES[index];
    const float center = (size - 1) * .5f;
    std::vector<Uint8> pixels((size_t)size * size * 4, 255);
    for (int y = 0; y < size; ++y) {
      for (int x = 0; x < size; ++x) {
        pixels[(y * size + x) * 4 + 3] = (Uint8)(255 * std::clamp(size * .5f - std::hypot(x - center, y - center), 0.f, 1.f));
      }
    }
    g_round[index] = SDL_CreateTexture(g_host.renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, size, size);
    if (g_round[index]) {
      SDL_UpdateTexture(g_round[index], nullptr, pixels.data(), size * 4);
      SDL_SetTextureBlendMode(g_round[index], SDL_BLENDMODE_BLEND);
      SDL_SetTextureScaleMode(g_round[index], SDL_ScaleModeLinear);
    }
  }
  return g_round[index];
}

// How far text that doesn't fit has scrolled. It rests at both ends.
float MarqueeOffset(const SDL_FRect &box, const std::string &text, float overflow) {
  Marquee &marquee = g_marquees[{(int)box.x, (int)box.y}];
  const Uint32 now = SDL_GetTicks();
  if (marquee.text != text) {
    marquee.text = text;
    marquee.since = now;
  }
  marquee.frame = g_frame;
  g_moving = true;
  constexpr float speed = 45, pause = .9f;
  const float travel = overflow / speed;
  const float phase = std::fmod((now - marquee.since) / 1000.f, 2 * (travel + pause));
  if (phase < pause) {
    return 0;
  }
  if (phase < pause + travel) {
    return (phase - pause) * speed;
  }
  return phase < 2 * pause + travel ? overflow : std::max(0.f, overflow - (phase - 2 * pause - travel) * speed);
}

// The start of text that doesn't fit, followed by dots.
const std::string &Shortened(const std::string &text, int size, float width) {
  const std::string key = std::to_string(size) + ":" + std::to_string((int)width) + ":" + text;
  if (auto found = g_shortened.find(key); found != g_shortened.end()) {
    return found->second;
  }
  std::vector<size_t> ends{0};
  for (size_t i = 1; i <= text.size(); ++i) {
    if (i == text.size() || ((unsigned char)text[i] & 0xc0) != 0x80) {
      ends.push_back(i);
    }
  }
  size_t low = 0, high = ends.size() - 1;
  while (low < high) {
    const size_t middle = (low + high + 1) / 2;
    if (g_host.textWidth((text.substr(0, ends[middle]) + "...").c_str(), size) <= width) {
      low = middle;
    } else {
      high = middle - 1;
    }
  }
  std::string shortened = text.substr(0, ends[low]);
  while (!shortened.empty() && shortened.back() == ' ') {
    shortened.pop_back();
  }
  if (g_shortened.size() > 256) {
    g_shortened.clear();
  }
  return g_shortened.emplace(key, shortened + "...").first->second;
}

} // namespace

void Init(const Host &host) { g_host = host; }

static bool Upright() { return g_width < g_height; }
float Margin() { return Upright() ? 32 : 60; }
float RailWidth() { return Upright() ? 60 : 262; }

static void ReleaseText() {
  g_marquees.clear();
  g_wrapped.clear();
  g_shortened.clear();
}

void Shutdown() {
  for (auto &[key, texture] : g_symbols) {
    SDL_DestroyTexture(texture);
  }
  g_symbols.clear();
  for (auto &[key, blur] : g_blurs) {
    SDL_DestroyTexture(blur.texture);
  }
  g_blurs.clear();
  for (SDL_Texture **texture : {&g_round[0], &g_round[1], &g_shrunk[0], &g_shrunk[1], &g_shrunk[2]}) {
    if (*texture) {
      SDL_DestroyTexture(std::exchange(*texture, nullptr));
    }
  }
  ReleaseText();
}

void SetOutput(float width, float height, float scale) {
  g_width = width;
  g_height = height;
  if (g_scale != scale) {
    for (auto &[key, texture] : g_symbols) {
      SDL_DestroyTexture(texture);
    }
    g_symbols.clear();
  }
  g_scale = scale;
  ReleaseText();
}

void SetAnimations(bool enabled) { g_animations = enabled; }
bool Moving() { return g_moving; }

void BeginFrame() {
  g_moving = false;
  for (auto it = g_blurs.begin(); it != g_blurs.end();) {
    if (g_frame - it->second.frame > 600) {
      SDL_DestroyTexture(it->second.texture);
      it = g_blurs.erase(it);
    } else {
      ++it;
    }
  }
  // Text that is no longer shown starts over the next time.
  for (auto it = g_marquees.begin(); it != g_marquees.end();) {
    it = it->second.frame == g_frame ? std::next(it) : g_marquees.erase(it);
  }
  ++g_frame;
}

Clip::Clip(const SDL_FRect &box) : clipped_(SDL_RenderIsClipEnabled(g_host.renderer)) {
  SDL_RenderGetClipRect(g_host.renderer, &previous_);
  const int x = (int)std::floor(box.x), y = (int)std::floor(box.y);
  SDL_Rect rect{x, y, (int)std::ceil(box.x + box.w) - x, (int)std::ceil(box.y + box.h) - y};
  if (clipped_ && !SDL_IntersectRect(&rect, &previous_, &rect)) {
    // An empty box would turn clipping off.
    rect = {-2, -2, 1, 1};
  }
  SDL_RenderSetClipRect(g_host.renderer, &rect);
}

Clip::~Clip() { SDL_RenderSetClipRect(g_host.renderer, clipped_ ? &previous_ : nullptr); }

void Fill(const SDL_FRect &rect, SDL_Color color) {
  SDL_SetRenderDrawColor(g_host.renderer, color.r, color.g, color.b, color.a);
  SDL_RenderFillRectF(g_host.renderer, &rect);
}

void Round(const SDL_FRect &rect, float radius, SDL_Color color) {
  if (rect.w <= 0 || rect.h <= 0 || !color.a) {
    return;
  }
  radius = std::clamp(radius, 0.f, std::min(rect.w, rect.h) * .5f);
  SDL_Texture *texture = radius < 1 ? nullptr : RoundTexture(radius);
  if (!texture) {
    Fill(rect, color);
    return;
  }
  const float xs[] = {rect.x, rect.x + radius, rect.x + rect.w - radius, rect.x + rect.w};
  const float ys[] = {rect.y, rect.y + radius, rect.y + rect.h - radius, rect.y + rect.h};
  constexpr float uv[] = {0, .5f, .5f, 1};
  SDL_Vertex vertices[16];
  int indices[54], count = 0;
  for (int row = 0; row < 4; ++row) {
    for (int column = 0; column < 4; ++column) {
      const int corner = row * 4 + column;
      vertices[corner] = {{xs[column], ys[row]}, color, {uv[column], uv[row]}};
      if (row < 3 && column < 3) {
        for (int vertex : {corner, corner + 1, corner + 5, corner, corner + 5, corner + 4}) {
          indices[count++] = vertex;
        }
      }
    }
  }
  SDL_RenderGeometry(g_host.renderer, texture, vertices, 16, indices, count);
}

void Ring(const SDL_FRect &rect, float radius) { Round({rect.x - 4, rect.y - 4, rect.w + 8, rect.h + 8}, radius + 4, INK); }

void Panel(const SDL_FRect &rect, bool selected) {
  const float radius = rect.h <= 60 ? rect.h / 2 : 22;
  if (selected) {
    Ring(rect, radius);
  }
  Round(rect, radius, selected ? TILE_FOCUSED : TILE);
}

void Shadow(const SDL_FRect &rect, float radius) { Round({rect.x - 5, rect.y - 1, rect.w + 10, rect.h + 14}, radius + 4, {0, 0, 0, 70}); }

void Symbol(Icon icon, float x, float y, float size, SDL_Color color) {
  if (icon == Icon::None) {
    return;
  }
  const int pixels = std::max(1, (int)std::lround(size * g_scale));
  auto [it, added] = g_symbols.try_emplace({(int)icon, pixels}, nullptr);
  if (added) {
    const std::string side = std::to_string(pixels);
    const std::string svg = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" + side + "\" height=\"" + side +
                            "\" viewBox=\"0 0 24 24\"><g fill=\"none\" stroke=\"#fff\" stroke-width=\"1.75\" stroke-linecap=\"round\" "
                            "stroke-linejoin=\"round\">" + ICONS[(int)icon] + "</g></svg>";
    SDL_Surface *drawing = IMG_Load_RW(SDL_RWFromConstMem(svg.data(), (int)svg.size()), 1);
    SDL_Surface *surface = drawing ? SDL_ConvertSurfaceFormat(drawing, SDL_PIXELFORMAT_RGBA32, 0) : nullptr;
    if (surface) {
      for (int row = 0; row < surface->h; ++row) {
        Uint8 *pixel = (Uint8 *)surface->pixels + row * surface->pitch;
        for (int column = 0; column < surface->w; ++column, pixel += 4) {
          pixel[0] = pixel[1] = pixel[2] = 255;
        }
      }
      it->second = SDL_CreateTextureFromSurface(g_host.renderer, surface);
    }
    SDL_FreeSurface(surface);
    SDL_FreeSurface(drawing);
    if (it->second) {
      SDL_SetTextureBlendMode(it->second, SDL_BLENDMODE_BLEND);
    }
  }
  if (!it->second) {
    return;
  }
  int width = 0, height = 0;
  SDL_QueryTexture(it->second, nullptr, nullptr, &width, &height);
  const float w = width / g_scale, h = height / g_scale;
  const SDL_FRect destination{x - w / 2, y - h / 2, w, h};
  SDL_SetTextureColorMod(it->second, color.r, color.g, color.b);
  SDL_SetTextureAlphaMod(it->second, color.a);
  SDL_RenderCopyF(g_host.renderer, it->second, nullptr, &destination);
}

void Picture(SDL_Texture *image, SDL_FRect rect, float radius, bool crop, bool bottomCorners) {
  int width = 0, height = 0;
  if (!image || SDL_QueryTexture(image, nullptr, nullptr, &width, &height) || width <= 0 || height <= 0 || rect.w <= 0 || rect.h <= 0) {
    return;
  }
  const float ratio = ((float)width / height) / (rect.w / rect.h);
  const bool fills = crop || std::abs(ratio - 1) <= .04f;
  if (!fills) {
    const float scale = std::min(rect.w / width, rect.h / height);
    rect = {rect.x + (rect.w - width * scale) * .5f, rect.y + (rect.h - height * scale) * .5f, width * scale, height * scale};
    radius = std::min(radius, 8.f);
  }
  const float uvWidth = fills ? std::min(1.f, 1 / ratio) : 1.f, uvHeight = fills ? std::min(1.f, ratio) : 1.f;
  constexpr int steps = 8;
  constexpr float fade = .5f;
  SDL_Color color{255, 255, 255, 255};
  SDL_GetTextureColorMod(image, &color.r, &color.g, &color.b);
  SDL_GetTextureAlphaMod(image, &color.a);
  std::array<SDL_Vertex, (steps + 1) * 8 + 1> vertices;
  std::array<int, (steps + 1) * 4 * 9> indices;
  auto vertex = [&](float x, float y, bool inside) {
    SDL_Vertex result{{x, y}, color, {}};
    result.color.a = inside ? color.a : 0;
    result.tex_coord.x = std::clamp((1 - uvWidth) / 2 + (x - rect.x) / rect.w * uvWidth, 0.f, 1.f);
    result.tex_coord.y = std::clamp((1 - uvHeight) / 2 + (y - rect.y) / rect.h * uvHeight, 0.f, 1.f);
    return result;
  };
  vertices[0] = vertex(rect.x + rect.w / 2, rect.y + rect.h / 2, true);
  int count = 0;
  for (int corner = 0; corner < 4; ++corner) {
    const bool right = corner == 1 || corner == 2, bottom = corner >= 2;
    const float r = bottom && !bottomCorners ? 0 : std::min(radius, std::min(rect.w, rect.h) / 2);
    const float cx = right ? rect.x + rect.w - r : rect.x + r, cy = bottom ? rect.y + rect.h - r : rect.y + r;
    for (int step = 0; step <= steps; ++step) {
      const float angle = (float)(M_PI * (1 + corner * .5 + step * .5 / steps));
      const float nx = std::cos(angle), ny = std::sin(angle);
      vertices[1 + count * 2] = vertex(cx + nx * (r - fade), cy + ny * (r - fade), true);
      vertices[2 + count * 2] = vertex(cx + nx * (r + fade), cy + ny * (r + fade), false);
      ++count;
    }
  }
  int index = 0;
  for (int i = 0; i < count; ++i) {
    const int a = 1 + i * 2, b = 1 + (i + 1) % count * 2;
    for (int v : {0, a, b, a, a + 1, b + 1, a, b + 1, b}) {
      indices[index++] = v;
    }
  }
  SDL_RenderGeometry(g_host.renderer, image, vertices.data(), count * 2 + 1, indices.data(), index);
}

static SDL_Texture *SmallTarget(int width, int height) {
  SDL_Texture *texture = SDL_CreateTexture(g_host.renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, width, height);
  if (texture) {
    SDL_SetTextureScaleMode(texture, SDL_ScaleModeLinear);
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
  }
  return texture;
}

// Shrinks an image step by step, then averages it with its neighbourhood at the smallest size.
static SDL_Texture *MakeBlur(SDL_Texture *image, const SDL_Rect &source) {
  constexpr int sizes[][2] = {{128, 72}, {64, 36}, {32, 18}};
  constexpr int count = (int)std::size(sizes);
  SDL_Texture *const result = SmallTarget(sizes[count - 1][0], sizes[count - 1][1]);
  if (!result) {
    return nullptr;
  }
  SDL_Texture *const previous = SDL_GetRenderTarget(g_host.renderer);
  float scaleX = 1, scaleY = 1;
  SDL_RenderGetScale(g_host.renderer, &scaleX, &scaleY);
  Uint8 alpha = 255;
  SDL_GetTextureAlphaMod(image, &alpha);
  SDL_SetTextureAlphaMod(image, 255);
  for (int i = 0; i <= count; ++i) {
    if (i < count && !g_shrunk[i]) {
      g_shrunk[i] = SmallTarget(sizes[i][0], sizes[i][1]);
    }
    SDL_SetRenderTarget(g_host.renderer, i < count ? g_shrunk[i] : result);
    SDL_RenderSetScale(g_host.renderer, 1, 1);
    SDL_RenderSetClipRect(g_host.renderer, nullptr);
    SDL_SetRenderDrawColor(g_host.renderer, 0, 0, 0, 0);
    SDL_RenderClear(g_host.renderer);
    if (i < count) {
      SDL_RenderCopy(g_host.renderer, i ? g_shrunk[i - 1] : image, i ? nullptr : &source, nullptr);
      continue;
    }
    constexpr int reach = 2;
    int taps = 0;
    for (int y = -reach; y <= reach; ++y) {
      for (int x = -reach; x <= reach; ++x) {
        // Larger than the target, so that each of them covers its edges.
        const SDL_FRect shifted{(x - reach) * 1.3f, (y - reach) * 1.3f, sizes[count - 1][0] + reach * 2.6f, sizes[count - 1][1] + reach * 2.6f};
        SDL_SetTextureAlphaMod(g_shrunk[i - 1], (Uint8)(255 / ++taps));
        SDL_RenderCopyF(g_host.renderer, g_shrunk[i - 1], nullptr, &shifted);
      }
    }
    SDL_SetTextureAlphaMod(g_shrunk[i - 1], 255);
  }
  SDL_SetTextureAlphaMod(image, alpha);
  SDL_SetRenderTarget(g_host.renderer, previous);
  SDL_RenderSetScale(g_host.renderer, scaleX, scaleY);
  SDL_SetTextureColorMod(result, 205, 205, 205);
  return result;
}

void Blurred(SDL_Texture *image, const SDL_FRect &rect, float radius, bool bottomCorners) {
  int width = 0, height = 0;
  if (!image || rect.w <= 0 || rect.h <= 0 || SDL_QueryTexture(image, nullptr, nullptr, &width, &height) || width <= 0 || height <= 0) {
    return;
  }
  // The number stays with the image: another one at the same address has its own.
  static std::uintptr_t number = 0;
  if (!SDL_GetTextureUserData(image)) {
    SDL_SetTextureUserData(image, reinterpret_cast<void *>(++number));
  }
  const std::pair<std::uintptr_t, int> key{reinterpret_cast<std::uintptr_t>(SDL_GetTextureUserData(image)), (int)std::lround(rect.w / rect.h * 20)};
  auto found = g_blurs.find(key);
  if (found == g_blurs.end()) {
    SDL_Rect source{0, 0, width, height};
    if (width * rect.h > height * rect.w) {
      source.w = std::max(1, (int)(height * rect.w / rect.h));
      source.x = (width - source.w) / 2;
    } else {
      source.h = std::max(1, (int)(width * rect.h / rect.w));
      source.y = (height - source.h) / 2;
    }
    found = g_blurs.emplace(key, Blur{MakeBlur(image, source), g_frame}).first;
  }
  found->second.frame = g_frame;
  if (found->second.texture) {
    Uint8 alpha = 255;
    SDL_GetTextureAlphaMod(image, &alpha);
    SDL_SetTextureAlphaMod(found->second.texture, alpha);
    Picture(found->second.texture, rect, radius, true, bottomCorners);
  }
}

void Framed(SDL_Texture *image, const SDL_FRect &rect, float radius, float inset) {
  int width = 0, height = 0;
  if (!image || SDL_QueryTexture(image, nullptr, nullptr, &width, &height) || width <= 0 || height <= 0) {
    return;
  }
  Blurred(image, rect, radius);
  const float scale = std::min((rect.w - inset * 2) / width, (rect.h - inset * 2) / height);
  const SDL_FRect picture{rect.x + (rect.w - width * scale) / 2, rect.y + (rect.h - height * scale) / 2, width * scale, height * scale};
  const float corner = std::min(radius, 10.f);
  Round({picture.x - 2, picture.y - 1, picture.w + 4, picture.h + 5}, corner + 2, {0, 0, 0, 80});
  Picture(image, picture, corner, true);
}

float TextWidth(const std::string &text, int size) { return text.empty() ? 0 : (float)g_host.textWidth(text.c_str(), size); }
float LineHeight(int size) { return (float)size + 8; }

void Text(float x, float y, const std::string &text, int size, SDL_Color color) {
  if (!text.empty()) {
    g_host.drawText(x, y, text.c_str(), size, color);
  }
}

void Line(const SDL_FRect &box, const std::string &text, int size, SDL_Color color, int align, bool scrolls, bool strong) {
  if (text.empty() || box.w <= 0) {
    return;
  }
  const float width = TextWidth(text, size), overflow = std::max(0.f, width - box.w);
  // A rounded-up width isn't worth cutting a letter for.
  const bool fits = overflow < 2, moves = !fits && scrolls && g_animations;
  const std::string &shown = fits || moves ? text : Shortened(text, size, box.w);
  const float x = moves ? box.x - MarqueeOffset(box, text, overflow) : fits ? box.x + (box.w - width) * (align + 1) / 2 : box.x;
  const float height = (float)g_host.textHeight(size), y = box.y + (box.h - height) / 2;
  // Only the width is limited: accents can reach above a low box.
  const Clip clip({box.x - 1, std::min(box.y, y) - 4, box.w + 2, std::max(box.h, height) + 8});
  Text(x, y, shown, size, color);
  if (strong) {
    // The system font comes in one weight.
    Text(x + .6f, y, shown, size, color);
  }
}

std::vector<std::string> Wrap(const std::string &text, float width, int size) {
  const std::string key = std::to_string(size) + ":" + std::to_string((int)width) + ":" + text;
  if (auto found = g_wrapped.find(key); found != g_wrapped.end()) {
    return found->second;
  }
  std::vector<std::string> lines;
  std::string line;
  // Where the line can be broken: after a space, or between two characters of a script without spaces.
  size_t broken = 0;
  for (size_t i = 0; i < text.size();) {
    const unsigned char lead = (unsigned char)text[i];
    size_t length = lead < 0x80 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
    length = std::min(length, text.size() - i);
    const std::string character = text.substr(i, length);
    i += length;
    if (character == "\n") {
      lines.push_back(std::exchange(line, {}));
      broken = 0;
      continue;
    }
    const bool dense = length >= 3 && lead >= 0xe3;
    if (dense && !line.empty()) {
      broken = line.size();
    }
    line += character;
    if (character == " ") {
      broken = line.size();
    } else if (TextWidth(line, size) > width && line.size() > length) {
      const size_t end = broken ? broken : line.size() - length;
      std::string rest = line.substr(end);
      line.resize(end);
      while (!line.empty() && line.back() == ' ') {
        line.pop_back();
      }
      lines.push_back(std::exchange(line, std::move(rest)));
      broken = 0;
    }
  }
  if (!line.empty()) {
    lines.push_back(std::move(line));
  }
  if (g_wrapped.size() > 64) {
    g_wrapped.clear();
  }
  return g_wrapped.emplace(key, std::move(lines)).first->second;
}

float Wrapped(float x, float y, float width, const std::string &text, int size, int maxLines, SDL_Color color, int align) {
  const auto lines = Wrap(text, width, size);
  const int count = std::min(maxLines, (int)lines.size());
  for (int i = 0; i < count; ++i) {
    const bool more = i + 1 == maxLines && count < (int)lines.size();
    Line({x, y + i * LineHeight(size), width, LineHeight(size)}, lines[i] + (more ? "..." : ""), size, color, align);
  }
  return count * LineHeight(size);
}

float GlyphWidth(const std::string &button, float height) {
  return button.size() > 1 ? std::max(height, std::ceil(TextWidth(button, (int)(height * .58f)) + height * .6f)) : height;
}

void Glyph(const std::string &button, float x, float y, float height, SDL_Color face, SDL_Color ink) {
  const float width = GlyphWidth(button, height);
  Round({x, y, width, height}, height / 2, face);
  Line({x, y, width, height}, button, (int)(height * .58f), ink, 0, false, true);
}

std::vector<SDL_FRect> DrawHints(const std::vector<Hint> &hints, float left, float bottom) {
  constexpr float glyph = 26, gap = 26, line = 32;
  constexpr int size = 18;
  std::vector<float> widths;
  std::vector<int> starts{0};
  float width = 0;
  for (size_t i = 0; i < hints.size(); ++i) {
    widths.push_back(GlyphWidth(hints[i].button, glyph) + (hints[i].label.empty() ? 0 : 10 + TextWidth(hints[i].label, size)));
    if (width && width + widths[i] > g_width - Margin() - left) {
      starts.push_back((int)i);
      width = 0;
    }
    width += widths[i] + gap;
  }
  starts.push_back((int)hints.size());
  std::vector<SDL_FRect> boxes;
  for (size_t row = 0; row + 1 < starts.size(); ++row) {
    const float y = bottom - glyph - (starts.size() - 2 - row) * line;
    float x = g_width - Margin() + gap;
    for (int i = starts[row]; i < starts[row + 1]; ++i) {
      x -= widths[i] + gap;
    }
    for (int i = starts[row]; i < starts[row + 1]; ++i) {
      const float button = GlyphWidth(hints[i].button, glyph);
      Glyph(hints[i].button, x, y, glyph);
      Line({x + button + 10, y - 1, widths[i] - button - 8, glyph}, hints[i].label, size, SOFT);
      boxes.push_back({x - 6, y - 10, widths[i] + 12, glyph + 20});
      x += widths[i] + gap;
    }
  }
  return boxes;
}

void Switch(float right, float centerY, float height, bool on, bool enabled, SDL_Color color) {
  const float width = std::round(height * 56 / 30), x = right - width, y = centerY - height / 2, knob = height - 8;
  SDL_Color track = on ? color : SWITCH_OFF;
  const Uint8 alpha = enabled ? 255 : 100;
  track.a = alpha;
  Round({x, y, width, height}, height / 2, track);
  Round({on ? right - 4 - knob : x + 4, y + 4, knob, knob}, knob / 2, {255, 255, 255, alpha});
}

void Progress(const SDL_FRect &rect, double fraction) {
  Round(rect, rect.h / 2, SWITCH_OFF);
  Round({rect.x, rect.y, std::max(rect.h, rect.w * (float)std::clamp(fraction, 0.0, 1.0)), rect.h}, rect.h / 2, ACCENT);
}

void PageHeader(const std::string &title, const std::string &detail, const std::string &context) {
  Round({Margin(), HEADER_TOP, HEADER_HEIGHT, HEADER_HEIGHT}, HEADER_HEIGHT / 2, TILE);
  Symbol(Icon::Back, Margin() + 25, HEADER_TOP + 26, 30, INK);
  const float contextWidth = context.empty() ? 0 : std::min(g_width / 3, TextWidth(context, 20)) + 24;
  const float x = Margin() + 70, room = g_width - Margin() - contextWidth - x;
  const float width = std::min(TextWidth(title, 32) + 2, detail.empty() ? room : room * .7f);
  Line({x, HEADER_TOP, width, HEADER_HEIGHT}, title, 32, INK, -1, true, true);
  Line({x + width + 16, HEADER_TOP + 5, room - width - 16, HEADER_HEIGHT - 5}, detail, 20, SOFT, -1, true);
  Line({g_width - Margin() - contextWidth, HEADER_TOP, contextWidth, HEADER_HEIGHT}, context, 20, SOFT, 1, true);
}

float PopupWidth(float wanted) { return std::min(wanted, g_width - Margin() * 2); }
SDL_FRect PopupRect(float width, float height) { return {std::round((g_width - width) / 2), std::round((g_height - height) / 2), width, height}; }

SDL_FRect Popup(float width, float height) {
  Fill({0, 0, g_width, g_height}, {0, 0, 0, 130});
  const SDL_FRect box = PopupRect(width, height);
  Shadow(box, 22);
  Round(box, 22, POPUP);
  return box;
}

void Button(const SDL_FRect &rect, const std::string &label, bool selected, SDL_Color color, Icon icon) {
  Round(rect, 14, selected ? INK : BUTTON);
  const float space = icon == Icon::None ? 0 : 34, width = std::min(TextWidth(label, 20) + 2, rect.w - 24 - space);
  const float x = std::round(rect.x + (rect.w - width - space) / 2);
  const SDL_Color ink = selected ? ON_INK : color;
  Symbol(icon, x + 13, rect.y + rect.h / 2, 26, ink);
  Line({x + space, rect.y, width, rect.h}, label, 20, ink, -1, selected);
}

void DrawTile(const SDL_FRect &rect, const Tile &tile, bool selected) {
  Panel(rect, selected);
  const SDL_FRect inner{rect.x + 22, rect.y + 22, rect.w - 44, rect.h - 44};
  Symbol(tile.icon, inner.x + 17, inner.y + 18, 44, tile.color);
  if (tile.on >= 0) {
    Switch(inner.x + inner.w, inner.y + 17, 34, tile.on != 0, true, TILE_SWITCH);
  }
  float bottom = inner.y + inner.h;
  if (!tile.detail.empty()) {
    Line({inner.x, bottom - 24, inner.w, 24}, tile.detail, 17, SOFT, -1, selected);
    bottom -= 26;
  }
  const auto lines = Wrap(tile.label, inner.w, 22);
  const int count = std::min(tile.detail.empty() ? 3 : 2, (int)lines.size());
  for (int i = 0; i < count; ++i) {
    Line({inner.x, bottom - (count - i) * 29, inner.w, 29}, lines[i], 22, INK, -1, false, true);
  }
}

float PillWidth(const std::string &label) { return std::ceil(TextWidth(label, 18)) + 68; }

void DrawPill(const SDL_FRect &rect, const Tile &tile, bool selected) {
  Panel(rect, selected);
  if (rect.w <= rect.h) {
    Symbol(tile.icon, rect.x + rect.w / 2, rect.y + rect.h / 2, 28, tile.color);
    return;
  }
  Symbol(tile.icon, rect.x + 32, rect.y + rect.h / 2, 26, tile.color);
  Line({rect.x + 50, rect.y, rect.w - 66, rect.h}, tile.label, 18, tile.color);
}

SDL_FRect DrawCard(const SDL_FRect &rect, const Card &card, bool selected, SDL_FRect *button) {
  constexpr float radius = 22;
  if (selected) {
    Ring(rect, radius);
  }
  Round(rect, radius, selected ? TILE_FOCUSED : TILE);
  const float strip = std::clamp(rect.h - rect.w * .5556f, 102.f, 136.f);
  const SDL_FRect picture{rect.x, rect.y, rect.w, rect.h - strip};
  if (card.background) {
    Picture(card.background, picture, radius, true, false);
  } else if (card.cover) {
    Blurred(card.cover, picture, radius, false);
  } else {
    Line(picture, card.missing, 30, SOFT, 0);
  }
  int width = 0, height = 0;
  if (card.cover && !SDL_QueryTexture(card.cover, nullptr, nullptr, &width, &height) && height > 0) {
    SDL_FRect cover{0, picture.y + 20, 0, picture.h - 40};
    cover.w = std::min(cover.h * width / height, picture.w * .6f);
    cover.h = cover.w * height / width;
    cover.y = picture.y + (picture.h - cover.h) / 2;
    cover.x = picture.x + picture.w - cover.w - 20;
    Round({cover.x - 3, cover.y - 1, cover.w + 6, cover.h + 8}, 16, {0, 0, 0, 90});
    Picture(card.cover, cover, 12, true);
  }

  const float middle = rect.y + rect.h - strip / 2;
  float right = rect.x + rect.w - 24;
  if (!card.action.empty()) {
    const float label = std::ceil(std::min(TextWidth(card.action, 19), 150.f)) + 1;
    const SDL_FRect box{right + 2 - label - 72, middle - 25, label + 72, 50};
    const SDL_Color ink = selected ? ON_INK : INK;
    Round(box, 25, selected ? INK : SDL_Color{41, 58, 86, 255});
    Glyph("A", box.x + 18, middle - 13, 26, ink, selected ? INK : ON_INK);
    Line({box.x + 53, box.y, label, box.h}, card.action, 19, ink);
    right = box.x - 12;
    if (button) {
      *button = box;
    }
  }
  const float x = rect.x + 24, room = right - x;
  const float shift = card.detail.empty() ? 12 : 0;
  Line({x, middle - 41 + shift, room, 24}, card.caption, 17, SOFT);
  Line({x, middle - 17 + shift, room, 33}, card.title, 25, INK, -1, true, true);
  Line({x, middle + 16, room, 24}, card.detail, 17, SOFT, -1, selected);
  return picture;
}

void List::Layout(const SDL_FRect &area, int count, std::vector<Group> groups, bool fill) {
  groups_ = std::move(groups);
  if (groups_.empty() || groups_[0].first != 0) {
    groups_.insert(groups_.begin(), Group{});
  }
  count_ = count;
  tops_.resize(count);
  float y = INSET;
  size_t group = 0;
  for (int i = 0; i < count; ++i) {
    if (group < groups_.size() && groups_[group].first == i) {
      y += (i ? GROUP_GAP : 0) + (groups_[group].title.empty() ? 0 : HEADING);
      ++group;
    }
    tops_[i] = y;
    y += ROW_HEIGHT;
  }
  content_ = y + INSET;
  panel_ = {area.x, area.y, area.w, fill ? area.h : std::min(area.h, content_)};
}

SDL_FRect List::RowRect(int index) const {
  const float top = index >= 0 && index < (int)tops_.size() ? tops_[index] : 0;
  return {panel_.x + 14, panel_.y + top - std::max(0.f, scroll_), panel_.w - 28, ROW_HEIGHT};
}

int List::Hit(float x, float y) const {
  for (int i = 0; i < count_ && y >= panel_.y && y < panel_.y + panel_.h; ++i) {
    if (Contains(RowRect(i), x, y)) {
      return i;
    }
  }
  return -1;
}

// The value of a row that left and right change, between its arrows.
SDL_FRect List::ValueBox(const Row &row, const SDL_FRect &rect) const {
  const float width = std::clamp(TextWidth(row.value, ROW_TEXT) + 2, 104.f, rect.w * .45f);
  return {rect.x + rect.w - 8 - ARROW - width, rect.y, width, rect.h};
}

int List::HitArrow(const Row &row, float x) const {
  if (row.kind != Row::Stepped) {
    return 0;
  }
  const SDL_FRect box = ValueBox(row, RowRect(0));
  return x >= box.x + box.w ? 1 : x >= box.x - ARROW && x < box.x ? -1 : 0;
}

void List::Draw(int selection, const std::function<Row(int)> &row) {
  auto startsGroup = [&](int i) { return std::any_of(groups_.begin(), groups_.end(), [&](const Group &group) { return group.first == i; }); };
  const float last = std::max(0.f, content_ - panel_.h);
  if (selection >= 0 && selection < count_) {
    const float above = startsGroup(selection) ? HEADING + INSET : ROW_HEIGHT * .7f;
    const float below = ROW_HEIGHT + (selection + 1 == count_ ? INSET : ROW_HEIGHT * .7f);
    const float high = tops_[selection] - above;
    target_ = std::clamp(target_, std::min(high, tops_[selection] + below - panel_.h), high);
  }
  target_ = std::clamp(target_, 0.f, last);
  if (scroll_ < 0 || !g_animations || std::abs(target_ - scroll_) < .5f) {
    scroll_ = target_;
  } else {
    scroll_ += (target_ - scroll_) * .35f;
    g_moving = true;
  }

  Round(panel_, 22, TILE);
  const Clip clip({panel_.x, panel_.y + 4, panel_.w, panel_.h - 8});
  for (size_t i = 0; i < groups_.size(); ++i) {
    const int begin = groups_[i].first, end = i + 1 < groups_.size() ? groups_[i + 1].first : count_;
    if (begin >= end) {
      continue;
    }
    const float title = groups_[i].title.empty() ? 0 : HEADING;
    const SDL_FRect first = RowRect(begin);
    Round({first.x, first.y - title, first.w, (end - begin) * ROW_HEIGHT + title}, 14, FAINT);
    Line({first.x + ROW_PADDING, first.y - title + 3, first.w - ROW_PADDING * 2, title}, groups_[i].title, 16, SOFT);
  }
  for (int i = 0; i < count_; ++i) {
    const SDL_FRect rect = RowRect(i);
    if (rect.y + rect.h < panel_.y || rect.y > panel_.y + panel_.h) {
      continue;
    }
    const Row item = row(i);
    const bool selected = i == selection;
    const float middle = rect.y + rect.h / 2;
    if (selected) {
      Round(rect, 14, INK);
    }
    const SDL_Color label = !item.enabled ? DISABLED : selected ? ON_INK : item.labelColor;
    const SDL_Color value = !item.enabled ? DISABLED : selected ? ON_INK : item.valueColor;
    float left = rect.x + ROW_PADDING, right = rect.x + rect.w - ROW_PADDING;
    if (item.icon != Icon::None) {
      Symbol(item.icon, left + 13, middle, 28, label);
      left += 38;
    }
    if (item.kind == Row::Toggle) {
      Switch(right, middle, 30, item.on, item.enabled, ROW_SWITCH);
      right -= 72;
    } else if (item.kind == Row::Stepped) {
      const SDL_FRect box = ValueBox(item, rect);
      Symbol(Icon::Back, box.x - ARROW / 2, middle, 22, value);
      Symbol(Icon::Next, box.x + box.w + ARROW / 2, middle, 22, value);
      Line(box, item.value, ROW_TEXT, selected || !item.enabled ? value : INK, 0, selected);
      right = box.x - ARROW - 8;
    } else if (item.kind == Row::Opens) {
      Symbol(Icon::Next, right - 7, middle, 22, value);
      right -= 24;
    }
    if (item.kind != Row::Toggle && item.kind != Row::Stepped && !item.value.empty()) {
      const float width = std::min(TextWidth(item.value, ROW_TEXT) + 2, rect.w * .55f);
      Line({right - width, rect.y, width, rect.h}, item.value, ROW_TEXT, value, 1, selected);
      right -= width + 20;
    }
    Line({left, rect.y, right - left, rect.h}, item.label, ROW_TEXT, label, -1, selected);
  }
  if (last > 0) {
    const float track = panel_.h - 28, thumb = std::max(24.f, track * panel_.h / content_);
    Round({panel_.x + panel_.w - 9, panel_.y + 14 + (track - thumb) * scroll_ / last, 4, thumb}, 2, ACCENT);
  }
}

SDL_FRect CategoryRect(int index, int count) {
  const float room = g_height - TOP - FOOTER_HEIGHT - 22 + 6;
  const float pitch = std::min(RAIL_PITCH, room / std::max(1, count));
  return {Margin(), TOP + index * pitch, RailWidth(), pitch - 6};
}

void DrawCategories(const std::vector<Category> &categories, int selected, bool focused) {
  constexpr SDL_Color colors[] = {BLUE, RED, GREEN, ORANGE, VIOLET};
  for (int i = 0; i < (int)categories.size(); ++i) {
    const SDL_FRect tile = CategoryRect(i, (int)categories.size());
    const bool current = i == selected, cursor = current && focused;
    Round(tile, 14, cursor ? INK : current ? TILE_SELECTED : TILE);
    const SDL_Color color = cursor ? ON_INK : colors[i % std::size(colors)];
    if (Upright()) {
      Symbol(categories[i].icon, tile.x + tile.w / 2, tile.y + tile.h / 2, 28, color);
      continue;
    }
    Symbol(categories[i].icon, tile.x + 29, tile.y + tile.h / 2, 28, color);
    const std::string &label = categories[i].label;
    const float x = tile.x + 55, width = tile.w - 67;
    const SDL_Color ink = cursor ? ON_INK : INK;
    int size = 19;
    while (size > 15 && TextWidth(label, size) > width) {
      --size;
    }
    const auto lines = Wrap(label, width, size);
    if (lines.size() < 2) {
      Line({x, tile.y, width, tile.h}, label, size, ink, -1, current);
      continue;
    }
    // A name that is too long for one line gets two.
    for (int line = 0; line < 2; ++line) {
      Line({x, tile.y + tile.h / 2 + (line - 1) * 20, width, 20}, lines[line], size, ink);
    }
  }
}

void Grid::Layout(const SDL_FRect &area, const std::vector<bool> &wide, int columns, int rows, float titleHeight) {
  constexpr float columnGap = 28, rowGap = 16;
  const int count = (int)wide.size();
  rows_ = std::max(1, rows);
  rowCount_ = 0;
  cells_.clear();
  for (int begin = 0; begin < count;) {
    const bool cards = wide[begin];
    const int end = (int)(std::find(wide.begin() + begin, wide.end(), !cards) - wide.begin());
    const int perRow = cards ? std::max(2, (int)std::lround(columns * 2 / 3.f)) : std::max(1, columns);
    const float shape = cards ? 3 / 4.f : 3 / 2.f;
    const float tallest = (area.h - (rows_ - 1) * rowGap) / rows_ - titleHeight;
    const float height = std::floor(std::min(std::max(60.f, tallest), (area.w - (perRow - 1) * columnGap) / perRow * shape));
    const float width = std::floor(height / shape);
    // What is left over a full row goes between its games, unless that would pull them apart.
    const float room = perRow > 1 ? (area.w - perRow * width - (perRow - 1) * columnGap) / (perRow - 1) : 0;
    const float gap = columnGap + std::clamp(room, 0.f, 24.f), pitch = height + titleHeight + rowGap;
    const float x = area.x + (area.w - perRow * width - (perRow - 1) * gap) / 2;
    const float y = area.y + std::max(0.f, (area.h + rowGap - rows_ * pitch) / 2);
    const int firstRow = (rowCount_ + rows_ - 1) / rows_ * rows_;
    for (int i = 0; i < end - begin; ++i) {
      const int row = i / perRow;
      cells_.push_back({firstRow + row, {x + i % perRow * (width + gap), y + row % rows_ * pitch, width, height}});
    }
    rowCount_ = firstRow + (end - begin + perRow - 1) / perRow;
    begin = end;
  }
}

int Grid::PageOf(int index) const { return index >= 0 && index < (int)cells_.size() ? cells_[index].row / rows_ : 0; }
bool Grid::OnTopRow(int index) const { return index < 0 || index >= (int)cells_.size() || cells_[index].row % rows_ == 0; }

std::pair<int, int> Grid::PageRange(int index) const {
  const int count = (int)cells_.size(), page = PageOf(index);
  int first = std::clamp(index, 0, std::max(0, count - 1)), last = first;
  while (first > 0 && PageOf(first - 1) == page) {
    --first;
  }
  while (last < count && PageOf(last) == page) {
    ++last;
  }
  return {first, last};
}

int Grid::NearestInRow(int index, int row) const {
  const float target = cells_[index].rect.x + cells_[index].rect.w / 2;
  int best = index;
  float distance = 1e9f;
  for (int i = 0; i < (int)cells_.size(); ++i) {
    const float away = std::abs(cells_[i].rect.x + cells_[i].rect.w / 2 - target);
    if (cells_[i].row == row && away < distance) {
      distance = away;
      best = i;
    }
  }
  return best;
}

int Grid::Move(int index, int direction) const {
  const int count = (int)cells_.size();
  if (index < 0 || index >= count) {
    return 0;
  }
  if (std::abs(direction) == 1) {
    return std::clamp(index + direction, 0, count - 1);
  }
  // The last page of a shape can end in empty rows.
  const int step = direction > 0 ? 1 : -1;
  for (int row = cells_[index].row + step; row >= 0 && row < rowCount_; row += step) {
    const int next = NearestInRow(index, row);
    if (next != index) {
      return next;
    }
  }
  return index;
}

int Grid::MovePage(int index, int direction) const {
  const int count = (int)cells_.size();
  if (index < 0 || index >= count) {
    return 0;
  }
  const int row = cells_[index].row, page = row / rows_;
  if (direction < 0 && page == 0) {
    return index;
  }
  if (direction > 0 && page == (rowCount_ - 1) / rows_) {
    return count - 1;
  }
  for (int target = std::min(row + direction * rows_, rowCount_ - 1); target >= (page + direction) * rows_; --target) {
    const int next = NearestInRow(index, target);
    if (next != index) {
      return next;
    }
  }
  return index;
}

int Nearest(const std::vector<SDL_FRect> &rects, int selected, int direction) {
  if (selected < 0 || selected >= (int)rects.size()) {
    return selected;
  }
  const SDL_FRect &origin = rects[selected];
  const bool vertical = std::abs(direction) == 2;
  int best = selected;
  float bestScore = 1e9f;
  for (int i = 0; i < (int)rects.size(); ++i) {
    const SDL_FRect &rect = rects[i];
    const float distance = vertical ? (direction > 0 ? rect.y - (origin.y + origin.h) : origin.y - (rect.y + rect.h))
                                    : (direction > 0 ? rect.x - (origin.x + origin.w) : origin.x - (rect.x + rect.w));
    if (i == selected || distance < -1) {
      continue;
    }
    // Boxes in the same row or column come before those off to a side.
    const float aside = vertical ? std::max({0.f, rect.x - (origin.x + origin.w), origin.x - (rect.x + rect.w)})
                                 : std::max({0.f, rect.y - (origin.y + origin.h), origin.y - (rect.y + rect.h)});
    const float offset = vertical ? std::abs(rect.x - origin.x) : std::abs(rect.y - origin.y);
    const float score = distance + (aside > 0 ? 2000 + aside * 4 : 0) + offset * .1f;
    if (score < bestScore) {
      bestScore = score;
      best = i;
    }
  }
  return best;
}

} // namespace ui
