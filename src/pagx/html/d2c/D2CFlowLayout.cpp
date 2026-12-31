/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2026 Tencent. All rights reserved.
//
//  Licensed under the Apache License, Version 2.0 (the "License"); you may not use this file
//  except in compliance with the License. You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
//  unless required by applicable law or agreed to in writing, software distributed under the
//  license is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <map>
#include <numeric>
#include <regex>
#include "pagx/html/d2c/D2CConverter.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/LayerTransformUtils.h"

namespace pagx::d2c {
namespace {
using Nodes = std::vector<D2CNode>;
using Groups = std::vector<std::vector<size_t>>;

void ToFlow(D2CNode& n) {
  n.flow = true;
  n.staticAnchor = false;
  n.nativeSizing = false;
  n.grow = 0;
  n.stretch = false;
  if (n.widthType == Sizing::Fill) n.widthType = Sizing::Fixed;
  if (n.heightType == Sizing::Fill) n.heightType = Sizing::Fixed;
}
Groups Split(const Nodes& nodes, bool row, size_t first, size_t endIndex, float tolerance) {
  auto start = [&](size_t i) { return row ? nodes[i].box.x : nodes[i].box.y; };
  auto end = [&](size_t i) { return row ? Right(nodes[i].box) : Bottom(nodes[i].box); };
  std::vector<size_t> order(endIndex - first);
  std::iota(order.begin(), order.end(), first);
  std::stable_sort(order.begin(), order.end(), [&](auto a, auto b) {
    return start(a) == start(b) ? nodes[a].z < nodes[b].z : start(a) < start(b);
  });
  Groups groups;
  float last = 0;
  for (auto i : order) {
    if (groups.empty() || start(i) >= last - tolerance) {
      groups.emplace_back();
      last = end(i);
    } else
      last = std::max(last, end(i));
    groups.back().push_back(i);
  }
  for (auto& g : groups)
    std::stable_sort(g.begin(), g.end(), [&](auto a, auto b) { return nodes[a].z < nodes[b].z; });
  return groups;
}
Groups Split(const Nodes& nodes, bool row) {
  return Split(nodes, row, 0, nodes.size(), 0.5f);
}
D2CNode* Background(Nodes& nodes) {
  if (nodes.empty()) return nullptr;
  auto& bg =
      *std::min_element(nodes.begin(), nodes.end(), [](auto& a, auto& b) { return a.z < b.z; });
  if (!bg.transform.empty() ||
      !(bg.kind == Kind::Shape || bg.kind == Kind::Placeholder ||
        (bg.kind == Kind::Box && bg.children.empty() && !bg.paint.empty())))
    return nullptr;
  for (auto& k : nodes)
    if (!Contains(bg.box, k.box, 1)) return nullptr;
  return &bg;
}
bool Mergeable(const D2CNode& n) {
  return (n.kind == Kind::Shape || n.kind == Kind::Box) && !n.paint.count("clip-path") &&
         n.opacity == 1 && n.blend.empty() && !n.svg && !n.inkBounds && n.component.empty();
}
Nodes GroupInset(Nodes nodes, float width) {
  Nodes out;
  for (size_t i = 0; i < nodes.size();) {
    size_t end = i + 1;
    float left = nodes[i].box.x;
    if (left > 0.5f)
      while (end < nodes.size() && std::abs(nodes[end].box.x - left) < 1) ++end;
    if (end == i + 1) {
      out.push_back(std::move(nodes[i++]));
      continue;
    }
    D2CNode c;
    c.name = "__content";
    c.flow = c.inferred = c.flowText = c.stretch = true;
    c.heightType = Sizing::Hug;
    c.box = {0, nodes[i].box.y, width, 0};
    c.marginTop = nodes[i].marginTop;
    c.layout.emplace();
    nodes[i].marginTop = 0;
    float right = 0;
    for (; i < end; ++i) {
      auto& k = nodes[i];
      right = std::max(right, Right(k.box));
      c.box.height += k.marginTop + k.box.height;
      k.marginLeft = 0;
      k.alignSelf.reset();
      c.children.push_back(std::move(k));
    }
    right = std::max(0.f, width - right);
    c.layout->padding.left = left;
    c.layout->padding.right = std::abs(right - left) > 1 ? right : left;
    out.push_back(std::move(c));
  }
  return out;
}
D2CNode Region(Nodes nodes);
Nodes Regions(Nodes nodes, const Groups& groups) {
  Nodes out;
  for (const auto& g : groups) {
    if (g.size() == 1) {
      auto& n = nodes[g.front()];
      ToFlow(n);
      out.push_back(std::move(n));
      continue;
    }
    Nodes subset;
    subset.reserve(g.size());
    for (auto i : g) subset.push_back(std::move(nodes[i]));
    out.push_back(Region(std::move(subset)));
  }
  return out;
}
void Column(D2CNode& w, Nodes nodes, const Groups& bands) {
  auto out = Regions(std::move(nodes), bands);
  float prev = 0;
  for (auto& k : out) {
    auto& b = k.box;
    k.alignSelf.reset();
    if (b.x > 1 && b.width < w.box.width * 0.95f &&
        std::abs(b.x + (b.width - w.box.width) / 2) < 2) {
      k.alignSelf = Alignment::Center;
      k.marginLeft = 0;
    } else
      k.marginLeft = b.x;
    k.marginTop = b.y - prev;
    prev = Bottom(b);
  }
  auto& l = w.layout.emplace();
  l.padding.bottom = std::max(0.f, w.box.height - prev);
  if (out.size() == 1 && out[0].marginTop > 0.5f &&
      std::abs(out[0].marginTop - l.padding.bottom) < 1) {
    l.justify = Arrangement::Center;
    out[0].marginTop = l.padding.bottom = 0;
  } else if (l.padding.bottom > 120 && l.padding.bottom > prev * 0.6f)
    l.padding.bottom = 0;
  w.children = GroupInset(std::move(out), w.box.width);
}
void Row(D2CNode& w, Nodes nodes, const Groups& groups) {
  w.children = Regions(std::move(nodes), groups);
  auto aligned = [&](float ratio) {
    float low = w.children.front().box.y + ratio * w.children.front().box.height, high = low;
    for (auto& k : w.children) {
      auto y = k.box.y + ratio * k.box.height;
      low = std::min(low, y);
      high = std::max(high, y);
    }
    return high - low < 1;
  };
  auto& l = w.layout.emplace();
  l.row = true;
  bool tops = aligned(0);
  if (!tops)
    l.align = aligned(0.5f) ? Alignment::Center : aligned(1) ? Alignment::End : Alignment::Start;
  std::vector<float> gaps;
  for (size_t i = 1; i < w.children.size(); ++i)
    gaps.push_back(w.children[i].box.x - Right(w.children[i - 1].box));
  auto mm = std::minmax_element(gaps.begin(), gaps.end());
  bool uniform = gaps.size() >= 2 && *mm.first >= -0.5f && *mm.second - *mm.first < 1;
  if (uniform) l.gap = std::max(0.f, gaps.front());
  float prev = 0;
  for (size_t i = 0; i < w.children.size(); ++i) {
    auto& k = w.children[i];
    k.alignSelf.reset();
    k.marginLeft = uniform && i > 0 ? 0 : k.box.x - prev;
    k.marginTop = l.align == Alignment::Start && !tops ? k.box.y : 0;
    prev = Right(k.box);
  }
  w.widthType = w.heightType = Sizing::Hug;
}
bool InputField(D2CNode& w, Nodes& nodes) {
  if (nodes.empty() || w.box.height < 28 || w.box.height > 64 || w.box.width < 3 * w.box.height)
    return false;
  for (auto& k : nodes)
    if (k.kind != Kind::Text && k.kind != Kind::Placeholder && k.kind != Kind::Shape) return false;
  // A rejected field may become a stacked region. Keep its paint order intact.
  auto columns = Split(nodes, true);
  if (columns.size() != nodes.size()) return false;
  auto& ph = nodes[columns.back().front()];
  static const std::regex placeholder(
      R"(^\s*(enter|input|type |search|select|choose|please|e\.g\.|请输入|请选择|输入|搜索|选择))",
      std::regex::icase);
  if (ph.kind != Kind::Text || ph.multiline || !std::regex_search(ph.plainText(), placeholder))
    return false;
  auto& l = w.layout.emplace();
  l.row = true;
  l.align = Alignment::Center;
  float prev = nodes[columns.front().front()].box.x;
  l.padding.left = l.padding.right = prev;
  for (const auto& column : columns) {
    auto& k = nodes[column.front()];
    ToFlow(k);
    k.alignSelf.reset();
    k.marginTop = 0;
    k.marginLeft = k.box.x - prev;
    prev = Right(k.box);
  }
  ph.kind = Kind::Input;
  ph.grow = true;
  ph.marginLeft = std::max(0.f, ph.marginLeft);
  static const std::regex email("e-?mail|邮箱", std::regex::icase);
  ph.email = std::regex_search(ph.plainText(), email);
  w.tag = "label";
  w.role = "field";
  w.semanticContext = true;
  for (const auto& column : columns)
    w.children.push_back(std::move(nodes[column.front()]));
  return true;
}
void GroupLocalRun(D2CNode& n);
D2CNode Region(Nodes nodes) {
  D2CNode w;
  w.name = "__band";
  w.flow = w.inferred = true;
  w.z = nodes.front().z;
  float x = nodes.front().box.x, y = nodes.front().box.y, right = Right(nodes.front().box),
        bottom = Bottom(nodes.front().box);
  for (auto& k : nodes) {
    x = std::min(x, k.box.x);
    y = std::min(y, k.box.y);
    right = std::max(right, Right(k.box));
    bottom = std::max(bottom, Bottom(k.box));
    w.z = std::min(w.z, k.z);
    w.flowText |= k.kind == Kind::Text || k.flowText;
  }
  w.box = {x, y, right - x, bottom - y};
  for (auto& k : nodes) {
    k.box.x -= x;
    k.box.y -= y;
  }
  auto bands = Split(nodes, false);
  if (bands.size() > 1) {
    Column(w, std::move(nodes), bands);
    w.widthType = w.heightType = Sizing::Hug;
    return w;
  }
  auto cols = Split(nodes, true);
  if (cols.size() > 1) {
    Row(w, std::move(nodes), cols);
    return w;
  }
  auto* bg = Background(nodes);
  if (!bg) {
    w.stacked = true;
    w.children = std::move(nodes);
    GroupLocalRun(w);
    return w;
  }
  auto at = bg - nodes.data();
  auto backdrop = std::move(*bg);
  nodes.erase(nodes.begin() + at);
  bool merge = Mergeable(backdrop);
  if (merge) w.paint = std::move(backdrop.paint);
  if (merge && InputField(w, nodes)) return w;
  bands = Split(nodes, false);
  Column(w, std::move(nodes), bands);
  if (!merge) {
    backdrop.flow = false;
    backdrop.backgroundLayer = true;
    backdrop.box.x = backdrop.box.y = 0;
    w.children.insert(w.children.begin(), std::move(backdrop));
  }
  return w;
}
bool GroupBoundedColumn(D2CNode& parent, HTMLD2CFrameReport& report);

std::string Infer(D2CNode& n, bool root, HTMLD2CFrameReport& report) {
  Nodes rest, under, over;
  size_t first = n.children.size();
  std::vector<bool> overflow;
  for (size_t i = 0; i < n.children.size(); ++i) {
    auto& k = n.children[i];
    k.z = i;
    if (!k.transform.empty()) return "transformed child";
    bool layer = (k.kind == Kind::Shape || k.kind == Kind::Placeholder) &&
                 !Contains({0, 0, n.box.width, n.box.height}, k.box, 1);
    overflow.push_back(layer);
    if (!layer) first = std::min(first, i);
    if (!layer && !root && Bottom(k.box) > n.box.height + 0.5f) return "content exceeds container";
  }
  if (first == n.children.size()) return "only overflowing graphics";
  // Moving an interleaved decoration after the flow must not bring it in front of a later item.
  for (size_t i = first + 1; i < n.children.size(); ++i)
    if (overflow[i]) {
      auto& a = n.children[i].box;
      for (size_t j = i + 1; j < n.children.size(); ++j)
        if (!overflow[j]) {
          auto& b = n.children[j].box;
          if (a.x < Right(b) && b.x < Right(a) && a.y < Bottom(b) && b.y < Bottom(a))
            return "interleaved overlapping decoration";
        }
    }
  for (auto& k : n.children)
    if (!overflow[k.z]) rest.push_back(std::move(k));
  auto bands = Split(rest, false);
  if (bands.size() == 1 && rest.size() > 1 && Split(rest, true).size() < 2 && !Background(rest)) {
    for (auto& k : rest) n.children[k.z] = std::move(k);
    if (GroupBoundedColumn(n, report)) return {};
    return "overlapping children";
  }
  for (auto& k : n.children)
    if (overflow[k.z]) (k.z < first ? under : over).push_back(std::move(k));
  Column(n, std::move(rest), bands);
  if (n.children.size() == 1) {
    auto& b = n.children.front();
    if (b.name == "__band" && b.layout && b.paint.empty() && std::abs(b.box.x) < 0.5f &&
        std::abs(b.marginTop) < 0.5f && std::abs(b.box.width - n.box.width) < 1 &&
        std::abs(b.box.height - n.box.height) < 1 && !b.alignSelf) {
      auto wrapper = std::move(b);
      n.layout = wrapper.layout;
      n.children = std::move(wrapper.children);
    }
  }
  n.children.insert(n.children.begin(), std::make_move_iterator(under.begin()),
                    std::make_move_iterator(under.end()));
  n.children.insert(n.children.end(), std::make_move_iterator(over.begin()),
                    std::make_move_iterator(over.end()));
  n.inferred = n.flowText = true;
  return {};
}
struct Run {
  size_t first = 0;
  size_t count = 0;
  bool row = false;
  Rect box = {};
  // Original indices in visual order, only for rows whose paint order differs.
  std::vector<size_t> columns = {};
  bool anchorRight = false;
};

bool LocalItem(const D2CNode& n, const Rect& viewport) {
  auto* l = n.source;
  if (n.partialLayerPaint || n.backgroundLayer || n.flow || n.staticAnchor || !n.children.empty() ||
      !n.transform.empty() || n.inkBounds || n.clip || !n.blend.empty() || n.box.isEmpty() ||
      !Contains(viewport, n.box) || n.paint.count("filter") || n.paint.count("backdrop-filter") ||
      n.paint.count("box-shadow") || n.paint.count("outline") ||
      (l && (!FlowItem(l) || l->mask || l->preserve3D || HasLayer3DTransform(l) ||
             !Translation(BuildLayerMatrix(l)) || !l->styles.empty() || !l->filters.empty())))
    return false;
  return n.kind == Kind::Placeholder || n.kind == Kind::Shape ||
         (n.kind == Kind::Text && !n.centeredText && !n.multiline && !n.wrap && n.maxLines == 0);
}

// An independently positioned strip may overlap a backdrop. It must keep the original contiguous
// paint order and may not draw other siblings into a partially intersecting hit rectangle.
Run FindRun(const Nodes& nodes, const Rect& viewport, bool row) {
  Run best;
  for (size_t i = 0; i < nodes.size();) {
    if (!LocalItem(nodes[i], viewport)) {
      ++i;
      continue;
    }
    auto box = nodes[i].box;
    auto mainStart = [row](const Rect& r) { return row ? r.x : r.y; };
    auto mainEnd = [row](const Rect& r) { return row ? Right(r) : Bottom(r); };
    auto crossStart = [row](const Rect& r) { return row ? r.y : r.x; };
    auto crossEnd = [row](const Rect& r) { return row ? Bottom(r) : Right(r); };
    float low = crossStart(box), high = crossEnd(box);
    bool text = nodes[i].kind == Kind::Text;
    std::map<float, size_t> columns;
    if (row) columns.emplace(box.x, i);
    bool reordered = false;
    size_t end = i + 1;
    for (; end < nodes.size() && LocalItem(nodes[end], viewport) &&
           nodes[end].sourceParent == nodes[i].sourceParent &&
           nodes[end].instances == nodes[i].instances;
         ++end) {
      const auto& next = nodes[end].box;
      if (std::max(low, crossStart(next)) >= std::min(high, crossEnd(next))) break;
      if (mainStart(next) < mainEnd(box)) {
        if (!row) break;
        // A column may fit in a gap. Check both neighbors before extending the run.
        auto after = columns.lower_bound(next.x);
        if ((after != columns.end() && Right(next) > after->first) ||
            (after != columns.begin() && Right(nodes[std::prev(after)->second].box) > next.x))
          break;
        reordered = true;
      }
      // Extremely small extents may round away at large coordinates. Never map
      // two source items to one visual column.
      if (row && !columns.emplace(next.x, end).second) break;
      low = std::max(low, crossStart(next));
      high = std::min(high, crossEnd(next));
      box = Rect::MakeLTRB(std::min(box.x, next.x), std::min(box.y, next.y),
                           std::max(Right(box), Right(next)), std::max(Bottom(box), Bottom(next)));
      text |= nodes[end].kind == Kind::Text;
    }
    if (text && end - i >= 2 && end - i > best.count) {
      bool isolated = true;
      float left = box.x, right = viewport.width - Right(box);
      for (size_t j = 0; j < nodes.size() && isolated; ++j) {
        if (j >= i && j < end) continue;
        auto& other = nodes[j];
        // A transformed sibling can stay out of flow without blocking a disjoint run.
        // Only use a projection when its painted extent is known.
        const auto& r = other.transformedBounds ? *other.transformedBounds : other.box;
        if (other.inkBounds || (!other.transform.empty() && !other.transformedBounds)) {
          isolated = false;
          break;
        }
        if (Bottom(r) <= box.y || Bottom(box) <= r.y) continue;
        if (Right(r) <= box.x) left = std::min(left, box.x - Right(r));
        else if (Right(box) <= r.x)
          right = std::min(right, r.x - Right(box));
        else
          isolated = other.transform.empty() && Contains(r, box) &&
                     (!reordered || j < i || (other.partialLayerPaint && other.passThrough));
      }
      if (isolated) {
        best = {i, end - i, row, box};
        if (reordered) {
          // Leave the larger free interval available for edits to the labels.
          best.anchorRight = left > right;
          for (const auto& column : columns) best.columns.push_back(column.second);
        }
      }
    }
    i = end;
  }
  return best;
}

D2CNode MakeRun(Nodes& nodes, const Run& run, Sizing size) {
  D2CNode group;
  group.tag = "div";
  group.passThrough = group.inferred = true;
  group.flowText = size == Sizing::Hug;
  group.fits = size == Sizing::Hug;
  group.box = run.box;
  group.widthType = group.heightType = size;
  group.layout.emplace().row = run.row;
  float cursor = 0;
  // Use the same serialized design coordinates as position:absolute. Reserve a text run's
  // measured advance separately from its editable ink so a shorter fallback font moves no peers.
  auto css = [](float v) { return static_cast<float>(std::round(100.0 * v) / 100.0); };
  for (size_t j = 0; j < run.count; ++j) {
    auto& item = nodes[run.columns.empty() ? run.first + j : run.columns[j]];
    group.flowText |= item.kind == Kind::Text || item.flowText;
    ToFlow(item);
    item.box.x = css(item.box.x) - css(group.box.x);
    item.box.y = css(item.box.y) - css(group.box.y);
    auto pos = run.row ? item.box.x : item.box.y;
    auto extent = run.row ? item.box.width : item.box.height;
    if (!run.columns.empty()) {
      // The measured advance includes the leading gap. Grid can reserve it directly,
      // without extra wrappers around editable text or changing the DOM order.
      group.layout->gridColumns.push_back(pos + css(extent) - cursor);
      item.gridColumn = j + 1;
    } else if (size == Sizing::Hug && item.kind == Kind::Text && j + 1 < run.count) {
      D2CNode cell;
      cell.tag = "div";
      cell.passThrough = cell.inferred = cell.flow = cell.flowText = true;
      cell.box = item.box;
      cell.widthType = cell.heightType = Sizing::Hug;
      cell.layout.emplace().row = run.row;
      cell.paint[run.row ? "min-width" : "min-height"] = Pixels(extent);
      item.box.x = item.box.y = 0;
      cell.children.push_back(std::move(item));
      item = std::move(cell);
    }
    item.marginLeft = item.box.x - (run.row ? cursor : 0);
    item.marginTop = item.box.y - (run.row ? 0 : cursor);
    cursor = pos + css(extent);
  }
  auto first = nodes.begin() + static_cast<ptrdiff_t>(run.first);
  group.children.insert(group.children.end(), std::make_move_iterator(first),
                        std::make_move_iterator(first + static_cast<ptrdiff_t>(run.count)));
  return group;
}

// A wrapping paragraph may share a column with an intact, independently sized list.
// Do not reinterpret layout within the list or move children between paint scopes.
bool ColumnItem(const D2CNode& n, const Rect& viewport) {
  auto* l = n.source;
  if (!l || !n.sourceParent || n.sourceParent == l || !FlowItem(l) || HasInteraction(l) || n.flow ||
      n.staticAnchor || n.partialLayerPaint || n.inkBounds || !n.transform.empty() ||
      !n.blend.empty() || n.clip || l->mask || !l->styles.empty() || !l->filters.empty() ||
      HasLayer3DTransform(l) || !Translation(BuildLayerMatrix(l)) || n.grow || n.stretch ||
      std::isfinite(l->percentWidth) || std::isfinite(l->percentHeight) || n.box.isEmpty() ||
      !Contains(viewport, n.box) || n.widthType == Sizing::Fill || n.heightType == Sizing::Fill)
    return false;
  if (n.kind == Kind::Text)
    return n.maxLines == 0 && !n.centeredText && !n.fixedHeight &&
           (!n.wrap || (n.fixedWidth && *n.fixedWidth <= viewport.width - n.box.x));
  return n.kind == Kind::Box && n.layout && !n.inferred && n.fits && !n.layout->wrap &&
         n.layout->gap >= 0 && n.widthType == Sizing::Fixed && n.flowText &&
         std::all_of(n.children.begin(), n.children.end(), [](const auto& c) {
           return c.flow && !c.inkBounds && c.transform.empty() && !c.staticAnchor;
         });
}

// A covering sibling can be a clipped backing group with a toolbar. Only descend through
// plain coordinate spaces. Treat the whole toolbar (including its padding) as an obstacle,
// even before the semantic pass assigns button tags.
bool LimitColumn(const D2CNode& n, Point offset, const Rect& content, bool behind, float& top,
                 float& bottom) {
  auto r = n.box;
  r.x += offset.x;
  r.y += offset.y;
  if (n.inkBounds || !n.transform.empty() || !n.blend.empty() || n.paint.count("filter") ||
      n.paint.count("backdrop-filter") || n.paint.count("outline") || n.paint.count("box-shadow"))
    return false;
  if (Right(r) <= content.x || r.x >= Right(content)) return true;
  if (Bottom(r) <= content.y) {
    top = std::max(top, Bottom(r));
    return true;
  }
  if (r.y >= Bottom(content)) {
    bottom = std::min(bottom, r.y);
    return true;
  }
  if (!behind || !Contains(r, content) || (n.source && HasInteraction(n.source))) return false;
  if (n.kind == Kind::Shape) {
    top = std::max(top, r.y);
    bottom = std::min(bottom, Bottom(r));
    return true;
  }
  if (n.kind != Kind::Box || n.layout || !n.paint.empty() || !n.clip) return false;
  for (const auto& child : n.children)
    if (!LimitColumn(child, {r.x, r.y}, content, true, top, bottom)) return false;
  return true;
}

bool GroupBoundedColumn(D2CNode& parent, HTMLD2CFrameReport& report) {
  auto& nodes = parent.children;
  Rect viewport = {0, 0, parent.box.width, parent.box.height};
  if (!parent.source || !std::isfinite(parent.source->height) ||
      Metadata(parent.source, "cocraft-height-size-type") == "hug" || viewport.isEmpty())
    return false;
  for (size_t i = 0; i + 1 < nodes.size(); ++i) {
    if (!ColumnItem(nodes[i], viewport)) continue;
    auto box = nodes[i].box;
    float left = box.x, right = Right(box);
    bool grows = false;
    size_t end = i + 1;
    for (; end < nodes.size(); ++end) {
      const auto& c = nodes[end];
      if (!ColumnItem(c, viewport) || c.sourceParent != nodes[i].sourceParent ||
          c.instances != nodes[i].instances || c.box.y < Bottom(box) ||
          std::max(left, c.box.x) >= std::min(right, Right(c.box)))
        break;
      grows |= nodes[end - 1].wrap;
      left = std::max(left, c.box.x);
      right = std::min(right, Right(c.box));
      box = Rect::MakeLTRB(std::min(box.x, c.box.x), box.y, std::max(Right(box), Right(c.box)),
                           Bottom(c.box));
    }
    if (!grows) continue;
    float top = 0, bottom = viewport.height;
    bool isolated = true;
    for (size_t j = 0; j < nodes.size() && isolated; ++j)
      if (j < i || j >= end) isolated = LimitColumn(nodes[j], {}, box, j < i, top, bottom);
    if (!isolated) continue;

    D2CNode column;
    column.tag = "div";
    column.passThrough = column.inferred = column.boundedColumn = true;
    column.fits = false;
    column.layout.emplace();
    column.box = {box.x, top, box.width, bottom - top};
    auto gap = [&](float length) {
      if (length <= 0) return;
      auto& spacer = column.children.emplace_back();
      spacer.kind = Kind::Slot;
      spacer.flow = spacer.passThrough = true;
      spacer.box.height = length;
    };
    float cursor = top;
    for (size_t j = i; j < end; ++j) {
      auto& item = nodes[j];
      gap(item.box.y - cursor);
      cursor = Bottom(item.box);
      item.flow = true;
      item.box.x -= box.x;
      item.marginLeft = item.box.x;
      item.box.y -= top;
      column.children.push_back(std::move(item));
    }
    gap(bottom - cursor);
    report.diagnostics.push_back(parent.name + ": bounded text column " + std::to_string(end - i) +
                                 " items, height " + Number(bottom - top));
    nodes[i] = std::move(column);
    nodes.erase(nodes.begin() + i + 1, nodes.begin() + end);
    return true;
  }
  return false;
}

void GroupLocalRun(D2CNode& n) {
  Rect viewport = {0, 0, n.box.width, n.box.height};
  auto run = FindRun(n.children, viewport, true);
  auto column = FindRun(n.children, viewport, false);
  if (column.count > run.count) run = column;
  if (!run.count) return;
  auto group = MakeRun(n.children, run, Sizing::Hug);
  if (run.anchorRight && n.widthType == Sizing::Fixed)
    group.layout->gridRightInset = n.box.width - Right(run.box);
  auto at = n.children.begin() + static_cast<ptrdiff_t>(run.first);
  *at = std::move(group);
  n.children.erase(at + 1, at + static_cast<ptrdiff_t>(run.count));
}

// Layout-frame is captured before the editor normalizes an in-flow transform. Older exports
// freeze both axes in the layer instead. A normal layoutPosition is the result of applying
// the declared constraints, so it cannot independently confirm those constraints.
std::optional<Rect> MeasuredFrame(const Layer* layer, const Rect& box) {
  const auto& data = Metadata(layer, "layout-frame");
  if (data.empty()) {
    if (!layer->includeInLayout && Metadata(layer, "stack-positioning") == "auto" &&
        std::isfinite(layer->left) && std::isfinite(layer->top))
      return box;
    return {};
  }
  const char* p = data.c_str();
  Rect frame = {};
  for (auto* value : {&frame.x, &frame.y, &frame.width, &frame.height}) {
    char* end = nullptr;
    *value = std::strtof(p, &end);
    if (end == p || !std::isfinite(*value)) return {};
    p = end + std::strspn(end, " \t\r\n");
    if (value != &frame.height) {
      if (*p == ',') ++p;
      else if (p == end) return {};
    }
  }
  if (*p || frame.isEmpty() || std::abs(frame.width - box.width) > 0.5f ||
      std::abs(frame.height - box.height) > 0.5f)
    return {};
  return frame;
}
}  // namespace

void Converter::reconcileLayout(D2CNode& n, const Expanded& ex, size_t first) {
  if (!staticLayout || !design || !n.layout || n.layout->wrap || !ex.layout ||
      n.children.size() - first != ex.children.size() || n.widthType == Sizing::Hug ||
      n.heightType == Sizing::Hug)
    return;
  auto& layout = *n.layout;
  const bool row = layout.row;
  auto start = [row](const Rect& r) { return row ? r.x : r.y; };
  auto length = [row](const Rect& r) { return row ? r.width : r.height; };
  auto& pad = layout.padding;
  auto leading = row ? pad.left : pad.top;
  auto trailing = length(n.box) - (row ? pad.right : pad.bottom);
  auto available = trailing - leading;
  auto near = [](float a, float b) { return std::abs(a - b) <= 0.5f; };
  struct Item {
    D2CNode* node;
    Rect frame;
    float grow;
    bool stretch;
  };
  std::vector<Item> items;
  float totalGrow = 0;
  float grownLength = 0;
  bool validSizes = true;
  for (size_t i = 0; i < ex.children.size(); ++i) {
    auto& k = n.children[first + i];
    if (!k.flow) continue;
    auto* l = ex.children[i].layer;
    if (k.kind == Kind::Slot || k.source != l || k.sourceParent != ex.layout ||
        k.instances != n.instances || k.inkBounds || !k.transform.empty() || l->mask ||
        !Translation(placement(l)) || HasLayer3DTransform(l) || k.box.isEmpty())
      return;
    auto frame = MeasuredFrame(l, k.box);
    if (!frame) return;
    bool fill = (row ? k.widthType : k.heightType) == Sizing::Fill;
    float grow = k.grow > 0 ? k.grow : (fill ? 1.f : 0.f);
    bool stretch = k.stretch || (row ? k.heightType : k.widthType) == Sizing::Fill;
    if (stretch) {
      validSizes &=
          row ? near(frame->y, pad.top) && near(frame->height, n.box.height - pad.top - pad.bottom)
              : near(frame->x, pad.left) && near(frame->width, n.box.width - pad.left - pad.right);
    }
    items.push_back({&k, *frame, grow, stretch});
    totalGrow += grow;
    if (grow > 0) grownLength += length(*frame);
    available -= length(*frame);
  }
  if (items.empty()) return;
  if (items.size() == 1) {
    const auto& only = items.front();
    if (only.node->source->includeInLayout || (only.grow == 0 && !only.stretch)) return;
  }
  auto count = static_cast<float>(items.size());
  // The emitter implements a negative declared gap with margins between flow items.
  auto gap = layout.gap;
  auto free = available - gap * (count - 1);
  if (totalGrow > 0) {
    auto unit = std::max(0.f, free + grownLength) / std::max(1.f, totalGrow);
    for (auto& item : items)
      if (item.grow > 0) validSizes &= near(length(item.frame), item.grow * unit);
  }

  // A stack may serialize frozen children in paint order. Reverse only the measurement
  // view of a strictly disjoint run. The DOM retains paint order, including overlays.
  bool reverse = items.size() > 1 && gap >= 0 && free >= 0;
  for (size_t i = 1; i < items.size() && reverse; ++i) {
    const auto& frame = items[i].frame;
    reverse = start(frame) + length(frame) <= start(items[i - 1].frame) + 0.01f;
  }
  if (reverse) std::reverse(items.begin(), items.end());
  auto cursor = leading;
  switch (layout.justify) {
    case Arrangement::Start:
      break;
    case Arrangement::End:
      cursor += free;
      break;
    case Arrangement::Center:
      cursor += free / 2;
      break;
    case Arrangement::SpaceBetween:
      if (items.size() > 1) gap += std::max(0.f, free) / (count - 1);
      break;
    case Arrangement::SpaceAround:
      cursor += free / (2 * count);
      gap += std::max(0.f, free) / count;
      break;
    case Arrangement::SpaceEvenly:
      cursor += free / (count + 1);
      gap += std::max(0.f, free) / (count + 1);
      break;
  }

  bool matches = validSizes;
  auto& head = items.front().frame;
  auto measured = items.size() > 1 ? start(items[1].frame) - start(head) - length(head) : -1.f;
  auto compact = leading;
  bool uniform = validSizes && totalGrow == 0 && measured >= 0;
  for (auto& item : items) {
    auto& frame = item.frame;
    matches &= near(start(frame), cursor);
    uniform &= near(start(frame), compact);
    cursor += length(frame) + gap;
    compact += length(frame) + measured;
  }
  uniform &= compact - measured <= trailing + 0.5f;
  layout.reverse = reverse && (matches || uniform);
  if (!matches && uniform) {
    layout.justify = Arrangement::Start;
    layout.gap = measured;
  }
  bool aligned = true;
  for (auto& item : items) {
    auto& child = *item.node;
    if (!matches) {
      child.box = item.frame;
      if (child.kind == Kind::Text && !child.fixedWidth && child.widthType == Sizing::Fixed)
        child.fixedWidth = child.box.width;
      if (!uniform) {
        child.flow = false;
        continue;
      }
    }
    if (item.stretch) continue;
    // Cross-axis alignment is independent of main-axis spacing. A right-aligned toolbar
    // can still have a small centered icon, even when its title consumes the full height.
    auto cross = row ? item.frame.y - pad.top : item.frame.x - pad.left;
    auto room = row ? n.box.height - pad.top - pad.bottom - item.frame.height
                    : n.box.width - pad.left - pad.right - item.frame.width;
    auto align = child.alignSelf.value_or(layout.align);
    auto expected = align == Alignment::Center ? room / 2 : align == Alignment::End ? room : 0;
    if (near(cross, expected)) continue;
    aligned = false;
    if (near(cross, room / 2)) child.alignSelf = Alignment::Center;
    else if (near(cross, room)) child.alignSelf = Alignment::End;
    else {
      child.alignSelf = Alignment::Start;
      (row ? child.marginTop : child.marginLeft) = cross;
    }
  }
  if (layout.reverse)
    diagnostics->diagnostics.push_back(n.source->id + ": restored reversed stack");
  if (matches && aligned) return;
  auto reason = matches ? ": recovered cross-axis alignment"
                : uniform ? ": recovered measured layout gap"
                          : ": retained measured item positions";
  diagnostics->diagnostics.push_back(n.source->id + reason);
}

// A painted host already has its own background and foreground. Plan only the intervening
// siblings, without folding a background, guessing alignment or changing the paint order.
std::string Converter::flowPaintedContent(D2CNode& n, const Expanded& ex, size_t first,
                                          size_t end) {
  auto& nodes = n.children;
  auto translated = [&](const Layer* layer) {
    return !HasLayer3DTransform(layer) && !layer->preserve3D && Translation(placement(layer));
  };
  if (ex.children.size() != end - first || n.source->mask || !translated(n.source))
    return "ambiguous painted content bounds";
  const Node* parent = nullptr;
  bool intrinsic = false;
  Rect viewport = {0, 0, n.box.width, n.box.height};
  for (size_t i = 0; i < nodes.size(); ++i) {
    const auto& k = nodes[i];
    if (i < first || i >= end) {
      if ((!k.backgroundLayer && k.kind != Kind::Shape) || !k.partialLayerPaint ||
          !k.transform.empty() || k.inkBounds)
        return "non-decorative paint phase";
      continue;
    }
    auto* layer = ex.children[i - first].layer;
    auto owner = sourceParents.find(layer);
    if (owner == sourceParents.end() || !owner->second || owner->second == layer ||
        (parent && owner->second != parent) || k.instances != n.instances ||
        (k.source != layer && k.componentSource != layer))
      return "different content scopes";
    parent = owner->second;
    if (!FlowItem(layer) || k.flow || k.staticAnchor) return "explicit positioning";
    if (layer->mask || !translated(layer) || !k.transform.empty() || k.inkBounds)
      return "masked or transformed child";
    if (k.box.isEmpty() || !Contains(viewport, k.box, 0.01f)) return "content exceeds container";
    intrinsic |= k.centeredText || k.maxLines > 0 || (k.kind == Kind::Text && !k.fixedHeight);
  }

  // An isolated run can still be grouped at its original paint index. Paint phases are
  // never candidates for the run, even when a foreground rule looks like a small icon.
  auto local = [&](const char* reason) {
    GroupLocalRun(n);
    return reason;
  };
  if (intrinsic) return local("intrinsic text size");
  auto bands = Split(nodes, false, first, end, 0.01f);
  std::vector<Run> rows;
  size_t next = first;
  bool reordered = false;
  for (auto& band : bands) {
    std::stable_sort(band.begin(), band.end(),
                     [&](auto a, auto b) { return nodes[a].box.x < nodes[b].box.x; });
    const auto& start = nodes[band.front()].box;
    float top = start.y, bottom = Bottom(start), right = start.x;
    for (auto i : band) {
      reordered |= i != next++;
      const auto& box = nodes[i].box;
      if (box.x < right - 0.01f) return local("overlapping children");
      top = std::min(top, box.y);
      bottom = std::max(bottom, Bottom(box));
      right = Right(box);
    }
    rows.push_back({band.front(), band.size(), true, Rect::MakeLTRB(start.x, top, right, bottom)});
  }
  if (reordered && rows.size() != end - first) return "interleaved content rows";

  // No mutations before this point. Keep the design margins, including asymmetric insets.
  // The paint bounds are fixed, so text must not stretch the enclosing panel.
  n.layout.emplace();
  n.inferred = true;
  n.fits = false;
  size_t dest = first;
  float bottom = 0;
  for (const auto& row : rows) {
    // Assign disjoint rows without moving DOM nodes or using CSS order. In particular a
    // backdrop-filter must still sample exactly the same preceding siblings.
    if (!reordered) {
      if (row.count > 1) nodes[dest] = MakeRun(nodes, row, Sizing::Fixed);
      else if (dest != row.first)
        nodes[dest] = std::move(nodes[row.first]);
    }
    auto& item = nodes[reordered ? row.first : dest];
    ++dest;
    ToFlow(item);
    item.marginTop = item.box.y - bottom;
    item.marginLeft = item.box.x;
    if (reordered) {
      n.layout->gridRows.push_back(Bottom(item.box) - bottom);
      item.gridRow = n.layout->gridRows.size();
    }
    bottom = Bottom(item.box);
  }
  nodes.erase(nodes.begin() + static_cast<ptrdiff_t>(dest),
              nodes.begin() + static_cast<ptrdiff_t>(end));
  return {};
}

void Flowify(D2CNode& n, bool root, HTMLD2CFrameReport& report) {
  if (n.children.empty()) return;
  auto& b = n.children.front();
  if (b.kind == Kind::Shape && n.paint.empty() && Mergeable(b) && b.transform.empty() &&
      std::abs(b.box.x) < 1 && std::abs(b.box.y) < 1 && std::abs(b.box.width - n.box.width) < 1 &&
      std::abs(b.box.height - n.box.height) < 1) {
    n.paint = std::move(b.paint);
    n.children.erase(n.children.begin());
  }
  if (n.children.empty()) return;
  auto reason = Infer(n, root, report);
  if (reason.empty()) return;
  report.diagnostics.push_back(n.name + ": " + reason);
  GroupLocalRun(n);
  D2CNode* anchor = nullptr;
  for (auto& k : n.children)
    if (!k.flow && (!anchor || Bottom(k.box) > Bottom(anchor->box))) anchor = &k;
  if (!anchor ||
      (anchor->kind != Kind::Text &&
       !(anchor->kind == Kind::Box && (anchor->flowText || anchor->paddingTop))) ||
      anchor->centeredText || !anchor->transform.empty() ||
      (n.clip && Bottom(anchor->box) > n.box.height + 1))
    return;
  for (auto& k : n.children)
    if (Bottom(k.box) > Bottom(anchor->box) + 1) return;
  anchor->staticAnchor = true;
  n.paddingTop = std::max(0.f, anchor->box.y);
  n.paddingBottom = std::max(0.f, n.box.height - Bottom(anchor->box));
}
}  // namespace pagx::d2c
