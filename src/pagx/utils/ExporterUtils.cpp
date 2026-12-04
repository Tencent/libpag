/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2024 Tencent. All rights reserved.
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

#include "pagx/utils/ExporterUtils.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <system_error>
#include "base/utils/MathUtil.h"
#include "pagx/PAGXDefaults.h"
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/TextureFilter.h"
#include "pagx/runtime/Matrix3DDecompose.h"
#include "tgfx/layers/filters/TextureFilter.h"

namespace pagx {

using pag::DegreesToRadians;
using pag::FloatNearlyZero;

NormalizedTextureFilterParams NormalizeTextureFilterParams(float sizeX, float sizeY, float radius) {
  const auto& defaults = Default<TextureFilter>();
  auto normalize = [](float value, float fallback) {
    if (!std::isfinite(value)) {
      return fallback;
    }
    return std::clamp(value, 0.0f, 100.0f);
  };
  return {normalize(sizeX, defaults.sizeX), normalize(sizeY, defaults.sizeY),
          normalize(radius, defaults.radius)};
}

FillStrokeInfo CollectFillStroke(const std::vector<Element*>& contents) {
  FillStrokeInfo info = {};
  for (const auto* element : contents) {
    if (element->nodeType() == NodeType::Fill && !info.fill) {
      info.fill = static_cast<const Fill*>(element);
    } else if (element->nodeType() == NodeType::Stroke && !info.stroke) {
      info.stroke = static_cast<const Stroke*>(element);
    } else if (element->nodeType() == NodeType::TextBox && !info.textBox) {
      info.textBox = static_cast<const TextBox*>(element);
    }
    if (info.fill && info.stroke && info.textBox) {
      break;
    }
  }
  return info;
}

bool HasForegroundPainter(const std::vector<Element*>& contents) {
  for (const auto* element : contents) {
    auto type = element->nodeType();
    if (type == NodeType::Fill) {
      if (static_cast<const Fill*>(element)->placement == LayerPlacement::Foreground) {
        return true;
      }
    } else if (type == NodeType::Stroke) {
      if (static_cast<const Stroke*>(element)->placement == LayerPlacement::Foreground) {
        return true;
      }
    } else if (type == NodeType::TextBox) {
      // TextBox derives from Group; check its child elements before treating it as a leaf.
      auto* tb = static_cast<const TextBox*>(element);
      if (HasForegroundPainter(tb->elements)) {
        return true;
      }
    } else if (type == NodeType::Group) {
      auto* group = static_cast<const Group*>(element);
      if (HasForegroundPainter(group->elements)) {
        return true;
      }
    }
  }
  return false;
}

std::string EscapeCssFontFamily(const std::string& family) {
  std::string out;
  out.reserve(family.size());
  for (char c : family) {
    // Drop control characters (including NUL, \n, \r, \t) and the characters that would let an
    // attacker escape the single-quoted font-family value into the surrounding CSS context.
    auto uc = static_cast<unsigned char>(c);
    if (uc < 0x20 || c == ';' || c == '}' || c == '{' || c == '<' || c == '>') {
      continue;
    }
    if (c == '\\' || c == '\'') {
      out += '\\';
    }
    out += c;
  }
  return out;
}

uint32_t TextureSVGSeed(uint32_t seed) {
  seed ^= seed >> 16;
  seed *= 0x7feb352dU;
  seed ^= seed >> 15;
  seed *= 0x846ca68bU;
  seed ^= seed >> 16;
  return 1U + seed % 16777215U;
}

float TextureSVGFrequency(float size) {
  const float effectiveSize =
      std::isfinite(size) && size > 0.0f ? size : Default<TextureFilter>().sizeX;
  return 1.0f / effectiveSize;
}

bool ParseTextureSeed(const std::string& text, uint32_t* seed) {
  if (seed == nullptr || text.empty()) {
    return false;
  }
  const auto* begin = text.data();
  const auto* end = begin + text.size();
  auto result = std::from_chars(begin, end, *seed, 10);
  return result.ec == std::errc() && result.ptr == end;
}

float TextureFilterOutset(const TextureFilter* filter) {
  auto normalized = NormalizeTextureFilterParams(filter->sizeX, filter->sizeY, filter->radius);
  auto runtime = tgfx::TextureFilter::Make(normalized.sizeX, normalized.sizeY, normalized.radius,
                                           filter->seed, filter->clipToShape);
  if (runtime == nullptr) {
    return 0.0f;
  }
  auto bounds = runtime->filterBounds(tgfx::Rect::MakeWH(1.0f, 1.0f), 1.0f);
  return std::max(0.0f, -bounds.left);
}

Matrix BuildLayerMatrix(const Layer* layer) {
  // Local transform priority: matrix3D > matrix > x / y / z and the transform components. The
  // position generated by constraints or container layout stays outside the local transform:
  // T(layout) * local. A 3D local transform is reduced to the 2D affine acting on the z=0 plane.
  // When its w row does not depend on x or y (for example a perspective combined with a Z
  // translation), w is the constant [3][3] value and the affine is divided by it, which is exact.
  // Otherwise (an X or Y rotation under perspective) no exact affine exists, and the x / y rows are
  // kept without the divide. The layout translation is added afterwards, so it only shifts the
  // projected translation.
  auto layoutPosition = layer->layoutPosition();
  float layoutX = std::isnan(layoutPosition.x) ? 0 : layoutPosition.x;
  float layoutY = std::isnan(layoutPosition.y) ? 0 : layoutPosition.y;
  // A non-finite matrix is ignored by the renderer (see BuildLayerTransform3DWithAnchor), so it is treated
  // as if it were not set here as well; the same flags also skip an identity matrix.
  bool hasMatrix3D = !layer->matrix3D.isIdentity() && IsFiniteMatrix3D(layer->matrix3D);
  bool hasMatrix = !layer->matrix.isIdentity() && IsFiniteMatrix(layer->matrix);
  // An anchor makes the plain 2D matrix branch wrong: the pivot must still be folded in, so route
  // it through BuildLayerTransform3DWithAnchor as well.
  bool hasAnchor = layer->anchor.x != 0 || layer->anchor.y != 0 || layer->anchorZ != 0;
  Matrix m = hasMatrix ? layer->matrix : Matrix::Identity();
  if (hasMatrix3D || hasAnchor || (!hasMatrix && HasLayerTransformComponents(layer))) {
    auto local = BuildLayerTransform3DWithAnchor(layer);
    const float* v = local.values;
    float w = 1.0f;
    if (v[3] == 0 && v[7] == 0 && std::isfinite(v[15]) && v[15] != 0) {
      w = v[15];
    }
    m.a = v[0] / w;
    m.b = v[1] / w;
    m.c = v[4] / w;
    m.d = v[5] / w;
    m.tx = v[12] / w;
    m.ty = v[13] / w;
  } else if (!hasMatrix) {
    m.tx += layer->x;
    m.ty += layer->y;
  }
  m.tx += layoutX;
  m.ty += layoutY;
  return m;
}

Matrix BuildGroupMatrix(const Group* group) {
  // The authored `position` attribute is a layout input only; the actual
  // rendered translation comes from renderPosition() after constraints,
  // padding, and flex allocation have been resolved. anchor, rotation,
  // scale, and skew are not layout-owned and are read directly.
  auto renderPos = group->renderPosition();
  bool hasAnchor = !FloatNearlyZero(group->anchor.x) || !FloatNearlyZero(group->anchor.y);
  bool hasPosition = !FloatNearlyZero(renderPos.x) || !FloatNearlyZero(renderPos.y);
  bool hasRotation = !FloatNearlyZero(group->rotation);
  bool hasScale =
      !FloatNearlyZero(group->scale.x - 1.0f) || !FloatNearlyZero(group->scale.y - 1.0f);
  bool hasSkew = !FloatNearlyZero(group->skew);

  if (!hasAnchor && !hasPosition && !hasRotation && !hasScale && !hasSkew) {
    return {};
  }

  Matrix m = {};
  if (hasAnchor) {
    m = Matrix::Translate(-group->anchor.x, -group->anchor.y);
  }
  if (hasScale) {
    m = Matrix::Scale(group->scale.x, group->scale.y) * m;
  }
  if (hasSkew) {
    // Sign matches the native renderer (ShapeRenderer::SkewFromAxis passes
    // DegreesToRadians(-skew)). Keeping a single convention across native, SVG,
    // PPT, and HTML exporters avoids per-pipeline sign flips.
    m = Matrix::Rotate(group->skewAxis) * m;
    Matrix shear = {};
    shear.c = std::tan(DegreesToRadians(-group->skew));
    m = shear * m;
    m = Matrix::Rotate(-group->skewAxis) * m;
  }
  if (hasRotation) {
    m = Matrix::Rotate(group->rotation) * m;
  }
  if (hasPosition) {
    m = Matrix::Translate(renderPos.x, renderPos.y) * m;
  }

  return m;
}

FillRule DetectMaskFillRule(const Layer* maskLayer) {
  for (const auto* element : maskLayer->contents) {
    if (element->nodeType() == NodeType::Fill) {
      auto rule = static_cast<const Fill*>(element)->fillRule;
      if (rule == FillRule::EvenOdd) {
        return FillRule::EvenOdd;
      }
    }
  }
  for (const auto* child : maskLayer->children) {
    if (DetectMaskFillRule(child) == FillRule::EvenOdd) {
      return FillRule::EvenOdd;
    }
  }
  return FillRule::Winding;
}

void DecomposeScale(const Matrix& m, float* sx, float* sy) {
  *sx = std::sqrt(m.a * m.a + m.b * m.b);
  float det = m.a * m.d - m.b * m.c;
  *sy = (*sx > 0) ? std::abs(det) / *sx : 0;
}

namespace {

void CollectMaskReferences(const Layer* node, std::unordered_set<const Layer*>* layers,
                           std::unordered_set<const Layer*>* visited) {
  if (node == nullptr || !visited->insert(node).second) {
    return;
  }
  if (node->mask != nullptr) {
    layers->insert(node->mask);
    CollectMaskReferences(node->mask, layers, visited);
  }
  for (const auto* child : node->children) {
    CollectMaskReferences(child, layers, visited);
  }
  if (node->composition != nullptr) {
    for (const auto* compLayer : node->composition->layers) {
      CollectMaskReferences(compLayer, layers, visited);
    }
  }
}

}  // namespace

void CollectMaskReferenceLayers(const PAGXDocument& document,
                                std::unordered_set<const Layer*>* layers) {
  if (layers == nullptr) {
    return;
  }
  std::unordered_set<const Layer*> visited = {};
  for (const auto& node : document.nodes) {
    if (node->nodeType() != NodeType::Layer) {
      continue;
    }
    CollectMaskReferences(static_cast<const Layer*>(node.get()), layers, &visited);
  }
}

}  // namespace pagx
