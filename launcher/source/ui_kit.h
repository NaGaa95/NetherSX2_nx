#pragma once

#include <SDL2/SDL.h>

#include <functional>
#include <string>
#include <utility>
#include <vector>

// The look the launchers share: colours, icons, text, cards, tiles, rows and dialogs.
// Everything is in layout units (a 1280x720 page); text and icons keep the output's resolution.
namespace ui {

constexpr SDL_Color INK{244, 248, 252, 255};
constexpr SDL_Color SOFT{180, 197, 216, 255};
constexpr SDL_Color DISABLED{112, 128, 150, 255};
constexpr SDL_Color ON_INK{11, 20, 34, 255};
constexpr SDL_Color TILE{17, 29, 49, 240};
constexpr SDL_Color TILE_FOCUSED{27, 44, 72, 255};
constexpr SDL_Color TILE_SELECTED{41, 70, 101, 255};
constexpr SDL_Color POPUP{19, 32, 54, 255};
constexpr SDL_Color FAINT{255, 255, 255, 12};
constexpr SDL_Color BUTTON{255, 255, 255, 16};
constexpr SDL_Color ACCENT{61, 183, 235, 255};
constexpr SDL_Color BLUE{113, 201, 250, 255};
constexpr SDL_Color GREEN{122, 212, 165, 255};
constexpr SDL_Color ORANGE{235, 177, 108, 255};
constexpr SDL_Color VIOLET{200, 174, 250, 255};
constexpr SDL_Color RED{253, 161, 160, 255};
constexpr SDL_Color GOOD{120, 220, 120, 255};
constexpr SDL_Color WARNING{235, 125, 115, 255};
constexpr SDL_Color TILE_SWITCH{76, 189, 136, 255};
constexpr SDL_Color ROW_SWITCH{0, 139, 194, 255};
constexpr SDL_Color SWITCH_OFF{70, 87, 112, 255};

// Every page has a header, a panel below it and button hints at the bottom.
constexpr float HEADER_TOP = 34, HEADER_HEIGHT = 52, TOP = 100, FOOTER_HEIGHT = 64, ROW_HEIGHT = 50;
// At the sides. An upright page has less room.
float Margin();
// The settings' categories are to the left of the panel, only as icons on an upright page.
float RailWidth();
constexpr float RAIL_GAP = 20, RAIL_PITCH = 54;

enum class Icon {
  Play, Settings, Display, Sound, Pad, Network, System, Cup, Cheats, Exit, Frames, Delete, Disc, Info, Players, Back, Next,
  Check, Reset, Clock, Grid, Download, Star, Folder, Brush, Home, Edit, Image, Broom, Card, Usb, Plus, File, Save, Wrench, None
};

// What the launcher provides.
struct Host {
  SDL_Renderer *renderer = nullptr;
  std::function<void(float x, float y, const char *text, int size, SDL_Color color)> drawText;
  std::function<int(const char *text, int size)> textWidth;
  std::function<int(int size)> textHeight;
};

void Init(const Host &host);
void Shutdown();
// The page's size, and how many output pixels one of its units has. Also after changing the font.
void SetOutput(float width, float height, float scale);
void SetAnimations(bool enabled);
// Whether the last frame has something that still moves. Starts over with every frame.
bool Moving();
void BeginFrame();

inline SDL_FRect Rect(const SDL_Rect &rect) { return {(float)rect.x, (float)rect.y, (float)rect.w, (float)rect.h}; }
inline bool Contains(const SDL_FRect &rect, float x, float y) { return x >= rect.x && x < rect.x + rect.w && y >= rect.y && y < rect.y + rect.h; }

// Limits drawing to a box, within the one it's already limited to, until the end of the scope.
class Clip {
public:
  explicit Clip(const SDL_FRect &box);
  ~Clip();
  Clip(const Clip &) = delete;
  Clip &operator=(const Clip &) = delete;

private:
  SDL_Rect previous_{};
  bool clipped_;
};

void Fill(const SDL_FRect &rect, SDL_Color color);
void Round(const SDL_FRect &rect, float radius, SDL_Color color);
// Around what has the focus. What it surrounds is drawn over it.
void Ring(const SDL_FRect &rect, float radius);
void Panel(const SDL_FRect &rect, bool selected = false);
void Shadow(const SDL_FRect &rect, float radius);
// Centred on x, y.
void Symbol(Icon icon, float x, float y, float size, SDL_Color color);
// An image with rounded corners, cut off to fill the box or fitted into it.
void Picture(SDL_Texture *image, SDL_FRect rect, float radius, bool crop, bool bottomCorners = true);
// The same image out of focus, as a backdrop.
void Blurred(SDL_Texture *image, const SDL_FRect &rect, float radius, bool bottomCorners = true);
// An image of another shape than its box: whole, in the middle, over itself out of focus.
void Framed(SDL_Texture *image, const SDL_FRect &rect, float radius, float inset);

float TextWidth(const std::string &text, int size);
void Text(float x, float y, const std::string &text, int size, SDL_Color color);
// One line in the middle of the box's height. align: -1 left, 0 centre, 1 right. What doesn't fit is cut off, or scrolls past.
void Line(const SDL_FRect &box, const std::string &text, int size, SDL_Color color, int align = -1, bool scrolls = false, bool strong = false);
std::vector<std::string> Wrap(const std::string &text, float width, int size);
// Returns the height it took.
float Wrapped(float x, float y, float width, const std::string &text, int size, int maxLines, SDL_Color color, int align = -1);
float LineHeight(int size);

// A button of the controller.
float GlyphWidth(const std::string &button, float height);
void Glyph(const std::string &button, float x, float y, float height, SDL_Color face = INK, SDL_Color ink = ON_INK);
struct Hint {
  std::string button, label;
};
// The hints at the bottom right, on more lines when there are many. Returns their boxes, for touch.
std::vector<SDL_FRect> DrawHints(const std::vector<Hint> &hints, float left, float bottom);
void Switch(float right, float centerY, float height, bool on, bool enabled, SDL_Color color);
void Progress(const SDL_FRect &rect, double fraction);

void PageHeader(const std::string &title, const std::string &detail = {}, const std::string &context = {});
// The width a popup can have, up to the wanted one.
float PopupWidth(float wanted);
// Where a popup goes, in the middle of the screen.
SDL_FRect PopupRect(float width, float height);
// Darkens the page, draws an empty popup and returns its box.
SDL_FRect Popup(float width, float height);
// A button of a popup. A text colour other than INK is for what can't be undone.
void Button(const SDL_FRect &rect, const std::string &label, bool selected, SDL_Color color = INK, Icon icon = Icon::None);

struct Tile {
  Icon icon = Icon::None;
  SDL_Color color = INK;
  std::string label, detail;
  // -1: no switch.
  int on = -1;
};
void DrawTile(const SDL_FRect &rect, const Tile &tile, bool selected);
float PillWidth(const std::string &label);
void DrawPill(const SDL_FRect &rect, const Tile &tile, bool selected);

// A large card with a game's picture. The cover keeps its shape, over the background or over itself out of focus.
struct Card {
  SDL_Texture *background = nullptr;
  SDL_Texture *cover = nullptr;
  std::string caption, title, detail, missing;
  // The button on the card, or none.
  std::string action;
};
// Returns the picture's box. button gets the button's, for touch.
SDL_FRect DrawCard(const SDL_FRect &rect, const Card &card, bool selected, SDL_FRect *button = nullptr);

struct Row {
  enum Kind { Value, Opens, Stepped, Toggle };
  std::string label, value;
  Kind kind = Value;
  bool on = false;
  bool enabled = true;
  Icon icon = Icon::None;
  SDL_Color labelColor = INK;
  SDL_Color valueColor = SOFT;
};

// Rows in a panel, in groups that can have a title. It scrolls along with the selection.
class List {
public:
  struct Group {
    int first = 0;
    std::string title;
  };
  // Set before every use. With fill, the panel keeps its height when there are few rows.
  void Layout(const SDL_FRect &area, int count, std::vector<Group> groups = {}, bool fill = false);
  void Draw(int selection, const std::function<Row(int)> &row);
  // The row at a point, or -1.
  int Hit(float x, float y) const;
  // Which arrow of a stepped row is at x: -1, 1, or 0 for none.
  int HitArrow(const Row &row, float x) const;
  SDL_FRect RowRect(int index) const;
  const SDL_FRect &PanelRect() const { return panel_; }
  // Goes to the selection at once, when the page opens.
  void Reset() { scroll_ = -1; }

private:
  SDL_FRect ValueBox(const Row &row, const SDL_FRect &rect) const;
  SDL_FRect panel_{};
  std::vector<Group> groups_;
  std::vector<float> tops_;
  float content_ = 0, scroll_ = -1, target_ = 0;
  int count_ = 0;
};

struct Category {
  Icon icon;
  std::string label;
};
SDL_FRect CategoryRect(int index, int count);
void DrawCategories(const std::vector<Category> &categories, int selected, bool focused);

// The places of a library's games. Portrait covers (2:3) and icons on wide cards (4:3) never share a page: where the
// shape changes, a new page starts. Titles go below them.
class Grid {
public:
  struct Cell {
    int row = 0;
    SDL_FRect rect{};
  };
  // columns is how many covers fit side by side. Fewer of the wide cards do.
  void Layout(const SDL_FRect &area, const std::vector<bool> &wide, int columns, int rows, float titleHeight);
  const std::vector<Cell> &Cells() const { return cells_; }
  int PageOf(int index) const;
  // The first and one past the last game of the page that index is on.
  std::pair<int, int> PageRange(int index) const;
  // Where a direction (-1 left, 1 right, -2 up, 2 down) leads, or the same index at an edge.
  int Move(int index, int direction) const;
  int MovePage(int index, int direction) const;
  bool OnTopRow(int index) const;

private:
  int NearestInRow(int index, int row) const;
  std::vector<Cell> cells_;
  int rows_ = 1, rowCount_ = 0;
};

// The box closest to the selected one in a direction (-1 left, 1 right, -2 up, 2 down), or the selected one.
int Nearest(const std::vector<SDL_FRect> &rects, int selected, int direction);

} // namespace ui
