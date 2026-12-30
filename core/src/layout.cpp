#include "ld/core/layout.h"

#include <algorithm>
#include <cmath>

namespace ld::core {

Rect ComputePanelRect(const Rect& workArea, int numerator, int denominator) {
  Rect r;
  if (denominator <= 0 || numerator <= 0 || workArea.width <= 0 ||
      workArea.height <= 0) {
    return r;
  }
  r.width = workArea.width * numerator / denominator;
  r.height = workArea.height * numerator / denominator;
  r.x = workArea.x + (workArea.width - r.width) / 2;
  r.y = workArea.y + (workArea.height - r.height) / 2;
  return r;
}

Rect GridCell(const Rect& panel, int slot) {
  Rect cell;
  if (slot < 0 || slot >= GridCapacity() || panel.width <= 0 ||
      panel.height <= 0) {
    return cell;
  }
  const int col = slot % kGridColumns;
  const int row = slot / kGridColumns;
  cell.width = panel.width / kGridColumns;
  cell.height = panel.height / kGridRows;
  cell.x = panel.x + col * cell.width;
  cell.y = panel.y + row * cell.height;
  return cell;
}

PanelLayout LayoutApps(int width, int height, float scale, int count) {
  PanelLayout g;
  if (width <= 0 || height <= 0 || scale <= 0) return g;
  const auto px = [scale](float dip) { return static_cast<int>(std::round(dip * scale)); };
  g.header = std::min(px(60), height / 6);
  g.footer = std::min(px(38), height / 10);
  g.count = std::clamp(count, 0, GridCapacity());
  if (!g.count) return g;
  g.rows = (g.count + kGridColumns - 1) / kGridColumns;
  g.columns = (g.count + g.rows - 1) / g.rows;
  const int available = height - g.header - g.footer;
  const int cw = std::min((width - 2 * std::min(px(26), width / 24)) / g.columns,
                          px(g.columns < 5 ? 192.0f : 174.0f));
  const int ch = std::min((available - 2 * std::min(px(7), available / 32)) / g.rows,
                          std::min(px(166), cw));
  g.gap = std::min(px(7), ch / 19);
  g.bounds = {(width - cw * g.columns) / 2,
              g.header + (available - ch * g.rows) / 2,
              cw * g.columns, ch * g.rows};
  return g;
}

Rect PanelLayout::Card(int slot) const {
  if (slot < 0 || slot >= count || !columns || !rows) return {};
  const int row = slot / columns;
  const int n = std::min(columns, count - row * columns);
  const int w = bounds.width / columns, h = bounds.height / rows;
  return {bounds.x + (columns - n) * w / 2 + (slot % columns) * w + gap,
          bounds.y + row * h + gap, w - 2 * gap, h - 2 * gap};
}

int PanelLayout::Hit(int x, int y) const {
  for (int i = 0; i < count; ++i) {
    const auto c = Card(i);
    if (x >= c.x && x < c.x + c.width && y >= c.y && y < c.y + c.height) return i;
  }
  return -1;
}

ZoomLayout LayoutZoom(const Rect& panel, const Rect& icon) {
  ZoomLayout zoom{panel, panel.width * 0.5f, panel.height * 0.5f};
  if (panel.width <= 0 || panel.height <= 0 || icon.width <= 0 || icon.height <= 0)
    return zoom;
  const float x = icon.x + icon.width * 0.5f;
  const float y = icon.y + std::min(icon.height * 0.5f, icon.width * 0.40f);
  const float k = std::clamp(icon.width * 1.15f / panel.width, 0.075f, 0.24f);
  zoom.startScale = k;
  // Solve startCenter = pivot * (1-k) + panelCenter * k in local pixels.
  zoom.pivotX = (x - panel.x - k * panel.width * 0.5f) / (1 - k);
  zoom.pivotY = (y - panel.y - k * panel.height * 0.5f) / (1 - k);
  const int left = std::min(panel.x, static_cast<int>(std::floor(x - k * panel.width / 2)));
  const int top = std::min(panel.y, static_cast<int>(std::floor(y - k * panel.height / 2)));
  const int right = std::max(panel.x + panel.width,
      static_cast<int>(std::ceil(x + k * panel.width / 2)));
  const int bottom = std::max(panel.y + panel.height,
      static_cast<int>(std::ceil(y + k * panel.height / 2)));
  zoom.canvas = {left, top, right - left, bottom - top};
  return zoom;
}

bool NeedsScroll(int itemCount) { return itemCount > GridCapacity(); }

int PageCount(int itemCount) {
  if (itemCount <= 0) return 0;
  return (itemCount + GridCapacity() - 1) / GridCapacity();
}

}  // namespace ld::core
