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
//  License is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. See the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "SVGPreparedEmitter.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/runtime/MatrixDecompose.h"
#include "pagx/svg/SVGAnimationWriter.h"
#include "pagx/svg/SVGExportSession.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/RasterUtils.h"
#include "pagx/utils/StringParser.h"
#include "pagx/utils/StrokeGeometryUtils.h"
#include "pagx/utils/TextUtils.h"
#include "pagx/xml/XMLBuilder.h"
#include "tgfx/core/Canvas.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/RRect.h"
#include "tgfx/core/Surface.h"
#include "tgfx/core/TextBlobBuilder.h"

namespace pagx {

static std::vector<float> BuildDashPattern(const Stroke* stroke);
static std::string DisplayP3ColorString(const tgfx::Color& color);

SVGPreparedEmitter::SVGPreparedEmitter(XMLBuilder* defs, const SVGExportOptions& options,
                                       std::shared_ptr<SVGExportBudget> budget,
                                       const SVGFrameSnapshot* frame, GPUContext* gpu,
                                       std::vector<std::string>* warnings)
    : defs(defs), options(options), budget(std::move(budget)), frame(frame), gpu(gpu),
      warnings(warnings) {
  if (this->budget == nullptr) {
    this->budget = std::make_shared<SVGExportBudget>(options.budget);
  }
  if (defs == nullptr) {
    report("prepared-definitions-missing", "Prepared draws require a definitions writer.", true);
  }
}

bool SVGPreparedEmitter::FiniteMatrix(const tgfx::Matrix& matrix) {
  for (int index = 0; index < 9; index++) {
    if (!std::isfinite(matrix[index])) {
      return false;
    }
  }
  return true;
}

bool SVGPreparedEmitter::FiniteRect(const tgfx::Rect& bounds) {
  return std::isfinite(bounds.left) && std::isfinite(bounds.top) && std::isfinite(bounds.right) &&
         std::isfinite(bounds.bottom) && std::isfinite(bounds.width()) &&
         std::isfinite(bounds.height());
}

bool SVGPreparedEmitter::FiniteColor(const tgfx::Color& color) {
  return std::isfinite(color.red) && std::isfinite(color.green) && std::isfinite(color.blue) &&
         std::isfinite(color.alpha);
}

std::string SVGPreparedEmitter::MatrixString(const tgfx::Matrix& matrix) {
  return "matrix(" + FloatToString(matrix.getScaleX()) + " " + FloatToString(matrix.getSkewY()) +
         " " + FloatToString(matrix.getSkewX()) + " " + FloatToString(matrix.getScaleY()) + " " +
         FloatToString(matrix.getTranslateX()) + " " + FloatToString(matrix.getTranslateY()) + ")";
}

std::string SVGPreparedEmitter::ColorString(const tgfx::Color& color) {
  if (color.red < 0 || color.red > 1 || color.green < 0 || color.green > 1 || color.blue < 0 ||
      color.blue > 1) {
    return "color(srgb " + FloatToString(color.red) + " " + FloatToString(color.green) + " " +
           FloatToString(color.blue) + ")";
  }
  auto red = color.red * 255.0f;
  auto green = color.green * 255.0f;
  auto blue = color.blue * 255.0f;
  if (red != std::round(red) || green != std::round(green) || blue != std::round(blue)) {
    return "rgb(" + FloatToString(color.red * 100.0f) + "%," + FloatToString(color.green * 100.0f) +
           "%," + FloatToString(color.blue * 100.0f) + "%)";
  }
  char value[8] = {};
  std::snprintf(value, sizeof(value), "#%02X%02X%02X", static_cast<int>(red),
                static_cast<int>(green), static_cast<int>(blue));
  return value;
}

tgfx::Matrix SVGPreparedEmitter::GlyphMatrix(const tgfx::GlyphRun& run, size_t index) {
  const auto* positions = run.positions;
  switch (run.positioning) {
    case tgfx::GlyphPositioning::Default:
    case tgfx::GlyphPositioning::Horizontal:
      return tgfx::Matrix::MakeTrans(positions[index], run.offsetY);
    case tgfx::GlyphPositioning::Point:
      return tgfx::Matrix::MakeTrans(positions[index * 2], positions[index * 2 + 1]);
    case tgfx::GlyphPositioning::RSXform: {
      const auto* values = positions + index * 4;
      return tgfx::Matrix::MakeAll(values[0], -values[1], values[2], values[1], values[0],
                                   values[3]);
    }
    case tgfx::GlyphPositioning::Matrix: {
      const auto* values = positions + index * 6;
      return tgfx::Matrix::MakeAll(values[0], values[1], values[2], values[3], values[4],
                                   values[5]);
    }
  }
  return tgfx::Matrix::I();
}

size_t SVGPreparedEmitter::TakeGlyphOrdinal(const tgfx::VectorDrawOp& op,
                                            SVGPreparedGlyphCursors* cursors) {
  if (cursors == nullptr) {
    return 0;
  }
  auto& next = (*cursors)[op.geometryOrdinal];
  auto base = next;
  if (op.textBlob != nullptr) {
    for (const auto& run : *op.textBlob) {
      next += run.glyphCount;
    }
  }
  return base;
}

std::string SVGPreparedEmitter::GlyphCharacter(tgfx::GlyphID glyph) {
  auto value = 0xE000u + static_cast<uint32_t>(glyph) - 1u;
  std::string text = {};
  if (value < 0x10000u) {
    text += static_cast<char>(0xE0u | (value >> 12));
    text += static_cast<char>(0x80u | ((value >> 6) & 0x3Fu));
    text += static_cast<char>(0x80u | (value & 0x3Fu));
  } else {
    text += static_cast<char>(0xF0u | (value >> 18));
    text += static_cast<char>(0x80u | ((value >> 12) & 0x3Fu));
    text += static_cast<char>(0x80u | ((value >> 6) & 0x3Fu));
    text += static_cast<char>(0x80u | (value & 0x3Fu));
  }
  return text;
}

const char* SVGPreparedEmitter::BlendString(tgfx::BlendMode mode) {
  switch (mode) {
    case tgfx::BlendMode::SrcOver:
      return "normal";
    case tgfx::BlendMode::Multiply:
      return "multiply";
    case tgfx::BlendMode::Screen:
      return "screen";
    case tgfx::BlendMode::Overlay:
      return "overlay";
    case tgfx::BlendMode::Darken:
      return "darken";
    case tgfx::BlendMode::Lighten:
      return "lighten";
    case tgfx::BlendMode::ColorDodge:
      return "color-dodge";
    case tgfx::BlendMode::ColorBurn:
      return "color-burn";
    case tgfx::BlendMode::HardLight:
      return "hard-light";
    case tgfx::BlendMode::SoftLight:
      return "soft-light";
    case tgfx::BlendMode::Difference:
      return "difference";
    case tgfx::BlendMode::Exclusion:
      return "exclusion";
    case tgfx::BlendMode::Hue:
      return "hue";
    case tgfx::BlendMode::Saturation:
      return "saturation";
    case tgfx::BlendMode::Color:
      return "color";
    case tgfx::BlendMode::Luminosity:
      return "luminosity";
    case tgfx::BlendMode::PlusLighter:
      return "plus-lighter";
    default:
      return nullptr;
  }
}

bool SVGPreparedEmitter::HasNativeSampling(const tgfx::VectorColorSnapshot& source) {
  // SVG has no mipmap control, so a mipmap request neither blocks a native pattern nor changes the
  // visible result; only a min/mag filter difference is inexpressible through image-rendering.
  return source.sampling.minFilterMode == source.sampling.magFilterMode &&
         (source.tileModeX == tgfx::TileMode::Repeat ||
          source.tileModeX == tgfx::TileMode::Decal) &&
         (source.tileModeY == tgfx::TileMode::Repeat || source.tileModeY == tgfx::TileMode::Decal);
}

bool SVGPreparedEmitter::failed() const {
  return failure || budget->failed() || (defs && defs->failed());
}

bool SVGPreparedEmitter::report(const std::string& code, const std::string& message, bool fatal,
                                const std::string& outputClass) {
  if (warnings) {
    warnings->push_back(code + ": " + message);
  }
  if (options.diagnostics) {
    SVGDiagnostic diagnostic = {};
    diagnostic.reasonCode = code;
    diagnostic.instancePath = instancePath;
    diagnostic.channelOrOutput = "prepared-draw";
    diagnostic.outputClass = outputClass;
    diagnostic.stateSource = "owned-prepared-draw";
    diagnostic.message = message;
    diagnostic.action = fatal ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Exact;
    options.diagnostics->push_back(std::move(diagnostic));
  }
  if (fatal) {
    failure = true;
    budget->reject(message, instancePath);
  }
  return !fatal;
}

bool SVGPreparedEmitter::open(XMLBuilder& out, const char* tag) {
  if (!budget->consume(SVGBudgetKind::GeneratedElements, 1)) {
    return false;
  }
  out.openElement(tag);
  if (out.failed()) {
    return report("budget-exceeded", "Prepared XML allocation exceeded its budget.", true);
  }
  return true;
}

bool SVGPreparedEmitter::checkOutput(const XMLBuilder& out) {
  if (out.failed()) {
    return report("budget-exceeded", "Prepared output exceeded its XML budget.", true);
  }
  return !failed();
}

std::string SVGPreparedEmitter::nextDefinition(const char* prefix) {
  for (;;) {
    auto candidate = std::string(prefix) + std::to_string(definitionOrdinal++);
    if (reservedIds != nullptr && reservedIds->count(candidate) != 0) {
      continue;
    }
    if (usedIds != nullptr && !usedIds->insert(candidate).second) {
      continue;
    }
    return candidate;
  }
}

bool SVGPreparedEmitter::serialize(const tgfx::Path& path, std::string* result) {
  auto points = path.countPoints();
  auto remaining = budget->remaining(SVGBudgetKind::GeometryPoints);
  if (points < 0 || static_cast<size_t>(points) > remaining) {
    return report("budget-exceeded", "Prepared path exceeds the shared geometry quota.", true);
  }
  bool hasConic = false;
  for (const auto& segment : path) {
    if (segment.verb == tgfx::PathVerb::Conic) {
      hasConic = true;
      break;
    }
  }
  // countVerbs() can be smaller than the iterator's segment count, so it cannot serve as the
  // segment ceiling; the shared geometry quota is the actual bound.
  auto maximum = hasConic ? remaining / 3 : remaining;
  maximum = std::min(maximum, options.budget.maxOutputBytes / MAX_PATH_SEGMENT_BYTES);
  if (!TGFXPathToSVGString(path, result, maximum, 0.01f / resolutionScale)) {
    return report("prepared-path-invalid", "Prepared path serialization failed within its quota.",
                  true);
  }
  size_t outputPoints = 0;
  for (auto value : *result) {
    if (value == 'M' || value == 'L') {
      outputPoints++;
    } else if (value == 'Q') {
      outputPoints += 2;
    } else if (value == 'C') {
      outputPoints += 3;
    }
  }
  return budget->consume(SVGBudgetKind::GeometryPoints, outputPoints);
}

bool SVGPreparedEmitter::prepareGeometry(const tgfx::Path& original, const tgfx::LayerPaint& paint,
                                         Geometry* geometry) {
  auto originalPoints = original.countPoints();
  auto remaining = budget->remaining(SVGBudgetKind::GeometryPoints);
  if (originalPoints < 0 || static_cast<size_t>(originalPoints) > remaining ||
      !FiniteRect(original.getBounds())) {
    return report("budget-exceeded", "Prepared input geometry exceeds its finite quota.", true);
  }
  geometry->path = original;
  if (paint.style == tgfx::PaintStyle::Stroke) {
    if (!std::isfinite(paint.stroke.width) || !std::isfinite(paint.stroke.miterLimit)) {
      return report("prepared-stroke-invalid", "Prepared stroke parameters must be finite.", true);
    }
    if (paint.stroke.width <= 0) {
      geometry->path.reset();
      geometry->coverage.reset();
      return true;
    }
    if (paint.pathEffect && !KeepsDashPattern()) {
      // Only a plain authored dash stays a stroke attribute; an adaptive dash rescales the pattern
      // per contour and a draw without an authored Stroke has no dash style to re-emit, so both
      // bake the effect into the geometry.
      paint.pathEffect->filterPath(&geometry->path);
      auto effectedPoints = geometry->path.countPoints();
      if (effectedPoints < 0 || static_cast<size_t>(effectedPoints) > remaining) {
        return report("budget-exceeded", "Prepared path effect exceeds its geometry quota.", true);
      }
    }
    auto stroke = paint.stroke;
    if (paint.strokeAlign != tgfx::StrokeAlign::Center) {
      stroke.width *= 2;
    }
    geometry->coverage = geometry->path;
    if (!std::isfinite(stroke.width) || !stroke.applyToPath(&geometry->coverage, resolutionScale)) {
      return report("prepared-stroke-failed", "Prepared stroke expansion failed.", true);
    }
    auto expandedPoints = geometry->coverage.countPoints();
    if (expandedPoints < 0 || static_cast<size_t>(expandedPoints) > remaining) {
      return report("budget-exceeded", "Prepared stroke exceeds its geometry quota.", true);
    }
    if (geometry->coverage == geometry->path) {
      geometry->unexpandedStroke = true;
      geometry->svgStroke = true;
      geometry->coverage.setFillType(tgfx::PathFillType::Winding);
      if (paint.strokeAlign != tgfx::StrokeAlign::Center) {
        geometry->needsAlignmentClip = true;
        geometry->alignmentClip = original;
        if (paint.strokeAlign == tgfx::StrokeAlign::Outside) {
          geometry->alignmentClip.toggleInverseFillType();
        }
      }
    } else if (paint.strokeAlign == tgfx::StrokeAlign::Inside) {
      if (alignmentPrimitiveHost && currentSourceIsRectangle) {
        geometry->svgStroke = true;
      } else if (alignmentPrimitiveHost && currentSourceIsEllipse) {
        geometry->svgStroke = true;
        geometry->needsAlignmentClip = true;
        geometry->alignmentClip = original;
      } else {
        geometry->coverage.addPath(original, tgfx::PathOp::Intersect);
      }
    } else if (paint.strokeAlign == tgfx::StrokeAlign::Outside) {
      if (alignmentPrimitiveHost && currentSourceIsRectangle) {
        geometry->svgStroke = true;
      } else if (alignmentPrimitiveHost && currentSourceIsEllipse) {
        geometry->svgStroke = true;
        geometry->needsAlignmentClip = true;
        geometry->alignmentClip = original;
        geometry->alignmentClip.toggleInverseFillType();
      } else {
        geometry->coverage.addPath(original, tgfx::PathOp::Difference);
      }
    } else {
      geometry->svgStroke = true;
    }
    if (!geometry->svgStroke) {
      geometry->path = geometry->coverage;
    }
  } else {
    geometry->coverage = original;
  }
  if (geometry->coverage.isInverseFillType()) {
    if (!FiniteRect(coverageBounds) || coverageBounds.isEmpty()) {
      return report("prepared-coverage-unbounded",
                    "Inverse geometry requires a finite coverage window.", true);
    }
    tgfx::Path window = {};
    window.addRect(coverageBounds);
    window.addPath(geometry->coverage, tgfx::PathOp::Intersect);
    geometry->coverage = window;
    geometry->path = window;
    geometry->svgStroke = false;
  }
  geometry->bounds = geometry->coverage.computeTightBounds();
  if (geometry->unexpandedStroke) {
    auto width =
        paint.stroke.width * (paint.strokeAlign == tgfx::StrokeAlign::Center ? 1.0f : 2.0f);
    auto outset = width * std::max(paint.stroke.miterLimit, 1.0f) / 2 + 1 / resolutionScale;
    geometry->bounds.outset(outset, outset);
    const bool interiorClip =
        (paint.strokeAlign == tgfx::StrokeAlign::Inside && !original.isInverseFillType()) ||
        (paint.strokeAlign == tgfx::StrokeAlign::Outside && original.isInverseFillType());
    if (interiorClip && !geometry->bounds.intersect(original.getBounds())) {
      geometry->bounds.setEmpty();
    }
  }
  if (!FiniteRect(geometry->bounds)) {
    return report("prepared-geometry-invalid", "Prepared geometry bounds must be finite.", true);
  }
  if (!coverageBounds.isEmpty() && !geometry->bounds.intersect(coverageBounds)) {
    geometry->bounds.setEmpty();
  }
  return true;
}

bool SVGPreparedEmitter::emitStops(const tgfx::VectorColorSnapshot& source) {
  if (!source.positions.empty() && source.positions.size() != source.colors.size()) {
    return report("prepared-gradient-stops", "Prepared gradient colors and positions must match.",
                  true);
  }
  float previous = 0;
  for (size_t index = 0; index < source.colors.size(); index++) {
    const auto& color = source.colors[index];
    if (!FiniteColor(color)) {
      return report("prepared-gradient-color", "Prepared gradient colors must be finite.", true);
    }
    auto position = source.positions.empty()
                        ? static_cast<float>(index) / static_cast<float>(source.colors.size() - 1)
                        : source.positions[index];
    if (!std::isfinite(position)) {
      return report("prepared-gradient-position", "Prepared gradient positions must be finite.",
                    true);
    }
    position = std::clamp(position, previous, 1.0f);
    previous = position;
    if (!open(*defs, "stop")) {
      return false;
    }
    defs->addRequiredAttribute("offset", position);
    defs->addRequiredAttribute("stop-color", ColorString(color));
    defs->addRequiredAttribute("stop-opacity", std::clamp(color.alpha, 0.0f, 1.0f));
    bool displayP3 = index < source.colorSpaces.size()
                         ? source.colorSpaces[index] == tgfx::VectorColorSpace::DisplayP3
                         : source.colorSpace == tgfx::VectorColorSpace::DisplayP3;
    if (displayP3) {
      std::string style =
          "stop-color:" + ColorString(color) + ";stop-color:" + DisplayP3ColorString(color) +
          ";stop-opacity:" + FloatToString(std::clamp(color.alpha, 0.0f, 1.0f)) + ";";
      defs->addAttribute("style", style);
    }
    defs->closeElementSelfClosing();
  }
  return !failed();
}

bool SVGPreparedEmitter::preparePaint(const tgfx::VectorPaintSnapshot& snapshot,
                                      const Geometry& geometry, PaintValue* value,
                                      bool excludeGlyphAlpha) {
  const auto& source = snapshot.colorSource;
  if (!std::isfinite(snapshot.scopePainterAlpha) || !std::isfinite(snapshot.glyphAlpha) ||
      !std::isfinite(snapshot.overrideWeight) || !FiniteRect(snapshot.fitBounds) ||
      !FiniteMatrix(snapshot.fitMatrix) || !FiniteMatrix(source.matrix)) {
    return report("prepared-paint-invalid", "Prepared paint state must be finite.", true);
  }
  for (const auto& factor : snapshot.alphaFactors) {
    if (!std::isfinite(factor.alpha)) {
      return report("prepared-alpha-factor", "Prepared scope alpha factors must be finite.", true);
    }
  }
  // A leaf with an animated opacity track carries its whole scope / glyph alpha in that track, so
  // the static attribute keeps only the shader's own color alpha. Keeping the static scope factor
  // here would multiply it twice and would also freeze a t=0 scope alpha of zero.
  value->alpha = excludeGlyphAlpha ? 1.0f : snapshot.scopePainterAlpha * snapshot.glyphAlpha;
  if (!std::isfinite(value->alpha)) {
    return report("prepared-paint-alpha", "Prepared paint alpha overflowed.", true);
  }
  if (!snapshot.shaderIsSolid && source.kind == tgfx::VectorColorSnapshot::Kind::ImagePattern) {
    return emitPattern(snapshot, geometry, value);
  }
  auto color = snapshot.shaderIsSolid ? snapshot.shaderSolidColor : source.color;
  bool solid = snapshot.shaderIsSolid || source.kind == tgfx::VectorColorSnapshot::Kind::Solid;
  if (!solid) {
    if (source.colors.empty()) {
      value->empty = true;
      return true;
    }
    if (!source.positions.empty() && source.positions.size() != source.colors.size()) {
      return report("prepared-gradient-stops", "Prepared gradient colors and positions must match.",
                    true);
    }
    if (!std::isfinite(source.start.x) || !std::isfinite(source.start.y) ||
        !std::isfinite(source.end.x) || !std::isfinite(source.end.y) ||
        !std::isfinite(source.center.x) || !std::isfinite(source.center.y)) {
      return report("prepared-gradient-invalid", "Prepared gradient coordinates must be finite.",
                    true);
    }
    for (const auto& stopColor : source.colors) {
      if (!FiniteColor(stopColor)) {
        return report("prepared-gradient-color", "Prepared gradient colors must be finite.", true);
      }
    }
    for (auto position : source.positions) {
      if (!std::isfinite(position)) {
        return report("prepared-gradient-position", "Prepared gradient positions must be finite.",
                      true);
      }
    }
    constexpr float DegenerateThreshold = 1.0f / 32768.0f;
    if (source.kind == tgfx::VectorColorSnapshot::Kind::Linear) {
      auto length = tgfx::Point::Distance(source.start, source.end);
      if (!std::isfinite(length)) {
        return report("prepared-gradient-invalid",
                      "Prepared linear gradient length must be finite.", true);
      }
      if (source.colors.size() == 1 || std::fabs(length) <= DegenerateThreshold) {
        color = source.colors.front();
        solid = true;
      }
    } else if (source.kind == tgfx::VectorColorSnapshot::Kind::Radial ||
               source.kind == tgfx::VectorColorSnapshot::Kind::Diamond) {
      if (!std::isfinite(source.radius)) {
        return report("prepared-gradient-invalid", "Prepared gradient radius must be finite.",
                      true);
      }
      if (source.radius < 0) {
        value->empty = true;
        return true;
      }
      if (source.colors.size() == 1) {
        color = source.colors.front();
        solid = true;
      } else if (std::fabs(source.radius) <= DegenerateThreshold) {
        color = source.colors.back();
        solid = true;
      }
    } else if (source.kind == tgfx::VectorColorSnapshot::Kind::Conic) {
      if (!std::isfinite(source.startAngle) || !std::isfinite(source.endAngle) ||
          !std::isfinite(source.endAngle - source.startAngle)) {
        return report("prepared-gradient-invalid", "Prepared conic angles must be finite.", true);
      }
      if (source.colors.size() == 1 ||
          std::fabs(source.endAngle - source.startAngle) <= DegenerateThreshold) {
        color = source.colors.front();
        solid = true;
      }
    }
  }
  if (solid) {
    if (!FiniteColor(color)) {
      return report("prepared-color-invalid", "Prepared solid RGBA must be finite.", true);
    }
    value->value = ColorString(color);
    value->alpha *= std::clamp(color.alpha, 0.0f, 1.0f);
    if (source.colorSpace == tgfx::VectorColorSpace::DisplayP3) {
      value->p3Value = DisplayP3ColorString(color);
    }
    return true;
  }
  if (source.kind == tgfx::VectorColorSnapshot::Kind::Conic ||
      source.kind == tgfx::VectorColorSnapshot::Kind::Diamond) {
    // The snapshot kind already identifies the source, so the policy is the only input left.
    bool degrade = options.staticPolicy == SVGStaticExportPolicy::BestEffort;
    if (!degrade) {
      value->bake = true;
      return true;
    }
    defs->addRawContent(std::string("    ") +
                        (source.kind == tgfx::VectorColorSnapshot::Kind::Conic
                             ? "<!-- conic gradient degraded to radial -->\n"
                             : "<!-- diamond gradient degraded to radial -->\n"));
    auto id = nextDefinition("grad");
    if (!open(*defs, "radialGradient")) {
      return false;
    }
    defs->addRequiredAttribute("id", id);
    defs->addRequiredAttribute("gradientUnits", "userSpaceOnUse");
    defs->addRequiredAttribute("spreadMethod", "pad");
    defs->addRequiredAttribute("color-interpolation", "sRGB");
    defs->addRequiredAttribute("cx", source.center.x);
    defs->addRequiredAttribute("cy", source.center.y);
    float radius = source.radius;
    if (source.kind == tgfx::VectorColorSnapshot::Kind::Conic) {
      radius = source.fitsToGeometry ? 0.5f : 100.0f;
    }
    defs->addRequiredAttribute("r", radius);
    defs->closeElementStart();
    if (!emitStops(source)) {
      return false;
    }
    defs->closeElement();
    value->value = "url(#" + id + ")";
    return !failed();
  }
  if (source.matrix.hasPerspective() || snapshot.fitMatrix.hasPerspective()) {
    value->bake = true;
    return true;
  }
  auto matrix = source.matrix;
  matrix.postConcat(snapshot.fitMatrix);
  if (!FiniteMatrix(matrix)) {
    return report("prepared-gradient-matrix", "Prepared gradient transform overflowed.", true);
  }
  tgfx::Matrix inverse = tgfx::Matrix::I();
  if (!matrix.invert(&inverse)) {
    value->bake = true;
    return true;
  }
  auto id = nextDefinition("grad");
  const bool linear = source.kind == tgfx::VectorColorSnapshot::Kind::Linear;
  if (!open(*defs, linear ? "linearGradient" : "radialGradient")) {
    return false;
  }
  defs->addRequiredAttribute("id", id);
  defs->addRequiredAttribute("gradientUnits", "userSpaceOnUse");
  defs->addRequiredAttribute("spreadMethod", "pad");
  defs->addRequiredAttribute("color-interpolation", "sRGB");
  if (!matrix.isIdentity()) {
    defs->addRequiredAttribute("gradientTransform", MatrixString(matrix));
  }
  if (linear) {
    defs->addRequiredAttribute("x1", source.start.x);
    defs->addRequiredAttribute("y1", source.start.y);
    defs->addRequiredAttribute("x2", source.end.x);
    defs->addRequiredAttribute("y2", source.end.y);
  } else {
    defs->addRequiredAttribute("cx", source.center.x);
    defs->addRequiredAttribute("cy", source.center.y);
    defs->addRequiredAttribute("r", source.radius);
  }
  defs->closeElementStart();
  if (!emitStops(source)) {
    return false;
  }
  defs->closeElement();
  value->value = "url(#" + id + ")";
  return !failed();
}

bool SVGPreparedEmitter::reserveImage(int width, int height, ImageResourceLimits* limits) {
  limits->maxPixels = budget->remaining(SVGBudgetKind::RasterPixels);
  limits->maxEncodedBytes = budget->remaining(SVGBudgetKind::EncodedBytes);
  limits->maxPixelBytes = limits->maxPixels > std::numeric_limits<size_t>::max() / 4
                              ? std::numeric_limits<size_t>::max()
                              : limits->maxPixels * 4;
  if (width <= 0 || height <= 0 || static_cast<size_t>(width) > options.budget.maxRasterEdge ||
      static_cast<size_t>(height) > options.budget.maxRasterEdge ||
      !CheckImageResourceBudget(width, height, *limits, true)) {
    return report("budget-exceeded", "Prepared image exceeds the shared allocation limits.", true);
  }
  return budget->consume(SVGBudgetKind::RasterPixels,
                         static_cast<size_t>(width) * static_cast<size_t>(height));
}

SVGPreparedEmitter::ImageEntry* SVGPreparedEmitter::imageResource(
    const std::shared_ptr<tgfx::Image>& image) {
  if (image == nullptr) {
    return nullptr;
  }
  for (auto& entry : images) {
    if (entry.image == image) {
      return &entry;
    }
  }
  ImageResourceLimits limits = {};
  if (!reserveImage(image->width(), image->height(), &limits)) {
    return nullptr;
  }
  auto* context = gpu ? gpu->lockContext() : nullptr;
  auto resource = SnapshotImageResource(image, limits, context);
  if (context) {
    gpu->unlock();
  }
  if (resource.state != ResourceState::Ready || resource.encodedData == nullptr) {
    report("prepared-image-failed", "Prepared image snapshot failed: " + resource.reason, true);
    return nullptr;
  }
  if (!budget->consume(SVGBudgetKind::EncodedBytes, resource.encodedData->size())) {
    return nullptr;
  }
  auto encodedSize = resource.encodedData->size();
  if (encodedSize >
      (options.budget.maxOutputBytes - std::min(size_t{64}, options.budget.maxOutputBytes)) / 4 *
          3) {
    report("budget-exceeded", "Prepared image data URI exceeds the output limit.", true);
    return nullptr;
  }
  ImageEntry entry = {};
  entry.image = image;
  entry.resource = std::move(resource);
  entry.uri = "data:" + entry.resource.mimeType + ";base64,";
  entry.uri += Base64Encode(entry.resource.encodedData->bytes(), encodedSize);
  images.push_back(std::move(entry));
  return &images.back();
}

bool SVGPreparedEmitter::emitPattern(const tgfx::VectorPaintSnapshot& snapshot,
                                     const Geometry& geometry, PaintValue* value) {
  const auto& source = snapshot.colorSource;
  if (!source.image) {
    return report("prepared-pattern-missing",
                  "A prepared image pattern has no runtime image resource.", true);
  }
  if (!HasNativeSampling(source) || source.matrix.hasPerspective() ||
      snapshot.fitMatrix.hasPerspective()) {
    value->bake = true;
    return true;
  }
  auto matrix = source.matrix;
  matrix.postConcat(snapshot.fitMatrix);
  tgfx::Matrix inverse = tgfx::Matrix::I();
  if (!FiniteMatrix(matrix)) {
    return report("prepared-pattern-matrix", "Prepared image transform is non-finite.", true);
  }
  if (!matrix.invert(&inverse)) {
    value->bake = true;
    return true;
  }
  auto* resource = imageResource(source.image);
  if (resource == nullptr) {
    return false;
  }
  auto localBounds = inverse.mapRect(geometry.bounds);
  if (!FiniteRect(localBounds)) {
    return report("prepared-pattern-bounds", "Prepared image coverage transform overflowed.", true);
  }
  auto tile = tgfx::Rect::MakeWH(static_cast<float>(resource->resource.width),
                                 static_cast<float>(resource->resource.height));
  if (source.tileModeX == tgfx::TileMode::Decal) {
    tile.left = std::min(tile.left, localBounds.left);
    tile.right = std::max(tile.right, localBounds.right);
  }
  if (source.tileModeY == tgfx::TileMode::Decal) {
    tile.top = std::min(tile.top, localBounds.top);
    tile.bottom = std::max(tile.bottom, localBounds.bottom);
  }
  auto id = nextDefinition("pattern");
  if (!open(*defs, "pattern")) {
    return false;
  }
  defs->addRequiredAttribute("id", id);
  defs->addRequiredAttribute("patternUnits", "userSpaceOnUse");
  defs->addRequiredAttribute("patternContentUnits", "userSpaceOnUse");
  defs->addRequiredAttribute("x", tile.left);
  defs->addRequiredAttribute("y", tile.top);
  defs->addRequiredAttribute("width", tile.width());
  defs->addRequiredAttribute("height", tile.height());
  defs->addRequiredAttribute("patternTransform", MatrixString(matrix));
  defs->closeElementStart();
  if (!open(*defs, "image")) {
    return false;
  }
  defs->addRequiredAttribute("width", resource->resource.width);
  defs->addRequiredAttribute("height", resource->resource.height);
  defs->addRequiredAttribute("preserveAspectRatio", "none");
  defs->addRequiredAttribute("href", resource->uri);
  if (source.sampling.magFilterMode == tgfx::FilterMode::Nearest) {
    defs->addRequiredAttribute("image-rendering", "pixelated");
  }
  defs->closeElementSelfClosing();
  defs->closeElement();
  value->value = "url(#" + id + ")";
  return !failed();
}

void SVGPreparedEmitter::leafAttributes(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                        size_t paintIndex, size_t glyphIndex,
                                        const tgfx::Matrix& matrix) {
  SVGPreparedLeaf leaf = {};
  auto suffix = "_d" + std::to_string(op.drawOrdinal) + "_g" + std::to_string(op.geometryOrdinal) +
                "_r" + std::to_string(op.runOrdinal) + "_p" + std::to_string(paintIndex) + "_c" +
                std::to_string(glyphIndex);
  for (const auto& copy : op.copyProvenance) {
    suffix += "_copy" + std::to_string(copy.copyIndex);
  }
  for (;;) {
    auto candidate = "prepared_leaf_" + std::to_string(leafOrdinal++) + suffix;
    if (reservedIds != nullptr && reservedIds->count(candidate) != 0) {
      continue;
    }
    if (usedIds != nullptr && !usedIds->insert(candidate).second) {
      continue;
    }
    leaf.id = std::move(candidate);
    break;
  }
  leaf.drawOrdinal = op.drawOrdinal;
  leaf.geometryOrdinal = op.geometryOrdinal;
  leaf.runOrdinal = op.runOrdinal;
  leaf.paintOrdinal = paintIndex;
  leaf.glyphOrdinal = glyphIndex;
  leaf.role = op.paintSnapshots[paintIndex].role;
  leaf.sourceTag = op.sourceTag;
  leaf.painterTag = op.painterTag;
  leaf.sourceEndpoint = op.sourceEndpoint;
  leaf.painterEndpoint = op.painterEndpoint;
  lastLeafKey = {op.sourceTag, op.painterTag, op.geometryOrdinal,
                 paintIndex,   glyphIndex,    op.paintSnapshots[paintIndex].role};
  out.addRequiredAttribute("id", leaf.id);
  out.addRequiredAttribute("data-draw", std::to_string(op.drawOrdinal));
  out.addRequiredAttribute("data-geometry", std::to_string(op.geometryOrdinal));
  out.addRequiredAttribute("data-run", std::to_string(op.runOrdinal));
  out.addRequiredAttribute("data-paint", std::to_string(paintIndex));
  out.addRequiredAttribute("data-glyph", std::to_string(glyphIndex));
  out.addRequiredAttribute(
      "data-role", op.paintSnapshots[paintIndex].role == tgfx::VectorPaintSnapshot::Role::Base
                       ? "base"
                       : "overlay");
  out.addRequiredAttribute("data-origins", std::to_string(op.sourceProvenance.size()));
  if (!op.copyProvenance.empty()) {
    std::string copies = {};
    for (const auto& copy : op.copyProvenance) {
      if (!copies.empty()) {
        copies += '/';
      }
      copies += std::to_string(copy.copyIndex);
    }
    out.addRequiredAttribute("data-copies", copies);
  }
  out.addRequiredAttribute("transform", MatrixString(matrix));
  leaves.push_back(std::move(leaf));
  empty = false;
}

static bool WriteSampledPaintAnimate(XMLBuilder& out, const char* attribute,
                                     const std::vector<std::string>& values,
                                     const std::string& keyTimes, const SVGLeafTiming& timing) {
  if (values.empty() || timing.durationSeconds <= 0) {
    return false;
  }
  out.openElement("animate");
  out.addRequiredAttribute("attributeName", attribute);
  std::string joined;
  for (size_t i = 0; i < values.size(); ++i) {
    if (i > 0) {
      joined += ';';
    }
    joined += values[i];
  }
  out.addRequiredAttribute("values", joined);
  out.addRequiredAttribute("keyTimes", keyTimes);
  out.addAttribute("calcMode", "linear");
  out.addAttribute("dur", FloatToString(static_cast<float>(timing.durationSeconds)) + "s");
  if (!timing.begin.empty()) {
    out.addAttribute("begin", timing.begin);
  }
  if (timing.repeatIndefinite) {
    out.addAttribute("repeatCount", "indefinite");
  }
  out.addAttribute("fill", "freeze");
  out.closeElementSelfClosing();
  return true;
}

bool SVGPreparedEmitter::attachLeafAnimations(XMLBuilder& out, const SVGPreparedLeafKey& key,
                                              const char* textContent) {
  const SVGPreparedLeafOpacityTrack* opacityTrack = nullptr;
  if (leafOpacityTracks != nullptr) {
    auto iter = leafOpacityTracks->find(key);
    if (iter != leafOpacityTracks->end()) {
      opacityTrack = &iter->second;
    }
  }
  SVGPreparedLeafKey transformKey = key;
  transformKey.paintOrdinal = 0;
  transformKey.role = tgfx::VectorPaintSnapshot::Role::Base;
  const SVGPreparedLeafTransformTrack* transformTrack = nullptr;
  if (leafTransformTracks != nullptr) {
    auto iter = leafTransformTracks->find(transformKey);
    if (iter != leafTransformTracks->end()) {
      transformTrack = &iter->second;
    }
  }
  const SVGPreparedLeafPaintTrack* paintTrack = nullptr;
  if (leafPaintTracks != nullptr) {
    auto iter = leafPaintTracks->find(key);
    if (iter != leafPaintTracks->end()) {
      paintTrack = &iter->second;
    }
  }
  if (opacityTrack == nullptr && transformTrack == nullptr && paintTrack == nullptr) {
    return false;
  }
  out.closeElementStart();
  if (opacityTrack != nullptr && !opacityTrack->values.empty() &&
      opacityTrack->keyTimes.size() == opacityTrack->values.size() &&
      opacityTrack->timing.durationSeconds > 0) {
    out.openElement("animate");
    out.addRequiredAttribute("attributeName", "opacity");
    std::string values;
    for (size_t i = 0; i < opacityTrack->values.size(); ++i) {
      if (i > 0) {
        values += ';';
      }
      values += FloatToString(static_cast<float>(opacityTrack->values[i]));
    }
    out.addRequiredAttribute("values", values);
    std::string keyTimes;
    for (size_t i = 0; i < opacityTrack->keyTimes.size(); ++i) {
      if (i > 0) {
        keyTimes += ';';
      }
      keyTimes += FloatToString(static_cast<float>(opacityTrack->keyTimes[i]));
    }
    out.addRequiredAttribute("keyTimes", keyTimes);
    out.addAttribute("calcMode", "linear");
    out.addAttribute("dur",
                     FloatToString(static_cast<float>(opacityTrack->timing.durationSeconds)) + "s");
    if (!opacityTrack->timing.begin.empty()) {
      out.addAttribute("begin", opacityTrack->timing.begin);
    }
    if (opacityTrack->timing.repeatIndefinite) {
      out.addAttribute("repeatCount", "indefinite");
    }
    out.addAttribute("fill", "freeze");
    out.closeElementSelfClosing();
  }
  if (transformTrack != nullptr) {
    if (!emitTransformAnimates(out, *transformTrack)) {
      return false;
    }
  }
  if (paintTrack != nullptr && paintTrack->timing.durationSeconds > 0) {
    std::string keyTimes;
    for (size_t i = 0; i < paintTrack->keyTimes.size(); ++i) {
      if (i > 0) {
        keyTimes += ';';
      }
      keyTimes += FloatToString(static_cast<float>(paintTrack->keyTimes[i]));
    }
    if (paintTrack->hasColor) {
      WriteSampledPaintAnimate(out, paintTrack->stroke ? "stroke" : "fill", paintTrack->colors,
                               keyTimes, paintTrack->timing);
    }
    if (paintTrack->hasAlpha) {
      std::vector<std::string> values = {};
      values.reserve(paintTrack->alphas.size());
      for (double alpha : paintTrack->alphas) {
        values.push_back(FloatToString(static_cast<float>(alpha)));
      }
      WriteSampledPaintAnimate(out, paintTrack->stroke ? "stroke-opacity" : "fill-opacity", values,
                               keyTimes, paintTrack->timing);
    }
    if (paintTrack->hasWidth) {
      std::vector<std::string> values = {};
      values.reserve(paintTrack->strokeWidths.size());
      for (double width : paintTrack->strokeWidths) {
        values.push_back(FloatToString(static_cast<float>(width)));
      }
      WriteSampledPaintAnimate(out, "stroke-width", values, keyTimes, paintTrack->timing);
    }
  }
  if (textContent != nullptr && textContent[0] != '\0') {
    out.addTextContent(textContent);
  }
  out.closeElement();
  return true;
}

bool SVGPreparedEmitter::emitTransformAnimates(XMLBuilder& out,
                                               const SVGPreparedLeafTransformTrack& track) {
  if (track.matrices.empty() || track.keyTimes.size() != track.matrices.size() ||
      track.timing.durationSeconds <= 0) {
    return false;
  }
  if (track.matrixValues) {
    std::string values;
    std::string keyTimes;
    for (size_t i = 0; i < track.matrices.size(); ++i) {
      if (!FiniteMatrix(track.matrices[i])) {
        return false;
      }
      if (i > 0) {
        values += ';';
        keyTimes += ';';
      }
      values += MatrixString(track.matrices[i]);
      keyTimes += FloatToString(static_cast<float>(track.keyTimes[i]));
    }
    out.openElement("animate");
    out.addRequiredAttribute("attributeName", "transform");
    out.addRequiredAttribute("values", values);
    out.addRequiredAttribute("keyTimes", keyTimes);
    out.addAttribute("calcMode", "linear");
    out.addRequiredAttribute("dur",
                             FloatToString(static_cast<float>(track.timing.durationSeconds)) + "s");
    if (!track.timing.begin.empty()) {
      out.addAttribute("begin", track.timing.begin);
    }
    if (track.timing.repeatIndefinite) {
      out.addAttribute("repeatCount", "indefinite");
    }
    out.addAttribute("fill", "freeze");
    out.closeElementSelfClosing();
    return !out.failed();
  }
  std::vector<DecomposedMatrix> decomposed = {};
  decomposed.reserve(track.matrices.size());
  for (const auto& matrix : track.matrices) {
    if (!FiniteMatrix(matrix)) {
      return false;
    }
    auto value =
        DecomposeAffine(matrix.getScaleX(), matrix.getSkewY(), matrix.getSkewX(),
                        matrix.getScaleY(), matrix.getTranslateX(), matrix.getTranslateY());
    if (!decomposed.empty()) {
      constexpr double TwoPi = 6.28318530717958647692;
      double previous = decomposed.back().rotation;
      value.rotation =
          static_cast<float>(previous + std::remainder(value.rotation - previous, TwoPi));
    }
    decomposed.push_back(value);
  }
  std::string keyTimes;
  for (size_t i = 0; i < track.keyTimes.size(); ++i) {
    if (i > 0) {
      keyTimes += ';';
    }
    keyTimes += FloatToString(static_cast<float>(track.keyTimes[i]));
  }
  const char* types[] = {"translate", "rotate", "skewX", "scale"};
  for (size_t part = 0; part < 4; ++part) {
    out.openElement("animateTransform");
    out.addRequiredAttribute("attributeName", "transform");
    out.addRequiredAttribute("type", types[part]);
    out.addAttribute("additive", part == 0 ? "replace" : "sum");
    std::string values;
    for (size_t i = 0; i < decomposed.size(); ++i) {
      if (i > 0) {
        values += ';';
      }
      const auto& value = decomposed[i];
      if (part == 0) {
        values += FloatToString(value.translateX) + " " + FloatToString(value.translateY);
      } else if (part == 1) {
        values += FloatToString(static_cast<float>(value.rotation * 57.2957795130823208768));
      } else if (part == 2) {
        values += FloatToString(static_cast<float>(value.skew * 57.2957795130823208768));
      } else {
        values += FloatToString(value.scaleX) + " " + FloatToString(value.scaleY);
      }
    }
    out.addRequiredAttribute("values", values);
    out.addRequiredAttribute("keyTimes", keyTimes);
    out.addAttribute("calcMode", "linear");
    out.addAttribute("dur", FloatToString(static_cast<float>(track.timing.durationSeconds)) + "s");
    if (!track.timing.begin.empty()) {
      out.addAttribute("begin", track.timing.begin);
    }
    if (track.timing.repeatIndefinite) {
      out.addAttribute("repeatCount", "indefinite");
    }
    out.addAttribute("fill", "freeze");
    out.closeElementSelfClosing();
  }
  return true;
}

void SVGPreparedEmitter::paintAttributes(XMLBuilder& out, const tgfx::LayerPaint& paint,
                                         const PaintValue& value, bool stroke, float alpha) {
  out.addRequiredAttribute(stroke ? "stroke" : "fill", value.value);
  out.addRequiredAttribute(stroke ? "stroke-opacity" : "fill-opacity",
                           std::clamp(value.alpha * alpha, 0.0f, 1.0f));
  std::string style = {};
  if (stroke) {
    out.addRequiredAttribute("fill", "none");
    out.addRequiredAttribute("stroke-width", paint.stroke.width);
    const auto* cap = paint.stroke.cap == tgfx::LineCap::Round    ? "round"
                      : paint.stroke.cap == tgfx::LineCap::Square ? "square"
                                                                  : "butt";
    const auto* join = paint.stroke.join == tgfx::LineJoin::Round   ? "round"
                       : paint.stroke.join == tgfx::LineJoin::Bevel ? "bevel"
                                                                    : "miter";
    out.addRequiredAttribute("stroke-linecap", cap);
    out.addRequiredAttribute("stroke-linejoin", join);
    out.addRequiredAttribute("stroke-miterlimit", paint.stroke.miterLimit);
  }
  if (stroke && KeepsDashPattern() && currentPainter != nullptr &&
      currentPainter->nodeType() == NodeType::Stroke) {
    const auto* source = static_cast<const Stroke*>(currentPainter);
    auto dashes = BuildDashPattern(source);
    if (!dashes.empty()) {
      std::string pattern = {};
      for (size_t i = 0; i < dashes.size(); i++) {
        if (i > 0) {
          pattern += ',';
        }
        pattern += FloatToString(dashes[i]);
      }
      out.addAttribute("stroke-dasharray", pattern);
    }
    if (source->dashOffset != 0.0f) {
      out.addAttribute("stroke-dashoffset", FloatToString(source->dashOffset));
    }
  }
  if (!value.p3Value.empty()) {
    const char* property = stroke ? "stroke" : "fill";
    style += std::string(property) + ":" + value.value + ";";
    style += std::string(property) + ":" + value.p3Value + ";";
    style += std::string(property) + "-opacity:" + FloatToString(value.alpha * alpha) + ";";
  }
  if (paint.blendMode != tgfx::BlendMode::SrcOver) {
    const auto* blend = BlendString(paint.blendMode);
    if (blend) {
      if (!style.empty()) {
        style += ';';
      }
      style += std::string("mix-blend-mode:") + blend;
    }
  }
  if (!style.empty()) {
    out.addAttribute("style", style);
  }
}

bool SVGPreparedEmitter::emitAlignmentShape(XMLBuilder& out, const Geometry& geometry,
                                            const char* fill) {
  const auto* source = authoredElement(currentSourceTag);
  if (source != nullptr &&
      (source->nodeType() == NodeType::Rectangle || source->nodeType() == NodeType::Ellipse)) {
    tgfx::Rect rect = {};
    tgfx::Point corner = {};
    bool rounded = false;
    bool matched = false;
    if (source->nodeType() == NodeType::Ellipse) {
      matched = geometry.path.isOval(&rect);
    } else if (geometry.path.isRect(&rect)) {
      matched = true;
    } else {
      tgfx::RRect rrect = {};
      if (geometry.path.isRRect(&rrect) && rrect.type() == tgfx::RRect::Type::Simple) {
        rect = rrect.rect();
        corner = rrect.radii().front();
        rounded = corner.x > 0 || corner.y > 0;
        matched = true;
      }
    }
    if (matched && FiniteRect(rect) && !rect.isEmpty()) {
      bool circle = source->nodeType() == NodeType::Ellipse &&
                    std::fabs(rect.width() - rect.height()) < 1e-6f;
      const char* tag =
          circle ? "circle" : (source->nodeType() == NodeType::Ellipse ? "ellipse" : "rect");
      if (!open(out, tag)) {
        return false;
      }
      if (circle) {
        out.addRequiredAttribute("cx", rect.centerX());
        out.addRequiredAttribute("cy", rect.centerY());
        out.addRequiredAttribute("r", rect.width() / 2);
      } else if (source->nodeType() == NodeType::Ellipse) {
        out.addRequiredAttribute("cx", rect.centerX());
        out.addRequiredAttribute("cy", rect.centerY());
        out.addRequiredAttribute("rx", rect.width() / 2);
        out.addRequiredAttribute("ry", rect.height() / 2);
      } else {
        out.addAttributeIfNonZero("x", rect.left);
        out.addAttributeIfNonZero("y", rect.top);
        out.addRequiredAttribute("width", rect.width());
        out.addRequiredAttribute("height", rect.height());
        if (rounded) {
          out.addRequiredAttribute("rx", corner.x);
          out.addRequiredAttribute("ry", corner.y);
        }
      }
      if (fill != nullptr) {
        out.addRequiredAttribute("fill", fill);
      }
      const auto* stroke =
          currentPainter != nullptr && currentPainter->nodeType() == NodeType::Stroke
              ? static_cast<const Stroke*>(currentPainter)
              : nullptr;
      if (shapeAnimations != nullptr && shapeAnimations->HasShapeGeometryAnimates(source)) {
        out.closeElementStart();
        if (!shapeAnimations->WriteShapeGeometryAnimates(out, source, stroke)) {
          return false;
        }
        out.closeElement();
      } else {
        out.closeElementSelfClosing();
      }
      return true;
    }
  }
  std::string data = {};
  if (!serialize(geometry.path, &data) || !open(out, "path")) {
    return false;
  }
  out.addRequiredAttribute("d", data);
  const auto* rule =
      geometry.path.getFillType() == tgfx::PathFillType::EvenOdd ? "evenodd" : "nonzero";
  if (fill != nullptr) {
    out.addRequiredAttribute("fill", fill);
  } else {
    out.addRequiredAttribute("fill-rule", rule);
    out.addRequiredAttribute("clip-rule", rule);
  }
  out.closeElementSelfClosing();
  return true;
}

bool SVGPreparedEmitter::emitAlignmentClip(const Geometry& geometry, std::string* id,
                                           bool* isMask) {
  if (id == nullptr || isMask == nullptr) {
    return false;
  }
  const bool inverse = geometry.alignmentClip.isInverseFillType();
  *isMask = inverse && alignmentPrimitiveHost && currentSourceIsEllipse;
  if (*isMask) {
    // An animated ellipse keeps its element outside the shape: the doubled stroke is masked by a
    // white window with the authored ellipse punched out, matching the authored mask structure.
    tgfx::Rect window = geometry.bounds;
    if (!FiniteRect(window) || window.isEmpty()) {
      return report("prepared-coverage-unbounded",
                    "Inverse geometry requires a finite coverage window.", true);
    }
    *id = nextDefinition("mask");
    if (!open(*defs, "mask")) {
      return false;
    }
    defs->addRequiredAttribute("id", *id);
    defs->addRequiredAttribute("maskUnits", "userSpaceOnUse");
    defs->addRequiredAttribute("x", window.left);
    defs->addRequiredAttribute("y", window.top);
    defs->addRequiredAttribute("width", window.width());
    defs->addRequiredAttribute("height", window.height());
    defs->closeElementStart();
    if (!open(*defs, "rect")) {
      return false;
    }
    defs->addRequiredAttribute("x", window.left);
    defs->addRequiredAttribute("y", window.top);
    defs->addRequiredAttribute("width", window.width());
    defs->addRequiredAttribute("height", window.height());
    defs->addRequiredAttribute("fill", "#FFFFFF");
    defs->closeElementSelfClosing();
    if (!emitAlignmentShape(*defs, geometry, "#000000")) {
      return false;
    }
    defs->closeElement();
    return !failed();
  }
  Geometry clipGeometry = geometry;
  if (inverse) {
    tgfx::Path window = {};
    window.addRect(geometry.bounds);
    window.addPath(clipGeometry.alignmentClip, tgfx::PathOp::Intersect);
    clipGeometry.path = window;
  }
  *id = nextDefinition("clip");
  if (!open(*defs, "clipPath")) {
    return false;
  }
  defs->addRequiredAttribute("id", *id);
  defs->addRequiredAttribute("clipPathUnits", "userSpaceOnUse");
  defs->closeElementStart();
  if (!emitAlignmentShape(*defs, clipGeometry, nullptr)) {
    return false;
  }
  defs->closeElement();
  return !failed();
}

static std::vector<float> BuildDashPattern(const Stroke* stroke) {
  if (stroke == nullptr || stroke->dashes.empty()) {
    return {};
  }
  std::vector<float> pattern = stroke->dashes;
  if (pattern.size() % 2 != 0) {
    pattern.insert(pattern.end(), stroke->dashes.begin(), stroke->dashes.end());
  }
  if (stroke->cap != LineCap::Square) {
    return pattern;
  }
  float addedPaintLength = 0.0f;
  std::vector<float> simplified = {};
  for (size_t i = 0; i + 1 < pattern.size(); i += 2) {
    float painted = pattern[i];
    float unpainted = pattern[i + 1];
    if (unpainted <= stroke->width) {
      addedPaintLength += painted + unpainted;
    } else {
      simplified.push_back(painted + addedPaintLength);
      simplified.push_back(unpainted);
      addedPaintLength = 0.0f;
    }
  }
  return simplified;
}

static std::string DisplayP3ColorString(const tgfx::Color& color) {
  return "color(display-p3 " + FloatToString(color.red) + " " + FloatToString(color.green) + " " +
         FloatToString(color.blue) + ")";
}

const Text* SVGPreparedEmitter::authoredText(const void* tag) const {
  auto* element = authoredElement(tag);
  if (element == nullptr || element->nodeType() != NodeType::Text) {
    return nullptr;
  }
  return static_cast<const Text*>(element);
}

const Element* SVGPreparedEmitter::authoredElement(const void* tag) const {
  if (tag == nullptr || authoredSources == nullptr ||
      authoredSources->count(static_cast<const Node*>(tag)) == 0) {
    return nullptr;
  }
  return static_cast<const Element*>(tag);
}

bool SVGPreparedEmitter::hasPainterAnimates(bool stroked) const {
  if (shapeAnimations == nullptr) {
    return false;
  }
  const auto type = currentPainter == nullptr ? NodeType::Layer : currentPainter->nodeType();
  if (stroked) {
    return type == NodeType::Stroke &&
           shapeAnimations->HasPainterAnimates(nullptr, static_cast<const Stroke*>(currentPainter));
  }
  return type == NodeType::Fill &&
         shapeAnimations->HasPainterAnimates(static_cast<const Fill*>(currentPainter), nullptr);
}

const Repeater* SVGPreparedEmitter::copyRepeater(const tgfx::VectorDrawOp& op) const {
  for (const auto& copy : op.copyProvenance) {
    auto* element = authoredElement(copy.sourceTag);
    if (element != nullptr && element->nodeType() == NodeType::Repeater) {
      return static_cast<const Repeater*>(element);
    }
  }
  return nullptr;
}

bool SVGPreparedEmitter::hasCopyAlphaAnimates(const tgfx::VectorDrawOp& op) const {
  if (shapeAnimations == nullptr) {
    return false;
  }
  const auto* repeater = copyRepeater(op);
  return repeater != nullptr && shapeAnimations->HasRepeaterCopiesAnimates(repeater);
}

bool SVGPreparedEmitter::writeCopyAlphaAnimates(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                                bool stroked, float alpha) {
  const auto* repeater = copyRepeater(op);
  if (repeater == nullptr || shapeAnimations == nullptr) {
    return false;
  }
  for (const auto& copy : op.copyProvenance) {
    if (copy.sourceTag != repeater) {
      continue;
    }
    return shapeAnimations->WriteRepeaterCopyOpacityAnimates(
        out, repeater, copy.copyIndex, stroked ? 0.0f : alpha, stroked ? alpha : 0.0f, !stroked,
        stroked);
  }
  return false;
}

bool SVGPreparedEmitter::hasDataAnimates(const Element* source) const {
  if (shapeAnimations == nullptr || source == nullptr) {
    return false;
  }
  if (source->nodeType() == NodeType::Path) {
    return shapeAnimations->HasPathPointAnimates(source);
  }
  if (source->nodeType() == NodeType::Polystar) {
    return shapeAnimations->HasPolystarDataAnimates(source);
  }
  return false;
}

bool SVGPreparedEmitter::writeDataAnimates(XMLBuilder& out, const Element* source) {
  if (shapeAnimations == nullptr || source == nullptr) {
    return false;
  }
  if (source->nodeType() == NodeType::Path) {
    const auto* path = static_cast<const Path*>(source);
    return shapeAnimations->WritePathDataAnimates(out, source, path->renderPosition(),
                                                  path->renderScale());
  }
  return shapeAnimations->WritePolystarDataAnimates(out, source);
}

bool SVGPreparedEmitter::writePainterAnimates(XMLBuilder& out, bool stroked, float alpha) {
  const auto type = currentPainter == nullptr ? NodeType::Layer : currentPainter->nodeType();
  if (stroked) {
    return type == NodeType::Stroke &&
           shapeAnimations->WritePainterAnimates(out, nullptr,
                                                 static_cast<const Stroke*>(currentPainter), alpha);
  }
  return type == NodeType::Fill &&
         shapeAnimations->WritePainterAnimates(out, static_cast<const Fill*>(currentPainter),
                                               nullptr, alpha);
}

bool SVGPreparedEmitter::KeepsDashPattern() const {
  if (currentPainter == nullptr || currentPainter->nodeType() != NodeType::Stroke) {
    return false;
  }
  const auto* stroke = static_cast<const Stroke*>(currentPainter);
  return !stroke->dashAdaptive;
}

bool SVGPreparedEmitter::emitPrimitive(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                       size_t paintIndex, size_t glyphIndex,
                                       const Geometry& geometry, const PaintValue& value,
                                       float alpha, bool* emitted) {
  *emitted = false;
  if (primitiveExclusions != nullptr && primitiveExclusions->count(op.sourceTag) != 0) {
    return true;
  }
  for (const auto& dependency : op.dependencies) {
    if (dependency.kind != tgfx::VectorGeometryDependency::Kind::GroupTransform &&
        dependency.kind != tgfx::VectorGeometryDependency::Kind::Repeater) {
      return true;
    }
  }
  // A repeater copy keeps its primitive host: the prepared matrix already carries the copy
  // transform, and copyProvenance preserves the authored copyOrder for the emitted element.
  auto* source = authoredElement(op.sourceTag);
  if (source == nullptr) {
    return true;
  }
  auto type = source->nodeType();
  if (type != NodeType::Rectangle && type != NodeType::Ellipse) {
    return true;
  }
  tgfx::Rect rect = {};
  tgfx::Point corner = {};
  bool rounded = false;
  if (type == NodeType::Ellipse) {
    if (!geometry.path.isOval(&rect)) {
      return true;
    }
  } else if (geometry.path.isRect(&rect)) {
  } else {
    tgfx::RRect rrect = {};
    if (!geometry.path.isRRect(&rrect) || rrect.type() != tgfx::RRect::Type::Simple) {
      return true;
    }
    rect = rrect.rect();
    corner = rrect.radii().front();
    rounded = corner.x > 0 || corner.y > 0;
  }
  if (!FiniteRect(rect) || rect.isEmpty()) {
    return true;
  }
  std::string clipId = {};
  bool clipIsMask = false;
  if (geometry.needsAlignmentClip && !emitAlignmentClip(geometry, &clipId, &clipIsMask)) {
    return false;
  }
  const auto* alignmentStroke =
      currentPainter != nullptr && currentPainter->nodeType() == NodeType::Stroke
          ? static_cast<const Stroke*>(currentPainter)
          : nullptr;
  if (alignmentPrimitiveHost && currentSourceIsRectangle && alignmentStroke != nullptr &&
      alignmentStroke->align != StrokeAlign::Center) {
    // A primitive keeps its authored element: the alignment half is expressed by insetting the
    // rectangle or ellipse instead of clipping a doubled stroke.
    float insetX = rect.left;
    float insetY = rect.top;
    float insetWidth = rect.width();
    float insetHeight = rect.height();
    float insetCorner = corner.x;
    ApplyStrokeBoxInset(alignmentStroke, insetX, insetY, insetWidth, insetHeight,
                        rounded ? &insetCorner : nullptr);
    rect = tgfx::Rect::MakeXYWH(insetX, insetY, insetWidth, insetHeight);
    if (rounded) {
      corner = tgfx::Point::Make(insetCorner, insetCorner);
    }
  }
  bool circle = type == NodeType::Ellipse && std::fabs(rect.width() - rect.height()) < 1e-6f;
  const char* tag = circle ? "circle" : (type == NodeType::Ellipse ? "ellipse" : "rect");
  if (!open(out, tag)) {
    return false;
  }
  leafAttributes(out, op, paintIndex, glyphIndex, op.matrix);
  if (circle) {
    out.addRequiredAttribute("cx", rect.centerX());
    out.addRequiredAttribute("cy", rect.centerY());
    out.addRequiredAttribute("r", rect.width() / 2);
  } else if (type == NodeType::Ellipse) {
    out.addRequiredAttribute("cx", rect.centerX());
    out.addRequiredAttribute("cy", rect.centerY());
    out.addRequiredAttribute("rx", rect.width() / 2);
    out.addRequiredAttribute("ry", rect.height() / 2);
  } else {
    out.addAttributeIfNonZero("x", rect.left);
    out.addAttributeIfNonZero("y", rect.top);
    out.addRequiredAttribute("width", rect.width());
    out.addRequiredAttribute("height", rect.height());
    if (rounded) {
      out.addRequiredAttribute("rx", corner.x);
      out.addRequiredAttribute("ry", corner.y);
    }
  }
  if (!clipId.empty()) {
    out.addRequiredAttribute(clipIsMask ? "mask" : "clip-path", "url(#" + clipId + ")");
  }
  auto emittedPaint = op.paints[paintIndex];
  if (geometry.needsAlignmentClip) {
    emittedPaint.stroke.width *= 2;
  }
  paintAttributes(out, emittedPaint, value, geometry.svgStroke, alpha);
  const bool stroked = emittedPaint.style == tgfx::PaintStyle::Stroke;
  bool hasShapeAnimation =
      shapeAnimations != nullptr && shapeAnimations->HasShapeGeometryAnimates(source);
  bool hasPainterAnimation = hasPainterAnimates(stroked);
  const bool hasCopyAnimation = hasCopyAlphaAnimates(op);
  if (!hasShapeAnimation && !hasPainterAnimation && !hasCopyAnimation) {
    out.closeElementSelfClosing();
  } else {
    out.closeElementStart();
    if (hasShapeAnimation &&
        !shapeAnimations->WriteShapeGeometryAnimates(
            out, source, stroked ? static_cast<const Stroke*>(currentPainter) : nullptr)) {
      return false;
    }
    if (hasPainterAnimation && !writePainterAnimates(out, stroked, alpha)) {
      return false;
    }
    if (hasCopyAnimation && !writeCopyAlphaAnimates(out, op, stroked, alpha)) {
      return false;
    }
    out.closeElement();
  }
  *emitted = true;
  return checkOutput(out);
}

bool SVGPreparedEmitter::emitPath(XMLBuilder& out, const tgfx::VectorDrawOp& op, size_t paintIndex,
                                  size_t glyphIndex, const Geometry& geometry,
                                  const PaintValue& value, float alpha,
                                  const tgfx::Matrix& placement) {
  if (geometry.coverage.isEmpty() || value.empty) {
    return true;
  }
  if (value.bake) {
    return emitBake(out, op, paintIndex, glyphIndex, geometry, alpha);
  }
  bool primitive = false;
  if (!emitPrimitive(out, op, paintIndex, glyphIndex, geometry, value, alpha, &primitive)) {
    return false;
  }
  if (primitive) {
    return true;
  }
  std::string clipId = {};
  bool clipIsMask = false;
  if (geometry.needsAlignmentClip && !emitAlignmentClip(geometry, &clipId, &clipIsMask)) {
    return false;
  }
  std::string path = {};
  if (!serialize(geometry.path, &path) || !open(out, "path")) {
    return false;
  }
  leafAttributes(out, op, paintIndex, glyphIndex, placement);
  out.addRequiredAttribute("d", path);
  out.addRequiredAttribute("fill-rule", geometry.path.getFillType() == tgfx::PathFillType::EvenOdd
                                            ? "evenodd"
                                            : "nonzero");
  auto emittedPaint = op.paints[paintIndex];
  if (geometry.needsAlignmentClip) {
    emittedPaint.stroke.width *= 2;
    out.addRequiredAttribute(clipIsMask ? "mask" : "clip-path", "url(#" + clipId + ")");
  }
  paintAttributes(out, emittedPaint, value, geometry.svgStroke, alpha);
  const bool stroked = emittedPaint.style == tgfx::PaintStyle::Stroke;
  const auto* source = authoredElement(op.sourceTag);
  const bool dataAnimated = hasDataAnimates(source);
  const bool copyAnimated = hasCopyAlphaAnimates(op);
  if (!attachLeafAnimations(out, lastLeafKey)) {
    if (!hasPainterAnimates(stroked) && !dataAnimated && !copyAnimated) {
      out.closeElementSelfClosing();
    } else {
      out.closeElementStart();
      if (dataAnimated && !writeDataAnimates(out, source)) {
        return false;
      }
      if (hasPainterAnimates(stroked) && !writePainterAnimates(out, stroked, alpha)) {
        return false;
      }
      if (copyAnimated && !writeCopyAlphaAnimates(out, op, stroked, alpha)) {
        return false;
      }
      out.closeElement();
    }
  }
  return checkOutput(out);
}

bool SVGPreparedEmitter::emitBake(XMLBuilder& out, const tgfx::VectorDrawOp& op, size_t paintIndex,
                                  size_t glyphIndex, const Geometry& geometry, float alpha) {
  if (options.staticPolicy == SVGStaticExportPolicy::VectorOnly) {
    return report("prepared-effect-bitmap-forbidden",
                  "This prepared paint requires a new effect bitmap under VectorOnly.", true);
  }
  const auto& paint = op.paints[paintIndex];
  if (paint.shader == nullptr) {
    return report("prepared-shader-missing", "Prepared bake requires its actual retained shader.",
                  true);
  }
  if (!std::isfinite(options.rasterScale) || options.rasterScale <= 0 || options.rasterScale > 4) {
    return report("prepared-raster-scale", "Prepared bake pixel scale is outside its fixed range.",
                  true);
  }
  auto bounds = geometry.bounds;
  if (bounds.isEmpty() || (!coverageBounds.isEmpty() && !bounds.intersect(coverageBounds))) {
    return true;
  }
  auto pixelScale = options.rasterScale * resolutionScale;
  auto widthValue = std::ceil(static_cast<double>(bounds.width()) * pixelScale);
  auto heightValue = std::ceil(static_cast<double>(bounds.height()) * pixelScale);
  if (!std::isfinite(widthValue) || !std::isfinite(heightValue) || widthValue <= 0 ||
      heightValue <= 0 || widthValue > std::numeric_limits<int>::max() ||
      heightValue > std::numeric_limits<int>::max()) {
    return report("prepared-bake-dimensions", "Prepared bake dimensions cannot be represented.",
                  true);
  }
  auto width = static_cast<int>(widthValue);
  auto height = static_cast<int>(heightValue);
  ImageResourceLimits limits = {};
  if (!reserveImage(width, height, &limits)) {
    return false;
  }
  auto* context = gpu ? gpu->lockContext() : nullptr;
  if (!context) {
    return report("prepared-bake-context", "Prepared bake requires a compatible GPU context.",
                  true);
  }
  auto surface = tgfx::Surface::Make(context, width, height);
  if (!surface) {
    gpu->unlock();
    return report("prepared-bake-surface", "Prepared bake surface allocation failed.", true);
  }
  auto* canvas = surface->getCanvas();
  auto matrix = tgfx::Matrix::MakeTrans(-bounds.left, -bounds.top);
  matrix.postScale(pixelScale, pixelScale);
  canvas->setMatrix(matrix);
  tgfx::Paint shaderPaint = {};
  shaderPaint.setAlpha(1);
  shaderPaint.setShader(paint.shader);
  if (geometry.unexpandedStroke ||
      (geometry.bitmapCoverage && paint.style == tgfx::PaintStyle::Stroke)) {
    shaderPaint.setStyle(tgfx::PaintStyle::Stroke);
    shaderPaint.setStrokeWidth(paint.stroke.width * (geometry.needsAlignmentClip ? 2.0f : 1.0f));
    shaderPaint.setLineCap(paint.stroke.cap);
    shaderPaint.setLineJoin(paint.stroke.join);
    shaderPaint.setMiterLimit(paint.stroke.miterLimit);
  }
  if (geometry.bitmapCoverage) {
    canvas->drawTextBlob(geometry.bitmapCoverage, 0, 0, shaderPaint);
  } else if (geometry.unexpandedStroke) {
    if (geometry.needsAlignmentClip) {
      canvas->clipPath(geometry.alignmentClip);
    }
    canvas->drawPath(geometry.path, shaderPaint);
  } else {
    canvas->drawPath(geometry.coverage, shaderPaint);
  }
  auto resource = SnapshotSurfaceResource(surface, limits);
  surface.reset();
  gpu->unlock();
  if (resource.state != ResourceState::Ready || resource.encodedData == nullptr) {
    return report("prepared-bake-readback", "Prepared bake failed: " + resource.reason, true);
  }
  if (!budget->consume(SVGBudgetKind::EncodedBytes, resource.encodedData->size())) {
    return false;
  }
  auto uri = "data:" + resource.mimeType + ";base64,";
  auto bytes = resource.encodedData->size();
  if (bytes >
      (options.budget.maxOutputBytes - std::min(size_t{64}, options.budget.maxOutputBytes)) / 4 *
          3) {
    return report("budget-exceeded", "Prepared bake URI exceeds its output limit.", true);
  }
  uri += Base64Encode(resource.encodedData->bytes(), bytes);
  if (!open(out, "image")) {
    return false;
  }
  leafAttributes(out, op, paintIndex, glyphIndex, op.matrix);
  out.addRequiredAttribute("x", bounds.left);
  out.addRequiredAttribute("y", bounds.top);
  out.addRequiredAttribute("width", bounds.width());
  out.addRequiredAttribute("height", bounds.height());
  out.addRequiredAttribute("preserveAspectRatio", "none");
  out.addRequiredAttribute("href", uri);
  const auto& snapshot = op.paintSnapshots[paintIndex];
  out.addRequiredAttribute(
      "opacity", std::clamp(snapshot.scopePainterAlpha * snapshot.glyphAlpha * alpha, 0.0f, 1.0f));
  if (paint.blendMode != tgfx::BlendMode::SrcOver) {
    out.addRequiredAttribute("style",
                             std::string("mix-blend-mode:") + BlendString(paint.blendMode));
  }
  out.closeElementSelfClosing();
  return checkOutput(out);
}

const Font* SVGPreparedEmitter::authorFont(const tgfx::Font& font) const {
  if (!frame) {
    return nullptr;
  }
  for (const auto& instance : frame->instances) {
    if (instance->instancePath != instancePath) {
      continue;
    }
    auto author = instance->actors.authorFonts.find(font.getTypeface().get());
    return author == instance->actors.authorFonts.end() ? nullptr : author->second;
  }
  return nullptr;
}

const Woff2FontResult* SVGPreparedEmitter::matchedFont(const tgfx::Font& font,
                                                       tgfx::GlyphID glyph) const {
  if (!options.embedFontsAsWoff2 || !woff2Fonts || glyph == 0 || font.hasColor() ||
      !font.getTypeface() || font.getTypeface()->unitsPerEm() <= 0) {
    return nullptr;
  }
  const auto* author = authorFont(font);
  if (!author || glyph > author->glyphs.size() || author->glyphs[glyph - 1] == nullptr ||
      author->glyphs[glyph - 1]->path == nullptr) {
    return nullptr;
  }
  auto result = woff2Fonts->find(author);
  if (result == woff2Fonts->end() || result->second.familyName.empty() ||
      result->second.woff2Data.empty() || result->second.unitsPerEm == 0 ||
      !std::isfinite(result->second.designScale) || result->second.designScale <= 0) {
    return nullptr;
  }
  return &result->second;
}

// Counts the Unicode scalar values of a UTF-8 string so the authored text can be compared with the
// prepared glyph count. A string whose codepoints and glyphs disagree cannot be re-typeset as one
// <text> without changing the visible characters.
static size_t Utf8CodepointCount(const std::string& text) {
  size_t count = 0;
  for (size_t i = 0; i < text.size(); i++) {
    auto byte = static_cast<unsigned char>(text[i]);
    if ((byte & 0xC0) == 0x80) {
      continue;
    }
    count++;
  }
  return count;
}

// Native keeps the authored string so the target can re-typeset it; the prepared glyphs only
// supply the line origin and the paint. Only a single-line run of one family qualifies, because a
// wrapped or mixed-family string needs per-line or per-run hosts. The authored string is also only
// reusable when the actual glyph layout follows the run's own advances: a sparse positions array or
// per-glyph placement would be replaced by the target's typesetting, so the run must fall back to
// Fidelity instead of claiming Native.
bool SVGPreparedEmitter::canEmitNativeText(const tgfx::VectorDrawOp& op, size_t paintIndex,
                                           size_t glyphIndex, const tgfx::GlyphRun& run) const {
  const auto* source = authoredText(op.sourceTag);
  if (source == nullptr || source->text.empty() || source->text.find('\n') != std::string::npos ||
      source->glyphRuns.size() > 1) {
    return false;
  }
  if (options.textMode != SVGTextExportMode::Native) {
    return false;
  }
  if (!source->glyphRuns.empty() && run.glyphCount != source->glyphRuns.front()->glyphs.size()) {
    return false;
  }
  // Every authored character must map to exactly one prepared glyph, otherwise ligatures or
  // combining marks would be re-shaped into a different sequence.
  if (Utf8CodepointCount(source->text) != run.glyphCount) {
    return false;
  }
  const auto& paint = op.paints[paintIndex];
  if (paint.pathEffect || paint.strokeAlign != tgfx::StrokeAlign::Center) {
    return false;
  }
  auto tolerance =
      std::isfinite(options.animation.maxPositionError) && options.animation.maxPositionError > 0
          ? options.animation.maxPositionError
          : 0.25f;
  // An embedded or externally supplied face is not installed in the viewer, so a readable string
  // would be reshaped with a different typeface. Such content must use the Fidelity glyph output.
  auto typeface = run.font.getTypeface();
  if (typeface != nullptr && frame != nullptr) {
    for (const auto& instance : frame->instances) {
      if (instance == nullptr || instance->instancePath != instancePath) {
        continue;
      }
      auto font = instance->actors.authorFonts.find(typeface.get());
      if (font == instance->actors.authorFonts.end()) {
        continue;
      }
      const auto* resource = font->second;
      if (resource != nullptr && (!resource->glyphs.empty() || !resource->file.empty())) {
        return false;
      }
      break;
    }
  }
  auto origin = GlyphMatrix(run, 0);
  if (origin.getScaleX() != 1 || origin.getScaleY() != 1 || origin.getSkewX() != 0 ||
      origin.getSkewY() != 0) {
    return false;
  }
  // The target lays the string out from the run's own advances, so the prepared placement must
  // match that sequence. A moved, rotated or sparse-positioned glyph would drop its placement.
  double expectedX = origin.getTranslateX();
  for (size_t index = 0; index < run.glyphCount; index++) {
    auto matrix = GlyphMatrix(run, index);
    if (matrix.getScaleX() != 1 || matrix.getScaleY() != 1 || matrix.getSkewX() != 0 ||
        matrix.getSkewY() != 0) {
      return false;
    }
    if (index > 0) {
      expectedX += run.font.getAdvance(run.glyphs[index - 1]);
    }
    if (std::fabs(matrix.getTranslateX() - expectedX) > tolerance ||
        std::fabs(matrix.getTranslateY() - origin.getTranslateY()) > tolerance) {
      return false;
    }
  }
  for (size_t index = 0; index < run.glyphCount; index++) {
    auto leafGlyph = glyphIndex + index;
    SVGPreparedLeafKey baseKey = {op.sourceTag,       op.painterTag,
                                  op.geometryOrdinal, 0,
                                  leafGlyph,          tgfx::VectorPaintSnapshot::Role::Base};
    if (leafTransformTracks != nullptr && leafTransformTracks->count(baseKey) != 0) {
      return false;
    }
    for (size_t ordinal = 0; ordinal < op.paintSnapshots.size(); ordinal++) {
      SVGPreparedLeafKey paintKey = {op.sourceTag, op.painterTag, op.geometryOrdinal,
                                     ordinal,      leafGlyph,     op.paintSnapshots[ordinal].role};
      if (leafOpacityTracks != nullptr && leafOpacityTracks->count(paintKey) != 0) {
        return false;
      }
      if (leafPaintTracks != nullptr && leafPaintTracks->count(paintKey) != 0) {
        return false;
      }
    }
  }
  return true;
}

bool SVGPreparedEmitter::emitNativeText(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                        size_t paintIndex, size_t glyphIndex,
                                        const tgfx::GlyphRun& run, const Geometry& geometry,
                                        const PaintValue& value, float alpha) {
  const auto* source = authoredText(op.sourceTag);
  if (source == nullptr) {
    return false;
  }
  auto matrix = GlyphMatrix(run, 0);
  auto x = matrix.getTranslateX();
  auto y = matrix.getTranslateY();
  auto fontSize = source->renderFontSize();
  if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(fontSize) || fontSize <= 0) {
    return report("prepared-native-size", "Native text placement must be finite.", true);
  }
  if (!open(out, "text")) {
    return false;
  }
  leafAttributes(out, op, paintIndex, glyphIndex, op.matrix);
  out.addRequiredAttribute("x", x);
  out.addRequiredAttribute("y", y);
  if (!source->fontFamily.empty()) {
    if (source->fontFamily.find_first_of(" \t") != std::string::npos) {
      out.addAttribute("font-family", "'" + source->fontFamily + "'");
    } else {
      out.addAttribute("font-family", source->fontFamily);
    }
  }
  out.addRequiredAttribute("font-size", fontSize);
  if (source->fontStyle.find("Bold") != std::string::npos || source->fauxBold) {
    out.addAttribute("font-weight", "bold");
  }
  if (source->fontStyle.find("Italic") != std::string::npos || source->fauxItalic) {
    out.addAttribute("font-style", "italic");
  }
  if (source->text.find_first_of(" \t\n\r") != std::string::npos) {
    out.addAttribute("xml:space", "preserve");
  }
  if (HasRTLParagraphBase(source->text)) {
    out.addAttribute("direction", "rtl");
  }
  paintAttributes(out, op.paints[paintIndex], value, geometry.svgStroke, alpha);
  out.closeElementWithText(source->text);
  return checkOutput(out);
}

// A whole prepared run can stay one <text> element when every glyph is placed by translation only,
// shares the embedded face and carries no per-glyph track. This matches the authored x/y list form
// instead of exploding the run into one element per glyph.
bool SVGPreparedEmitter::canEmitTextRun(const tgfx::VectorDrawOp& op, size_t paintIndex,
                                        size_t glyphIndex, const tgfx::GlyphRun& run) const {
  if (run.glyphCount < 2 || run.font.getSize() <= 0 ||
      options.textMode != SVGTextExportMode::Fidelity) {
    return false;
  }
  const auto& paint = op.paints[paintIndex];
  if (paint.pathEffect || paint.strokeAlign != tgfx::StrokeAlign::Center || run.font.hasColor()) {
    return false;
  }
  for (size_t index = 0; index < run.glyphCount; index++) {
    auto matrix = GlyphMatrix(run, index);
    if (matrix.getScaleX() != 1 || matrix.getScaleY() != 1 || matrix.getSkewX() != 0 ||
        matrix.getSkewY() != 0) {
      return false;
    }
    if (matchedFont(run.font, run.glyphs[index]) == nullptr) {
      return false;
    }
    auto leafGlyph = glyphIndex + index;
    SVGPreparedLeafKey baseKey = {op.sourceTag,       op.painterTag,
                                  op.geometryOrdinal, 0,
                                  leafGlyph,          tgfx::VectorPaintSnapshot::Role::Base};
    if (leafTransformTracks != nullptr && leafTransformTracks->count(baseKey) != 0) {
      return false;
    }
    for (size_t ordinal = 0; ordinal < op.paintSnapshots.size(); ordinal++) {
      SVGPreparedLeafKey paintKey = {op.sourceTag, op.painterTag, op.geometryOrdinal,
                                     ordinal,      leafGlyph,     op.paintSnapshots[ordinal].role};
      if (leafOpacityTracks != nullptr && leafOpacityTracks->count(paintKey) != 0) {
        return false;
      }
      if (leafPaintTracks != nullptr && leafPaintTracks->count(paintKey) != 0) {
        return false;
      }
    }
  }
  return true;
}

bool SVGPreparedEmitter::emitTextRun(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                     size_t paintIndex, size_t glyphIndex,
                                     const tgfx::GlyphRun& run, const Geometry& geometry,
                                     const PaintValue& value, float alpha) {
  const auto* result = matchedFont(run.font, run.glyphs[0]);
  const auto* author = authorFont(run.font);
  if (result == nullptr || author == nullptr || run.font.getTypeface() == nullptr) {
    return false;
  }
  auto scale = run.font.getSize() / static_cast<float>(run.font.getTypeface()->unitsPerEm());
  auto fontSize = scale * static_cast<float>(result->unitsPerEm) / result->designScale;
  if (!std::isfinite(fontSize) || fontSize <= 0 || !std::isfinite(scale)) {
    return report("prepared-woff2-size", "Prepared font unit conversion is invalid.", true);
  }
  std::string xList = {};
  std::string yList = {};
  std::string text = {};
  for (size_t index = 0; index < run.glyphCount; index++) {
    auto matrix = GlyphMatrix(run, index);
    if (!FiniteMatrix(matrix)) {
      return report("prepared-glyph-transform", "Prepared glyph positions must be finite.", true);
    }
    const auto* glyph = author->glyphs[run.glyphs[index] - 1];
    pagx::Point offset = glyph != nullptr ? glyph->offset : pagx::Point{};
    auto x = matrix.getTranslateX() + offset.x * scale;
    auto y = matrix.getTranslateY() + offset.y * scale;
    if (!std::isfinite(x) || !std::isfinite(y)) {
      return report("prepared-glyph-transform", "Prepared glyph placement must be finite.", true);
    }
    if (index > 0) {
      xList += ' ';
      yList += ' ';
    }
    xList += FloatToString(x);
    yList += FloatToString(y);
    text += GlyphCharacter(run.glyphs[index]);
  }
  if (!open(out, "text")) {
    return false;
  }
  leafAttributes(out, op, paintIndex, glyphIndex, op.matrix);
  out.addRequiredAttribute("x", xList);
  out.addRequiredAttribute("y", yList);
  out.addRequiredAttribute("font-family", result->familyName);
  out.addRequiredAttribute("font-size", fontSize);
  out.addRequiredAttribute("font-kerning", "none");
  out.addRequiredAttribute("font-variant-ligatures", "none");
  if (run.font.isFauxBold()) {
    out.addAttribute("font-weight", "bold");
  }
  if (run.font.isFauxItalic()) {
    out.addAttribute("font-style", "italic");
  }
  const auto* source = authoredText(op.sourceTag);
  if (source != nullptr && source->text.find_first_of(" \t\n\r") != std::string::npos) {
    out.addAttribute("xml:space", "preserve");
  }
  paintAttributes(out, op.paints[paintIndex], value, geometry.svgStroke, alpha);
  out.closeElementWithText(text);
  return checkOutput(out);
}

bool SVGPreparedEmitter::emitWoff2Glyph(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                        size_t paintIndex, size_t glyphIndex,
                                        const tgfx::GlyphRun& run, size_t runIndex,
                                        const tgfx::Matrix& matrix, const Geometry& geometry,
                                        const PaintValue& value, float alpha,
                                        const tgfx::Matrix& placement) {
  const auto* result = matchedFont(run.font, run.glyphs[runIndex]);
  if (result == nullptr || leafTransformTracks != nullptr || matrix.getScaleX() != 1 ||
      matrix.getScaleY() != 1 || matrix.getSkewX() != 0 || matrix.getSkewY() != 0 || value.bake ||
      op.paints[paintIndex].pathEffect ||
      op.paints[paintIndex].strokeAlign != tgfx::StrokeAlign::Center) {
    return emitPath(out, op, paintIndex, glyphIndex, geometry, value, alpha, placement);
  }
  auto scale = run.font.getSize() / static_cast<float>(run.font.getTypeface()->unitsPerEm());
  auto fontSize = scale * static_cast<float>(result->unitsPerEm) / result->designScale;
  const auto* author = authorFont(run.font);
  const auto offset = author->glyphs[run.glyphs[runIndex] - 1]->offset;
  auto x = matrix.getTranslateX() + offset.x * scale;
  auto y = matrix.getTranslateY() + offset.y * scale;
  if (!std::isfinite(fontSize) || fontSize <= 0 || !std::isfinite(x) || !std::isfinite(y)) {
    return report("prepared-woff2-size", "Prepared font unit conversion is invalid.", true);
  }
  if (!open(out, "text")) {
    return false;
  }
  leafAttributes(out, op, paintIndex, glyphIndex, placement);
  out.addRequiredAttribute("x", x);
  out.addRequiredAttribute("y", y);
  out.addRequiredAttribute("font-family", result->familyName);
  out.addRequiredAttribute("font-size", fontSize);
  out.addRequiredAttribute("font-kerning", "none");
  out.addRequiredAttribute("font-variant-ligatures", "none");
  // The embedded face is the regular weight only, so faux flags have to travel as CSS.
  if (run.font.isFauxBold()) {
    out.addAttribute("font-weight", "bold");
  }
  if (run.font.isFauxItalic()) {
    out.addAttribute("font-style", "italic");
  }
  paintAttributes(out, op.paints[paintIndex], value, geometry.svgStroke, alpha);
  auto glyphText = GlyphCharacter(run.glyphs[runIndex]);
  if (!attachLeafAnimations(out, lastLeafKey, glyphText.c_str())) {
    out.closeElementWithText(glyphText);
  }
  return checkOutput(out);
}

bool SVGPreparedEmitter::emitBitmapGlyph(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                         size_t paintIndex, size_t glyphIndex,
                                         const tgfx::GlyphRun& run, size_t runIndex,
                                         const tgfx::Matrix& matrix, float alpha) {
  auto glyphID = run.glyphs[runIndex];
  auto glyphFont = run.font;
  if (glyphFont.hasColor()) {
    glyphFont.setFauxBold(false);
  }
  if (glyphID == 0 || glyphFont.getBounds(glyphID).isEmpty()) {
    return true;
  }
  const auto& paint = op.paints[paintIndex];
  const bool stroked = !glyphFont.hasColor() && paint.style == tgfx::PaintStyle::Stroke;
  std::shared_ptr<tgfx::Image> image = nullptr;
  tgfx::Matrix imageMatrix = tgfx::Matrix::I();
  for (const auto& entry : glyphImages) {
    if (entry.font == glyphFont && entry.glyph == glyphID && entry.stroked == stroked &&
        (!stroked || entry.stroke == paint.stroke)) {
      image = entry.image;
      imageMatrix = entry.matrix;
      break;
    }
  }
  if (!image) {
    const auto* stroke = stroked ? &paint.stroke : nullptr;
    auto codec = glyphFont.getImage(glyphID, stroke, &imageMatrix);
    if (!codec) {
      return report("prepared-glyph-image", "A nonempty prepared glyph has no image or outline.",
                    true);
    }
    ImageResourceLimits limits = {};
    limits.maxPixels = budget->remaining(SVGBudgetKind::RasterPixels);
    limits.maxEncodedBytes = budget->remaining(SVGBudgetKind::EncodedBytes);
    limits.maxPixelBytes = limits.maxPixels > std::numeric_limits<size_t>::max() / 4
                               ? std::numeric_limits<size_t>::max()
                               : limits.maxPixels * 4;
    if (!CheckImageResourceBudget(codec->width(), codec->height(), limits, true)) {
      return report("budget-exceeded", "Prepared glyph image exceeds allocation limits.", true);
    }
    image = tgfx::Image::MakeFrom(codec);
    if (!image) {
      return report("prepared-glyph-image", "Prepared glyph image creation failed.", true);
    }
    GlyphImageEntry entry = {};
    entry.font = glyphFont;
    entry.glyph = glyphID;
    entry.stroked = stroked;
    entry.stroke = paint.stroke;
    entry.matrix = imageMatrix;
    entry.image = image;
    glyphImages.push_back(std::move(entry));
  }
  if (!FiniteMatrix(imageMatrix)) {
    return report("prepared-glyph-transform", "Prepared glyph image placement must be finite.",
                  true);
  }
  auto* resource = imageResource(image);
  if (!resource) {
    return false;
  }
  imageMatrix.postConcat(matrix);
  const auto& snapshot = op.paintSnapshots[paintIndex];
  if (run.font.hasColor() && (paint.shader == nullptr || snapshot.shaderIsSolid)) {
    imageMatrix.postConcat(op.matrix);
    if (!FiniteMatrix(imageMatrix)) {
      return report("prepared-glyph-transform", "Prepared glyph image transform overflowed.", true);
    }
    if (!open(out, "image")) {
      return false;
    }
    leafAttributes(out, op, paintIndex, glyphIndex, imageMatrix);
    out.addRequiredAttribute("width", resource->resource.width);
    out.addRequiredAttribute("height", resource->resource.height);
    out.addRequiredAttribute("preserveAspectRatio", "none");
    out.addRequiredAttribute("href", resource->uri);
    auto sourceAlpha = snapshot.shaderIsSolid ? snapshot.shaderSolidColor.alpha : 1.0f;
    if (!std::isfinite(sourceAlpha)) {
      return report("prepared-folded-color", "Prepared folded shader RGBA must be finite.", true);
    }
    out.addRequiredAttribute("opacity",
                             std::clamp(snapshot.scopePainterAlpha * snapshot.glyphAlpha * alpha *
                                            std::clamp(sourceAlpha, 0.0f, 1.0f),
                                        0.0f, 1.0f));
    if (paint.blendMode != tgfx::BlendMode::SrcOver) {
      out.addRequiredAttribute("style",
                               std::string("mix-blend-mode:") + BlendString(paint.blendMode));
    }
    if (!attachLeafAnimations(out, lastLeafKey)) {
      out.closeElementSelfClosing();
    }
    return checkOutput(out);
  }
  auto bounds = imageMatrix.mapRect(tgfx::Rect::MakeWH(
      static_cast<float>(resource->resource.width), static_cast<float>(resource->resource.height)));
  if (!FiniteRect(bounds)) {
    return report("prepared-glyph-bounds", "Prepared glyph image bounds overflowed.", true);
  }
  auto id = nextDefinition("mask");
  if (!open(*defs, "mask")) {
    return false;
  }
  defs->addRequiredAttribute("id", id);
  defs->addRequiredAttribute("maskUnits", "userSpaceOnUse");
  defs->addRequiredAttribute("maskContentUnits", "userSpaceOnUse");
  defs->addRequiredAttribute("mask-type", "alpha");
  defs->addRequiredAttribute("x", bounds.left);
  defs->addRequiredAttribute("y", bounds.top);
  defs->addRequiredAttribute("width", bounds.width());
  defs->addRequiredAttribute("height", bounds.height());
  defs->closeElementStart();
  if (!open(*defs, "image")) {
    return false;
  }
  defs->addRequiredAttribute("width", resource->resource.width);
  defs->addRequiredAttribute("height", resource->resource.height);
  defs->addRequiredAttribute("href", resource->uri);
  defs->addRequiredAttribute("transform", MatrixString(imageMatrix));
  defs->addRequiredAttribute("preserveAspectRatio", "none");
  defs->closeElementSelfClosing();
  defs->closeElement();
  Geometry geometry = {};
  geometry.path.addRect(bounds);
  geometry.coverage = geometry.path;
  geometry.bounds = bounds;
  PaintValue value = {};
  if (!preparePaint(snapshot, geometry, &value)) {
    return false;
  }
  if (value.bake) {
    tgfx::TextBlobBuilder builder = {};
    const auto& buffer = builder.allocRunMatrix(run.font, 1);
    buffer.glyphs[0] = glyphID;
    buffer.positions[0] = matrix.getScaleX();
    buffer.positions[1] = matrix.getSkewX();
    buffer.positions[2] = matrix.getTranslateX();
    buffer.positions[3] = matrix.getSkewY();
    buffer.positions[4] = matrix.getScaleY();
    buffer.positions[5] = matrix.getTranslateY();
    geometry.bitmapCoverage = builder.build();
    return emitBake(out, op, paintIndex, glyphIndex, geometry, alpha);
  }
  if (value.empty || !open(out, "rect")) {
    return !failed();
  }
  leafAttributes(out, op, paintIndex, glyphIndex, op.matrix);
  out.addRequiredAttribute("x", bounds.left);
  out.addRequiredAttribute("y", bounds.top);
  out.addRequiredAttribute("width", bounds.width());
  out.addRequiredAttribute("height", bounds.height());
  out.addRequiredAttribute("mask", "url(#" + id + ")");
  paintAttributes(out, paint, value, false, alpha);
  if (!attachLeafAnimations(out, lastLeafKey)) {
    out.closeElementSelfClosing();
  }
  return checkOutput(out);
}

bool SVGPreparedEmitter::emitGlyphs(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                    size_t paintIndex, size_t glyphIndex, float alpha) {
  bool emittedNative = false;
  // A single styled run whose glyphs resolve to more than one face means the shaper fell back for
  // some glyphs. Re-typesetting the authored string in the target would choose its own fallback,
  // so Native is not provable for this Text.
  const tgfx::Typeface* sharedTypeface = nullptr;
  bool mixedFace = false;
  for (const auto& run : *op.textBlob) {
    auto typeface = run.font.getTypeface();
    if (typeface == nullptr) {
      continue;
    }
    if (sharedTypeface == nullptr) {
      sharedTypeface = typeface.get();
    } else if (sharedTypeface != typeface.get()) {
      mixedFace = true;
      break;
    }
  }
  for (const auto& run : *op.textBlob) {
    if (run.glyphCount == 0 || run.font.getSize() == 0) {
      glyphIndex += run.glyphCount;
      continue;
    }
    bool nativeText = !mixedFace && canEmitNativeText(op, paintIndex, glyphIndex, run);
    if (nativeText || canEmitTextRun(op, paintIndex, glyphIndex, run)) {
      tgfx::Path firstPath = {};
      if (run.font.getPath(run.glyphs[0], &firstPath) && !firstPath.isEmpty()) {
        firstPath.transform(GlyphMatrix(run, 0));
        Geometry runGeometry = {};
        PaintValue runValue = {};
        if (prepareGeometry(firstPath, op.paints[paintIndex], &runGeometry) &&
            !runGeometry.coverage.isEmpty() &&
            preparePaint(op.paintSnapshots[paintIndex], runGeometry, &runValue) &&
            !runValue.empty) {
          if (nativeText) {
            if (!emitNativeText(out, op, paintIndex, glyphIndex, run, runGeometry, runValue,
                                alpha)) {
              return false;
            }
            emittedNative = true;
            glyphIndex += run.glyphCount;
            continue;
          }
          if (!emitTextRun(out, op, paintIndex, glyphIndex, run, runGeometry, runValue, alpha)) {
            return false;
          }
          glyphIndex += run.glyphCount;
          continue;
        }
        if (failed()) {
          return false;
        }
      }
    }
    for (size_t index = 0; index < run.glyphCount; index++, glyphIndex++) {
      auto matrix = GlyphMatrix(run, index);
      if (!FiniteMatrix(matrix)) {
        return report("prepared-glyph-transform", "Prepared glyph positions must be finite.", true);
      }
      SVGPreparedLeafKey transformKey = {op.sourceTag,       op.painterTag,
                                         op.geometryOrdinal, 0,
                                         glyphIndex,         tgfx::VectorPaintSnapshot::Role::Base};
      bool animatedTransform =
          leafTransformTracks != nullptr && leafTransformTracks->count(transformKey) != 0;
      tgfx::Matrix placement = matrix;
      placement.postConcat(op.matrix);
      if (!FiniteMatrix(placement)) {
        return report("prepared-glyph-transform", "Prepared glyph placement must be finite.", true);
      }
      tgfx::Path path = {};
      if (run.font.hasColor() || !run.font.getPath(run.glyphs[index], &path)) {
        if (animatedTransform) {
          return report("prepared-glyph-transform-track",
                        "A bitmap glyph cannot carry a prepared transform track.", true);
        }
        if (!emitBitmapGlyph(out, op, paintIndex, glyphIndex, run, index, matrix, alpha)) {
          return false;
        }
        continue;
      }
      if (path.isEmpty()) {
        continue;
      }
      if (!animatedTransform) {
        path.transform(matrix);
      }
      Geometry geometry = {};
      if (!prepareGeometry(path, op.paints[paintIndex], &geometry) || geometry.coverage.isEmpty()) {
        if (failed()) {
          return false;
        }
        continue;
      }
      PaintValue value = {};
      SVGPreparedLeafKey opacityKey = {op.sourceTag,       op.painterTag,
                                       op.geometryOrdinal, paintIndex,
                                       glyphIndex,         op.paintSnapshots[paintIndex].role};
      bool hasOpacityTrack =
          leafOpacityTracks != nullptr && leafOpacityTracks->count(opacityKey) != 0;
      if (!preparePaint(op.paintSnapshots[paintIndex], geometry, &value, hasOpacityTrack)) {
        return false;
      }
      if (value.empty) {
        continue;
      }
      // The host transform is the draw placement only: the glyph's own translation is written
      // into x/y, so passing the combined matrix here would apply it twice.
      if (!emitWoff2Glyph(out, op, paintIndex, glyphIndex, run, index, matrix, geometry, value,
                          alpha, op.matrix)) {
        return false;
      }
    }
  }
  if (options.textMode == SVGTextExportMode::Native && !emittedNative && !nativeFallbackReported) {
    // Native was requested but no run proved that the target can reproduce the actual layout, so
    // the glyphs were emitted as Fidelity output instead of re-typeset text.
    if (!report("prepared-native-layout-unproven",
                "Native text was requested but the prepared glyph layout cannot be reproduced by "
                "re-typesetting; Fidelity output preserves the actual layout.",
                false, "expanded")) {
      return false;
    }
    nativeFallbackReported = true;
  }
  return checkOutput(out);
}

SVGPreparedEmitResult SVGPreparedEmitter::EmitDraw(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                                   float layerAlphaMultiplier,
                                                   LayerPlacement placement) {
  leaves.clear();
  empty = true;
  if (!checkOutput(out)) {
    return SVGPreparedEmitResult::Failed;
  }
  if (op.paints.size() != op.paintSnapshots.size() ||
      (op.shape != nullptr && op.textBlob != nullptr)) {
    report("prepared-draw-invalid", "Prepared draw violates its owned snapshot contract.", true);
    return SVGPreparedEmitResult::Failed;
  }
  if (!FiniteMatrix(op.matrix) || !FiniteMatrix(op.capturedInnerMatrix) ||
      !FiniteMatrix(op.finalMatrix) || !std::isfinite(layerAlphaMultiplier)) {
    // tgfx repeats with a negative base and fractional progress produce NaN matrices; the runtime
    // draws nothing for those copies, so skipping them preserves the rendered image.
    report("prepared-draw-nonfinite",
           "Prepared draw has a non-finite placement matrix and renders nothing.", false);
    return SVGPreparedEmitResult::ValidEmpty;
  }
  if (op.paints.empty()) {
    return SVGPreparedEmitResult::ValidEmpty;
  }
  currentPainter = authoredElement(op.painterTag);
  currentSourceTag = op.sourceTag;
  const auto* sourceElement = authoredElement(op.sourceTag);
  currentSourceIsRectangle =
      sourceElement != nullptr && sourceElement->nodeType() == NodeType::Rectangle;
  currentSourceIsEllipse =
      sourceElement != nullptr && sourceElement->nodeType() == NodeType::Ellipse;
  if (op.matrix.hasPerspective()) {
    report("prepared-projective-placement",
           "Projective draw placement requires a complete isolated layer composition.", true);
    return SVGPreparedEmitResult::Failed;
  }
  resolutionScale = std::max(op.matrix.getMaxScale(), 1.0f);
  if (!std::isfinite(resolutionScale)) {
    report("prepared-placement-scale", "Prepared placement scale overflowed.", true);
    return SVGPreparedEmitResult::Failed;
  }
  if (op.shape == nullptr && op.textBlob == nullptr) {
    report("prepared-draw-geometry", "A painted prepared draw requires actual geometry.", true);
    return SVGPreparedEmitResult::Failed;
  }
  for (const auto& copy : op.copyProvenance) {
    if (!FiniteMatrix(copy.matrix) || !std::isfinite(copy.alpha) || !std::isfinite(copy.progress)) {
      report("prepared-copy-invalid", "Prepared copy provenance must be finite.", true);
      return SVGPreparedEmitResult::Failed;
    }
  }
  for (const auto& origin : op.sourceProvenance) {
    for (const auto& copy : origin.copyProvenance) {
      if (!FiniteMatrix(copy.matrix) || !std::isfinite(copy.alpha) ||
          !std::isfinite(copy.progress)) {
        report("prepared-origin-invalid", "Prepared source lineage must be finite.", true);
        return SVGPreparedEmitResult::Failed;
      }
    }
  }
  const auto target = placement == LayerPlacement::Foreground ? tgfx::LayerPlacement::Foreground
                                                              : tgfx::LayerPlacement::Background;
  // The glyph ordinal belongs to the source geometry, so every paint role of this op consumes the
  // same range instead of stepping the shared run cursor once per paint.
  auto glyphBase = op.textBlob != nullptr ? TakeGlyphOrdinal(op, &glyphCursors) : 0;
  bool glyphsReserved = false;
  for (size_t index = 0; index < op.paints.size(); index++) {
    const auto& paint = op.paints[index];
    if (paint.placement != target) {
      continue;
    }
    const auto& snapshot = op.paintSnapshots[index];
    if (snapshot.shaderIsSolid && !FiniteColor(snapshot.shaderSolidColor)) {
      report("prepared-folded-color", "Prepared folded shader RGBA must be finite.", true);
      return SVGPreparedEmitResult::Failed;
    }
    auto alpha = snapshot.scopePainterAlpha * snapshot.glyphAlpha * layerAlphaMultiplier;
    if (!std::isfinite(alpha)) {
      report("prepared-leaf-alpha", "Prepared leaf alpha overflowed.", true);
      return SVGPreparedEmitResult::Failed;
    }
    if (BlendString(paint.blendMode) == nullptr) {
      report("prepared-paint-blend", "This paint requires a complete backdrop composition.", true);
      return SVGPreparedEmitResult::Failed;
    }
    if (op.textBlob) {
      if (!glyphsReserved) {
        for (const auto& run : *op.textBlob) {
          if (run.glyphCount > 0 && (run.glyphs == nullptr || run.positions == nullptr ||
                                     !std::isfinite(run.font.getSize()) || run.font.getSize() < 0 ||
                                     !budget->consume(SVGBudgetKind::Glyphs, run.glyphCount))) {
            report("prepared-glyph-run", "Prepared glyph run data is invalid or exceeds its quota.",
                   true);
            return SVGPreparedEmitResult::Failed;
          }
        }
        glyphsReserved = true;
      }
      if (!emitGlyphs(out, op, index, glyphBase, layerAlphaMultiplier)) {
        return SVGPreparedEmitResult::Failed;
      }
      continue;
    }
    Geometry geometry = {};
    if (!prepareGeometry(op.shape->getPath(), paint, &geometry)) {
      return SVGPreparedEmitResult::Failed;
    }
    if (geometry.coverage.isEmpty()) {
      continue;
    }
    PaintValue value = {};
    if (!preparePaint(op.paintSnapshots[index], geometry, &value) ||
        !emitPath(out, op, index, 0, geometry, value, layerAlphaMultiplier, op.matrix)) {
      return SVGPreparedEmitResult::Failed;
    }
  }
  if (out.failed()) {
    report("budget-exceeded", "Prepared output exceeded its XML budget.", true);
    return SVGPreparedEmitResult::Failed;
  }
  if (failed()) {
    return SVGPreparedEmitResult::Failed;
  }
  return empty ? SVGPreparedEmitResult::ValidEmpty : SVGPreparedEmitResult::Output;
}

}  // namespace pagx
