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
//  Unless required by applicable law or agreed to in writing, software distributed under the
//  License is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. See the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "pagx/svg/SVGPreparedTrackCompiler.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <map>
#include <set>
#include "pagx/PAGXChannelTable.h"
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/Element.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/svg/SVGAnimationWriter.h"
#include "pagx/svg/SVGCoverageLedger.h"
#include "pagx/svg/SVGExportSession.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/utils/ColorSpaceUtils.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/core/Image.h"
#include "tgfx/core/PathMeasure.h"
#include "tgfx/core/RRect.h"
#include "tgfx/core/Shape.h"
#include "tgfx/core/TextBlob.h"
#include "tgfx/core/TextBlobBuilder.h"
#include "tgfx/core/Typeface.h"
#include "tgfx/layers/VectorLayer.h"
#include "tgfx/layers/vectors/Ellipse.h"
#include "tgfx/layers/vectors/Rectangle.h"
#include "tgfx/layers/vectors/ShapePath.h"
#include "tgfx/layers/vectors/VectorElement.h"
#include "tgfx/layers/vectors/VectorGroup.h"

namespace pagx {

namespace {

std::string PreciseNumber(double value) {
  char buffer[32] = {};
  snprintf(buffer, sizeof(buffer), "%.17g", value == 0 ? 0 : value);
  return buffer;
}

size_t PointsForVerb(PathVerb verb) {
  switch (verb) {
    case PathVerb::Move:
    case PathVerb::Line:
      return 1;
    case PathVerb::Quad:
      return 2;
    case PathVerb::Cubic:
      return 3;
    case PathVerb::Close:
      return 0;
  }
  return std::numeric_limits<size_t>::max();
}

bool NumericRange(const std::vector<double>& values, const SVGPreparedAttributeContext* context,
                  size_t* first, size_t* count) {
  *first = context == nullptr ? 0 : context->first;
  *count = context == nullptr || context->count == 0
               ? values.size() - std::min(*first, values.size())
               : context->count;
  if (*first > values.size() || *count > values.size() - *first) {
    return false;
  }
  for (size_t i = *first; i < *first + *count; ++i) {
    if (!std::isfinite(values[i])) {
      return false;
    }
  }
  return true;
}

bool FailPrepared(const std::shared_ptr<SVGExportBudget>& budget, const std::string& layerPath,
                  const Node* source, const std::string& reason,
                  std::vector<std::string>* warnings) {
  if (warnings != nullptr) {
    warnings->push_back(layerPath + ": " + reason);
  }
  if (budget != nullptr) {
    budget->reject(reason, layerPath, source);
  }
  return false;
}

struct PreparedLeafSource {
  std::string layerPath = {};
  SVGPreparedLeafKey key = {};
  size_t sourceGlyphOrdinal = 0;
  tgfx::VectorDrawOp op = {};
  std::shared_ptr<const SVGFrameSnapshot> frame = nullptr;
  tgfx::GlyphID glyph = 0;
  tgfx::Font font = {};
  bool glyphLeaf = false;
};

bool LeafSourceLess(const PreparedLeafSource& left, const PreparedLeafSource& right) {
  if (left.op.drawOrdinal != right.op.drawOrdinal) {
    return left.op.drawOrdinal < right.op.drawOrdinal;
  }
  if (left.sourceGlyphOrdinal != right.sourceGlyphOrdinal) {
    return left.sourceGlyphOrdinal < right.sourceGlyphOrdinal;
  }
  return left.key.role < right.key.role;
}

const Node* SourceNode(const SVGInstanceLayerSnapshot& layer, const void* tag) {
  if (tag == nullptr || layer.contextDoc == nullptr) {
    return nullptr;
  }
  for (const auto& node : layer.contextDoc->nodes) {
    if (node.get() == tag) {
      return node.get();
    }
  }
  return nullptr;
}

bool CollectPreparedLeaves(const std::shared_ptr<const SVGFrameSnapshot>& frame,
                           const std::string& layerPath, std::vector<PreparedLeafSource>* leaves) {
  const auto* layer = frame == nullptr ? nullptr : frame->LookupLayer(layerPath);
  if (layer == nullptr || leaves == nullptr) {
    return false;
  }
  SVGPreparedGlyphCursors cursors;
  for (const auto& op : layer->draws) {
    if (op.paints.size() != op.paintSnapshots.size()) {
      return false;
    }
    size_t glyphBase =
        op.textBlob == nullptr ? 0 : SVGPreparedEmitter::TakeGlyphOrdinal(op, &cursors);
    if (op.textBlob == nullptr) {
      for (size_t paint = 0; paint < op.paints.size(); ++paint) {
        PreparedLeafSource leaf;
        leaf.layerPath = layerPath;
        leaf.frame = frame;
        leaf.op = op;
        leaf.op.paints = {op.paints[paint]};
        leaf.op.paintSnapshots = {op.paintSnapshots[paint]};
        leaf.key = SVGPreparedEmitter::LeafKey(op, 0, op.paintSnapshots[paint].role, layer);
        leaves->push_back(std::move(leaf));
      }
      continue;
    }
    size_t glyphIndex = 0;
    for (const auto& run : *op.textBlob) {
      for (size_t i = 0; i < run.glyphCount; ++i) {
        if (run.glyphs == nullptr) {
          return false;
        }
        auto glyphMatrix = SVGPreparedEmitter::GlyphMatrix(run, i);
        tgfx::TextBlobBuilder builder;
        const auto& buffer = builder.allocRunMatrix(run.font, 1);
        buffer.glyphs[0] = run.glyphs[i];
        const float positions[] = {glyphMatrix.getScaleX(),     glyphMatrix.getSkewX(),
                                   glyphMatrix.getTranslateX(), glyphMatrix.getSkewY(),
                                   glyphMatrix.getScaleY(),     glyphMatrix.getTranslateY()};
        for (size_t coordinate = 0; coordinate < 6; ++coordinate) {
          buffer.positions[coordinate] = positions[coordinate];
        }
        auto blob = builder.build();
        if (blob == nullptr) {
          return false;
        }
        for (size_t paint = 0; paint < op.paints.size(); ++paint) {
          PreparedLeafSource leaf;
          leaf.layerPath = layerPath;
          leaf.frame = frame;
          leaf.sourceGlyphOrdinal = glyphBase + glyphIndex;
          leaf.glyph = run.glyphs[i];
          leaf.font = run.font;
          leaf.glyphLeaf = true;
          leaf.op = op;
          leaf.op.textBlob = blob;
          leaf.op.paints = {op.paints[paint]};
          leaf.op.paintSnapshots = {op.paintSnapshots[paint]};
          leaf.key = SVGPreparedEmitter::LeafKey(op, leaf.sourceGlyphOrdinal,
                                                 op.paintSnapshots[paint].role, layer);
          leaves->push_back(std::move(leaf));
        }
        ++glyphIndex;
      }
    }
  }
  std::stable_sort(leaves->begin(), leaves->end(), LeafSourceLess);
  return true;
}

struct PreparedFrameCache {
  SVGExportSession* session = nullptr;
  std::string layerPath = {};
  std::map<int64_t, std::shared_ptr<const SVGFrameSnapshot>> frames = {};
  std::map<int64_t, std::vector<PreparedLeafSource>> leaves = {};

  const std::vector<PreparedLeafSource>* at(int64_t elapsedUs) {
    auto found = leaves.find(elapsedUs);
    if (found != leaves.end()) {
      return &found->second;
    }
    auto frame = session->PrepareFrame(elapsedUs);
    if (frame == nullptr) {
      return nullptr;
    }
    std::vector<PreparedLeafSource> result;
    if (!CollectPreparedLeaves(frame, layerPath, &result)) {
      return nullptr;
    }
    frames[elapsedUs] = frame;
    return &leaves.emplace(elapsedUs, std::move(result)).first->second;
  }

  const PreparedLeafSource* find(int64_t elapsedUs, const SVGPreparedLeafKey& key) {
    const auto* values = at(elapsedUs);
    if (values == nullptr) {
      return nullptr;
    }
    for (const auto& value : *values) {
      if (value.key == key) {
        return &value;
      }
    }
    return nullptr;
  }
};

size_t SourceExpression(SVGExpressionEvaluator* expression, const SVGAnimationWriter& writer,
                        const SVGFrameSnapshot& frame, const SVGInstanceLayerSnapshot& layer,
                        const Node* node, const void* endpoint, const char* channel,
                        double fallback, size_t component = 0, bool resource = false) {
  const auto* binding =
      writer.plan() == nullptr ? nullptr : writer.plan()->Find(layer.instancePath, node, channel);
  bool bound = resource || frame.IsBindingEndpoint(layer.instancePath, node, endpoint);
  if (binding == nullptr || !bound ||
      (node != nullptr && node->nodeType() == NodeType::Layer && !layer.isBindingTarget)) {
    return expression->Constant(fallback);
  }
  return expression->Keyframe(*binding, component);
}

size_t AddModel(SVGExpressionEvaluator* expression, size_t a, size_t b) {
  return expression->Binary(SVGExpressionOperator::Add, a, b);
}

size_t SubtractModel(SVGExpressionEvaluator* expression, size_t a, size_t b) {
  return expression->Binary(SVGExpressionOperator::Subtract, a, b);
}

size_t MultiplyModel(SVGExpressionEvaluator* expression, size_t a, size_t b) {
  return expression->Binary(SVGExpressionOperator::Multiply, a, b);
}

size_t ScaleModel(SVGExpressionEvaluator* expression, size_t value, double scale) {
  return MultiplyModel(expression, value, expression->Constant(scale));
}

std::vector<size_t> ConstantAffine(SVGExpressionEvaluator* expression, const tgfx::Matrix& matrix) {
  return {
      expression->Constant(matrix.getScaleX()),     expression->Constant(matrix.getSkewY()),
      expression->Constant(matrix.getSkewX()),      expression->Constant(matrix.getScaleY()),
      expression->Constant(matrix.getTranslateX()), expression->Constant(matrix.getTranslateY())};
}

std::vector<size_t> MultiplyAffine(SVGExpressionEvaluator* expression, const std::vector<size_t>& a,
                                   const std::vector<size_t>& b) {
  if (a.size() != 6 || b.size() != 6) {
    return {};
  }
  return {AddModel(expression, MultiplyModel(expression, a[0], b[0]),
                   MultiplyModel(expression, a[2], b[1])),
          AddModel(expression, MultiplyModel(expression, a[1], b[0]),
                   MultiplyModel(expression, a[3], b[1])),
          AddModel(expression, MultiplyModel(expression, a[0], b[2]),
                   MultiplyModel(expression, a[2], b[3])),
          AddModel(expression, MultiplyModel(expression, a[1], b[2]),
                   MultiplyModel(expression, a[3], b[3])),
          AddModel(expression,
                   AddModel(expression, MultiplyModel(expression, a[0], b[4]),
                            MultiplyModel(expression, a[2], b[5])),
                   a[4]),
          AddModel(expression,
                   AddModel(expression, MultiplyModel(expression, a[1], b[4]),
                            MultiplyModel(expression, a[3], b[5])),
                   a[5])};
}

std::vector<size_t> ApplyAffineModel(SVGExpressionEvaluator* expression,
                                     const std::vector<size_t>& matrix,
                                     const std::vector<size_t>& points) {
  if (matrix.size() != 6 || points.size() % 2 != 0) {
    return {};
  }
  std::vector<size_t> result;
  for (size_t i = 0; i < points.size(); i += 2) {
    result.push_back(AddModel(expression,
                              AddModel(expression, MultiplyModel(expression, matrix[0], points[i]),
                                       MultiplyModel(expression, matrix[2], points[i + 1])),
                              matrix[4]));
    result.push_back(AddModel(expression,
                              AddModel(expression, MultiplyModel(expression, matrix[1], points[i]),
                                       MultiplyModel(expression, matrix[3], points[i + 1])),
                              matrix[5]));
  }
  return result;
}

bool SplitPath(const tgfx::Path& path, size_t limit, double tolerance, std::vector<PathVerb>* verbs,
               std::vector<double>* points) {
  PathData data = PathDataFromSVGString("");
  if (!TGFXPathToPathData(path, &data, limit, static_cast<float>(tolerance))) {
    return false;
  }
  *verbs = data.verbs();
  points->clear();
  for (const auto& point : data.points()) {
    points->push_back(point.x);
    points->push_back(point.y);
  }
  return true;
}

class OwnedRawDrawCollector : public tgfx::VectorDrawSink {
 public:
  std::vector<tgfx::VectorDrawOp> draws = {};
  void drawShape(const tgfx::VectorDrawOp& draw) override {
    draws.push_back(draw);
  }
  void drawGlyphRun(const tgfx::VectorDrawOp& draw) override {
    draws.push_back(draw);
  }
  void drawOwnGeometry(const tgfx::VectorDrawOp& draw) override {
    draws.push_back(draw);
  }
};

std::shared_ptr<tgfx::VectorElement> FindRuntimeElement(
    const std::vector<std::shared_ptr<tgfx::VectorElement>>& elements, const void* endpoint,
    size_t depth, size_t limit) {
  if (depth > limit) {
    return nullptr;
  }
  for (const auto& element : elements) {
    if (element.get() == endpoint) {
      return element;
    }
    if (element->type() == tgfx::VectorElement::Type::VectorGroup) {
      auto child =
          FindRuntimeElement(static_cast<const tgfx::VectorGroup*>(element.get())->elements(),
                             endpoint, depth + 1, limit);
      if (child != nullptr) {
        return child;
      }
    }
  }
  return nullptr;
}

bool PrepareRawSource(SVGExportSession* session, const SVGExportOptions& options,
                      const PreparedLeafSource& source, tgfx::VectorDrawOp* raw) {
  const auto* originalLayer = source.frame->LookupLayer(source.layerPath);
  if (originalLayer == nullptr || originalLayer->runtimeLayer->type() != tgfx::LayerType::Vector) {
    return false;
  }
  auto rootDocument =
      source.frame->instances.empty() ? nullptr : source.frame->instances.front()->contextDoc;
  auto privateSession =
      SVGExportSession::Make(rootDocument, options, nullptr, session->sharedBudget());
  auto privateFrame =
      privateSession == nullptr ? nullptr : privateSession->PrepareFrame(source.frame->elapsedUs);
  const auto* privateLayer =
      privateFrame == nullptr ? nullptr : privateFrame->LookupLayer(originalLayer->layerPath);
  if (privateLayer == nullptr) {
    return false;
  }
  const void* endpoint = nullptr;
  auto path = originalLayer->elementPaths.find(source.op.sourceEndpoint);
  if (path == originalLayer->elementPaths.end()) {
    return false;
  }
  for (const auto& item : privateLayer->elementPaths) {
    if (item.second == path->second && item.first != source.op.sourceTag) {
      endpoint = item.first;
      auto runtime = FindRuntimeElement(
          static_cast<const tgfx::VectorLayer*>(privateLayer->runtimeLayer.get())->contents(),
          endpoint, 0, session->sharedBudget()->limits.maxReferenceDepth);
      if (runtime != nullptr) {
        auto inputLayer = tgfx::VectorLayer::Make();
        inputLayer->setContents({runtime});
        OwnedRawDrawCollector collector;
        tgfx::VectorPrepareLimits limits;
        limits.maxDraws = session->sharedBudget()->remaining(SVGBudgetKind::GeneratedElements);
        limits.maxGeometryPoints =
            session->sharedBudget()->remaining(SVGBudgetKind::GeometryPoints);
        limits.maxGlyphs = session->sharedBudget()->remaining(SVGBudgetKind::Glyphs);
        if (!inputLayer->prepareDraws(&collector, limits)) {
          return false;
        }
        for (const auto& draw : collector.draws) {
          if (draw.sourceTag == source.op.sourceTag &&
              (draw.shape != nullptr || draw.textBlob != nullptr)) {
            *raw = draw;
            return true;
          }
        }
      }
    }
  }
  return false;
}

void CollectReachableNodes(const Node* node, std::set<const Node*>* result, size_t depth,
                           size_t limit) {
  if (node == nullptr || depth > limit || !result->insert(node).second) {
    return;
  }
  switch (node->nodeType()) {
    case NodeType::Group:
    case NodeType::TextBox:
      for (const auto* child : static_cast<const Group*>(node)->elements) {
        CollectReachableNodes(child, result, depth + 1, limit);
      }
      break;
    case NodeType::Fill:
      CollectReachableNodes(static_cast<const Fill*>(node)->color, result, depth + 1, limit);
      break;
    case NodeType::Stroke:
      CollectReachableNodes(static_cast<const Stroke*>(node)->color, result, depth + 1, limit);
      break;
    case NodeType::LinearGradient:
    case NodeType::RadialGradient:
    case NodeType::ConicGradient:
    case NodeType::DiamondGradient:
      for (const auto* stop : static_cast<const Gradient*>(node)->colorStops) {
        CollectReachableNodes(stop, result, depth + 1, limit);
      }
      break;
    case NodeType::ImagePattern:
      CollectReachableNodes(static_cast<const ImagePattern*>(node)->image, result, depth + 1,
                            limit);
      break;
    case NodeType::TextModifier:
      for (const auto* selector : static_cast<const TextModifier*>(node)->selectors) {
        CollectReachableNodes(selector, result, depth + 1, limit);
      }
      break;
    default:
      break;
  }
}

bool ClockForLayer(const SVGAnimationPlan* plan, const SVGFrameSnapshot& frame,
                   const SVGInstanceLayerSnapshot& layer, SVGTrackBudget* budget,
                   SVGTrackClock* clock, std::vector<double>* frames, bool* animated) {
  std::set<const Node*> reachable;
  for (const auto* element : layer.source->contents) {
    CollectReachableNodes(
        element, &reachable, 0,
        budget->shared != nullptr ? budget->shared->limits.maxReferenceDepth : 64);
  }
  SVGExpressionEvaluator expression;
  std::vector<size_t> integers;
  *animated = false;
  auto scope = plan->InstanceBindings().find(layer.instancePath);
  if (scope != plan->InstanceBindings().end()) {
    for (const auto& item : scope->second) {
      if (reachable.find(item.first) == reachable.end() ||
          (item.first == layer.source && !layer.isBindingTarget)) {
        continue;
      }
      for (const auto& binding : item.second) {
        *animated = true;
        expression.DependOn(binding);
        auto value = expression.Keyframe(binding);
        if (item.first->nodeType() == NodeType::Repeater && binding.channel->name == "copies") {
          integers.push_back(expression.Unary(SVGExpressionOperator::Ceil, value));
        }
        if (item.first->nodeType() == NodeType::Polystar && binding.channel->name == "pointCount") {
          integers.push_back(expression.Unary(SVGExpressionOperator::Floor, value));
          integers.push_back(expression.Unary(SVGExpressionOperator::Ceil, value));
        }
      }
    }
  }
  const SVGInstanceLayerSnapshot* ancestor = &layer;
  while (ancestor != nullptr && !ancestor->compositesAlpha) {
    const auto* binding = ancestor->isBindingTarget
                              ? plan->Find(ancestor->instancePath, ancestor->source, "alpha")
                              : nullptr;
    if (binding != nullptr) {
      *animated = true;
      expression.DependOn(*binding);
    }
    ancestor = ancestor->parentLayer < frame.layers.size() ? &frame.layers[ancestor->parentLayer]
                                                           : nullptr;
  }
  if (integers.empty()) {
    integers.push_back(expression.Constant(0));
  }
  expression.Outputs(integers);
  return expression.resolveClock(budget, clock, frames);
}

std::string PrototypeShapeIdentity(const PreparedLeafSource& leaf, size_t geometryLimit,
                                   double tolerance, bool includeVerbs = true) {
  if (leaf.glyphLeaf) {
    return "glyph:" + std::to_string(leaf.glyph) + ":" + leaf.font.getTypeface()->fontFamily() +
           ":" + leaf.font.getTypeface()->fontStyle() + ":" +
           std::to_string(leaf.font.isFauxBold()) + ":" + std::to_string(leaf.font.isFauxItalic());
  }
  if (leaf.op.shape == nullptr) {
    return {};
  }
  std::vector<PathVerb> verbs;
  std::vector<double> points;
  if (!SplitPath(leaf.op.shape->getPath(), geometryLimit, tolerance, &verbs, &points)) {
    return {};
  }
  std::string result = "shape:";
  if (includeVerbs) {
    for (auto verb : verbs) {
      result += std::to_string(static_cast<int>(verb));
    }
  }
  auto kind = leaf.op.paintSnapshots.front().colorSource.kind;
  result += ":" + std::to_string(static_cast<int>(kind));
  if (kind == tgfx::VectorColorSnapshot::Kind::ImagePattern) {
    const auto* layer = leaf.frame->LookupLayer(leaf.layerPath);
    const Node* pattern = nullptr;
    if (layer != nullptr && layer->instanceIndex < leaf.frame->instances.size()) {
      for (const auto& endpoint : leaf.frame->instances[layer->instanceIndex]->resourceEndpoints) {
        if (endpoint.identity == leaf.op.colorSource.get() && endpoint.node != nullptr &&
            endpoint.node->nodeType() == NodeType::ImagePattern) {
          pattern = endpoint.node;
          break;
        }
      }
    }
    result += ":image:" + (pattern == nullptr ? std::string() : pattern->id);
    if (pattern != nullptr) {
      const auto& instance = leaf.frame->instances[layer->instanceIndex];
      for (const auto& driver : instance->drivers) {
        for (const auto* object : driver.animation->objects) {
          if (object->target != pattern->id) {
            continue;
          }
          for (const auto* channel : object->channels) {
            if (channel->name == "image" && channel->valueType() == ChannelValueType::ImageRef) {
              SVGAnimationBinding binding;
              binding.animation = driver.animation;
              binding.timeline = driver.timeline;
              binding.offsetUs = driver.offsetUs;
              binding.playing = driver.playing;
              double frame = 0;
              if (!SVGTrackCompiler::Clock(binding).contentFrameAtUs(leaf.frame->elapsedUs,
                                                                     &frame)) {
                return {};
              }
              result += ":" + std::get<ImageRef>(SVGTrackCompiler::Evaluate(channel, frame)).id;
            }
          }
        }
      }
    }
  }
  return result;
}

bool NodeAnimated(const SVGAnimationWriter& writer, const SVGFrameSnapshot& frame,
                  const SVGInstanceLayerSnapshot& layer, const Node* node, const void* endpoint) {
  const auto* bindings = writer.BindingsFor(node);
  return bindings != nullptr && !bindings->empty() &&
         frame.IsBindingEndpoint(layer.instancePath, node, endpoint);
}

void CollectRuntimePhases(const std::vector<std::shared_ptr<tgfx::VectorElement>>& elements,
                          size_t depth, size_t limit, size_t* next,
                          std::map<const void*, size_t>* phases) {
  if (depth > limit) {
    return;
  }
  for (const auto& element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element->type() == tgfx::VectorElement::Type::VectorGroup) {
      CollectRuntimePhases(static_cast<const tgfx::VectorGroup*>(element.get())->elements(),
                           depth + 1, limit, next, phases);
    }
    (*phases)[element.get()] = (*next)++;
  }
}

bool BuildTransformModel(const PreparedLeafSource& leaf, const tgfx::Matrix& rawMatrix,
                         SVGAnimationWriter* writer, SVGExpressionEvaluator* expression,
                         std::vector<size_t>* matrix, bool captureOnly = false,
                         bool outerOnly = false) {
  const auto* layer = leaf.frame->LookupLayer(leaf.layerPath);
  if (layer == nullptr) {
    return false;
  }
  auto result = ConstantAffine(expression, rawMatrix);
  const auto* producing = SourceNode(*layer, leaf.op.sourceTag);
  if (producing != nullptr && producing->nodeType() == NodeType::Text && !outerOnly) {
    result[4] = SourceExpression(expression, *writer, *leaf.frame, *layer, producing,
                                 leaf.op.sourceEndpoint, "x", rawMatrix.getTranslateX());
    result[5] = SourceExpression(expression, *writer, *leaf.frame, *layer, producing,
                                 leaf.op.sourceEndpoint, "y", rawMatrix.getTranslateY());
  }
  std::map<const void*, size_t> phases;
  size_t nextPhase = 0;
  if (layer->runtimeLayer->type() != tgfx::LayerType::Vector) {
    return false;
  }
  CollectRuntimePhases(static_cast<const tgfx::VectorLayer*>(layer->runtimeLayer.get())->contents(),
                       0, 64, &nextPhase, &phases);
  auto paintPhase = phases.find(leaf.op.painterEndpoint);
  if ((captureOnly || outerOnly) && paintPhase == phases.end()) {
    return false;
  }
  size_t firstDependency = 0;
  for (size_t i = 0; i < leaf.op.dependencies.size(); ++i) {
    if (leaf.op.dependencies[i].kind == tgfx::VectorGeometryDependency::Kind::Merge) {
      firstDependency = i + 1;
      result = ConstantAffine(expression, tgfx::Matrix::I());
    }
  }
  size_t copyIndex = 0;
  for (size_t i = firstDependency; i < leaf.op.dependencies.size(); ++i) {
    const auto& dependency = leaf.op.dependencies[i];
    const auto* node = SourceNode(*layer, dependency.sourceTag);
    auto phase = phases.find(dependency.runtimeEndpoint);
    if ((captureOnly || outerOnly) && phase != phases.end()) {
      bool captured = phase->second < paintPhase->second;
      if ((captureOnly && !captured) || (outerOnly && captured)) {
        continue;
      }
    }
    std::vector<size_t> operation;
    if (dependency.kind == tgfx::VectorGeometryDependency::Kind::GroupTransform &&
        node != nullptr &&
        (node->nodeType() == NodeType::Group || node->nodeType() == NodeType::TextBox)) {
      auto* group = static_cast<const Group*>(node);
      if (NodeAnimated(*writer, *leaf.frame, *layer, node, dependency.runtimeEndpoint)) {
        if (!writer->BuildGroupMatrixExpression(group, expression, &operation)) {
          return false;
        }
      } else {
        auto position = group->renderPosition();
        tgfx::Matrix constant = tgfx::Matrix::I();
        constant.postTranslate(-group->anchor.x, -group->anchor.y);
        constant.postScale(group->scale.x, group->scale.y);
        if (group->skew != 0) {
          constant.postRotate(group->skewAxis);
          tgfx::Matrix shear;
          shear.setAll(1, std::tan(-group->skew * 0.017453292519943295769), 0, 0, 1, 0);
          constant.postConcat(shear);
          constant.postRotate(-group->skewAxis);
        }
        constant.postRotate(group->rotation);
        constant.postTranslate(position.x, position.y);
        operation = ConstantAffine(expression, constant);
      }
    } else if (dependency.kind == tgfx::VectorGeometryDependency::Kind::Repeater &&
               node != nullptr && node->nodeType() == NodeType::Repeater) {
      while (copyIndex < leaf.op.copyProvenance.size() &&
             leaf.op.copyProvenance[copyIndex].sourceTag != node) {
        ++copyIndex;
      }
      if (copyIndex >= leaf.op.copyProvenance.size()) {
        return false;
      }
      const auto& copy = leaf.op.copyProvenance[copyIndex++];
      if (NodeAnimated(*writer, *leaf.frame, *layer, node, dependency.runtimeEndpoint)) {
        if (!writer->BuildRepeaterMatrixExpression(static_cast<const Repeater*>(node),
                                                   copy.copyIndex, expression, &operation)) {
          return false;
        }
      } else {
        operation = ConstantAffine(expression, copy.matrix);
      }
    }
    if (!operation.empty()) {
      result = MultiplyAffine(expression, operation, result);
    }
  }
  *matrix = std::move(result);
  return matrix->size() == 6;
}

bool BuildOpacityModel(const PreparedLeafSource& leaf, SVGAnimationWriter* writer,
                       SVGExpressionEvaluator* expression, size_t* alpha,
                       bool* layerAlphaIncluded) {
  const auto* layer = leaf.frame->LookupLayer(leaf.layerPath);
  if (layer == nullptr || leaf.op.paintSnapshots.empty()) {
    return false;
  }
  const auto& paint = leaf.op.paintSnapshots.front();
  auto value = expression->Constant(1);
  for (const auto& factor : paint.alphaFactors) {
    const auto* node = SourceNode(*layer, factor.sourceTag);
    size_t source = expression->Constant(factor.alpha);
    if (node != nullptr && factor.kind == tgfx::VectorAlphaFactor::Kind::Repeater) {
      for (const auto& copy : leaf.op.copyProvenance) {
        if (copy.sourceTag == node && copy.runtimeEndpoint == factor.runtimeEndpoint &&
            NodeAnimated(*writer, *leaf.frame, *layer, node, factor.runtimeEndpoint)) {
          if (!writer->BuildRepeaterAlphaExpression(static_cast<const Repeater*>(node),
                                                    copy.copyIndex, expression, &source)) {
            return false;
          }
          break;
        }
      }
    } else if (node != nullptr) {
      source = SourceExpression(expression, *writer, *leaf.frame, *layer, node,
                                factor.runtimeEndpoint, "alpha", factor.alpha);
    }
    value = MultiplyModel(expression, value, source);
  }
  value = MultiplyModel(expression, value, expression->Constant(paint.glyphAlpha));
  const SVGInstanceLayerSnapshot* current = layer;
  *layerAlphaIncluded = !layer->compositesAlpha;
  while (current != nullptr && !current->compositesAlpha) {
    auto factor = SourceExpression(expression, *writer, *leaf.frame, *current, current->source,
                                   current->runtimeLayer.get(), "alpha", current->alpha);
    value = MultiplyModel(expression, value, factor);
    current = current->parentLayer < leaf.frame->layers.size()
                  ? &leaf.frame->layers[current->parentLayer]
                  : nullptr;
  }
  *alpha = value;
  return true;
}

bool BuildPointPathModel(const PreparedLeafSource& leaf, const Path* path,
                         SVGAnimationWriter* writer, SVGExpressionEvaluator* expression,
                         std::vector<PathVerb>* verbs, std::vector<size_t>* points) {
  const auto* layer = leaf.frame->LookupLayer(leaf.layerPath);
  if (layer == nullptr || path->data == nullptr) {
    return false;
  }
  *verbs = path->data->verbs();
  const auto& sourcePoints = path->data->points();
  for (size_t i = 0; i < sourcePoints.size(); ++i) {
    auto xName = "point" + std::to_string(i) + ".x";
    auto yName = "point" + std::to_string(i) + ".y";
    auto x = SourceExpression(expression, *writer, *leaf.frame, *layer, path,
                              leaf.op.sourceEndpoint, xName.c_str(), sourcePoints[i].x);
    auto y = SourceExpression(expression, *writer, *leaf.frame, *layer, path,
                              leaf.op.sourceEndpoint, yName.c_str(), sourcePoints[i].y);
    points->push_back(ScaleModel(expression, x, path->renderScale()));
    points->push_back(ScaleModel(expression, y, path->renderScale()));
  }
  if (path->reversed) {
    tgfx::Path symbolic;
    size_t index = 0;
    for (auto verb : *verbs) {
      auto count = PointsForVerb(verb);
      const auto x = static_cast<float>(index * 2 + 1);
      const auto y = static_cast<float>(index * 2 + 2);
      switch (verb) {
        case PathVerb::Move:
          symbolic.moveTo(x, y);
          break;
        case PathVerb::Line:
          symbolic.lineTo(x, y);
          break;
        case PathVerb::Quad:
          symbolic.quadTo(x, y, x + 2, y + 2);
          break;
        case PathVerb::Cubic:
          symbolic.cubicTo(x, y, x + 2, y + 2, x + 4, y + 4);
          break;
        case PathVerb::Close:
          symbolic.close();
          break;
      }
      index += count;
    }
    symbolic.reverse();
    std::vector<double> indices;
    std::vector<PathVerb> reversedVerbs;
    if (!SplitPath(symbolic, std::max<size_t>(points->size(), 1), 0.001, &reversedVerbs,
                   &indices)) {
      return false;
    }
    std::vector<size_t> reordered;
    for (double value : indices) {
      if (value < 1 || std::floor(value) != value || value > points->size()) {
        return false;
      }
      reordered.push_back((*points)[static_cast<size_t>(value) - 1]);
    }
    *verbs = std::move(reversedVerbs);
    *points = std::move(reordered);
  }
  return true;
}

bool NormalizeLineCubics(std::vector<PathVerb>* verbs, std::vector<double>* points) {
  std::vector<PathVerb> normalized;
  std::vector<double> values;
  size_t cursor = 0;
  double x = 0;
  double y = 0;
  for (auto verb : *verbs) {
    auto count = PointsForVerb(verb) * 2;
    if (count > points->size() - cursor) {
      return false;
    }
    if (verb == PathVerb::Line) {
      normalized.push_back(PathVerb::Cubic);
      values.insert(values.end(), {x, y, (*points)[cursor], (*points)[cursor + 1],
                                   (*points)[cursor], (*points)[cursor + 1]});
    } else {
      normalized.push_back(verb);
      values.insert(values.end(), points->begin() + cursor, points->begin() + cursor + count);
    }
    if (count > 0) {
      x = (*points)[cursor + count - 2];
      y = (*points)[cursor + count - 1];
    }
    cursor += count;
  }
  if (cursor != points->size()) {
    return false;
  }
  *verbs = std::move(normalized);
  *points = std::move(values);
  return true;
}

bool BuildPolystarModel(const PreparedLeafSource& leaf, const Polystar* star,
                        SVGAnimationWriter* writer, SVGExpressionEvaluator* expression,
                        std::vector<PathVerb>* verbs, std::vector<size_t>* points,
                        size_t pointLimit) {
  const auto* layer = leaf.frame->LookupLayer(leaf.layerPath);
  if (layer == nullptr) {
    return false;
  }
  auto center = star->renderPosition();
  const char* names[] = {"position.x",  "position.y", "pointCount",     "outerRadius",
                         "innerRadius", "rotation",   "outerRoundness", "innerRoundness"};
  const double defaults[] = {center.x,
                             center.y,
                             star->pointCount,
                             star->renderOuterRadius(),
                             star->renderInnerRadius(),
                             star->rotation,
                             star->outerRoundness,
                             star->innerRoundness};
  size_t parameters[8] = {};
  for (size_t i = 0; i < 8; ++i) {
    parameters[i] = SourceExpression(expression, *writer, *leaf.frame, *layer, star,
                                     leaf.op.sourceEndpoint, names[i], defaults[i]);
  }
  double countValue = star->pointCount;
  KeyValue actual;
  if (leaf.frame->Bindings(layer->instancePath)->read(star, "pointCount", &actual) &&
      std::holds_alternative<float>(actual) &&
      leaf.frame->IsBindingEndpoint(layer->instancePath, star, leaf.op.sourceEndpoint)) {
    countValue = std::get<float>(actual);
  }
  double count =
      star->type == PolystarType::Star ? std::ceil(countValue) * 2 : std::floor(countValue);
  if (!std::isfinite(count) || count < 0 || pointLimit < 2 || count > (pointLimit - 2) / 6 ||
      count > std::numeric_limits<int>::max()) {
    return false;
  }
  auto total = static_cast<size_t>(count);
  auto pi = expression->Constant(static_cast<float>(3.14159265358979323846));
  auto divisor = star->type == PolystarType::Star ? parameters[2]
                                                  : expression->Constant(std::floor(countValue));
  auto step = expression->Binary(
      SVGExpressionOperator::Divide,
      ScaleModel(expression, pi, star->type == PolystarType::Star ? 1 : 2), divisor);
  auto angle =
      ScaleModel(expression, SubtractModel(expression, parameters[5], expression->Constant(90)),
                 0.017453292519943295769);
  auto fraction = SubtractModel(expression, parameters[2],
                                expression->Unary(SVGExpressionOperator::Floor, parameters[2]));
  auto effectiveFraction =
      expression->Select(ScaleModel(expression, fraction, -1), expression->Constant(1), fraction);
  if (star->type == PolystarType::Star) {
    angle = SubtractModel(expression, angle,
                          ScaleModel(expression, MultiplyModel(expression, step, fraction), 2));
  }
  auto outer =
      expression->Binary(SVGExpressionOperator::Max, parameters[3], expression->Constant(5e-3f));
  auto inner =
      expression->Binary(SVGExpressionOperator::Max, parameters[4], expression->Constant(5e-3f));
  auto firstX =
      MultiplyModel(expression, outer, expression->Unary(SVGExpressionOperator::Cos, angle));
  auto firstY =
      MultiplyModel(expression, outer, expression->Unary(SVGExpressionOperator::Sin, angle));
  auto previousX = firstX;
  auto previousY = firstY;
  verbs->clear();
  points->clear();
  verbs->push_back(PathVerb::Move);
  points->insert(points->end(), {AddModel(expression, firstX, parameters[0]),
                                 AddModel(expression, firstY, parameters[1])});
  auto decimalIndex = star->reversed ? (total >= 3 ? total - 3 : total) : 1;
  for (size_t i = 0; i < total; ++i) {
    auto delta = ScaleModel(expression, step, star->reversed ? -1 : 1);
    size_t nextX = firstX;
    size_t nextY = firstY;
    bool outerVertex = star->type == PolystarType::Polygon || i % 2 == 1;
    if (i + 1 < total) {
      auto radius = outerVertex ? outer : inner;
      if (star->type == PolystarType::Star && (i == decimalIndex || i == decimalIndex + 1)) {
        radius = AddModel(
            expression, inner,
            MultiplyModel(expression, effectiveFraction, SubtractModel(expression, radius, inner)));
        delta = MultiplyModel(expression, delta, effectiveFraction);
      }
      angle = AddModel(expression, angle, delta);
      nextX =
          MultiplyModel(expression, radius, expression->Unary(SVGExpressionOperator::Cos, angle));
      nextY =
          MultiplyModel(expression, radius, expression->Unary(SVGExpressionOperator::Sin, angle));
    }
    auto previousRoundness = star->type == PolystarType::Polygon
                                 ? parameters[6]
                                 : (outerVertex ? parameters[7] : parameters[6]);
    auto nextRoundness = outerVertex ? parameters[6] : parameters[7];
    auto handle = ScaleModel(expression, delta, star->type == PolystarType::Star ? 0.5 : 0.25);
    auto firstHandle = MultiplyModel(expression, previousRoundness, handle);
    auto nextHandle = MultiplyModel(expression, nextRoundness, handle);
    verbs->push_back(PathVerb::Cubic);
    points->insert(
        points->end(),
        {AddModel(expression,
                  SubtractModel(expression, previousX,
                                MultiplyModel(expression, previousY, firstHandle)),
                  parameters[0]),
         AddModel(
             expression,
             AddModel(expression, previousY, MultiplyModel(expression, previousX, firstHandle)),
             parameters[1]),
         AddModel(expression,
                  AddModel(expression, nextX, MultiplyModel(expression, nextY, nextHandle)),
                  parameters[0]),
         AddModel(expression,
                  SubtractModel(expression, nextY, MultiplyModel(expression, nextX, nextHandle)),
                  parameters[1]),
         AddModel(expression, nextX, parameters[0]), AddModel(expression, nextY, parameters[1])});
    previousX = nextX;
    previousY = nextY;
  }
  verbs->push_back(PathVerb::Close);
  return !points->empty();
}

struct CornerPolygon {
  std::vector<tgfx::Point> vertices = {};
  std::vector<tgfx::Point> directions = {};
  std::vector<float> lengths = {};
  bool closed = false;
};

bool ReadCornerPolygon(const tgfx::Path& path, CornerPolygon* polygon) {
  polygon->vertices.clear();
  bool moved = false;
  for (const auto& segment : path) {
    if (segment.verb == tgfx::PathVerb::Move) {
      if (moved) {
        return false;
      }
      moved = true;
      polygon->vertices.push_back(segment.points[0]);
    } else if (segment.verb == tgfx::PathVerb::Line) {
      if (polygon->vertices.empty()) {
        return false;
      }
      polygon->vertices.push_back(segment.points[1]);
    } else if (segment.verb == tgfx::PathVerb::Close) {
      polygon->closed = true;
    } else {
      return false;
    }
  }
  if (polygon->vertices.size() < 2) {
    return false;
  }
  if (polygon->closed && polygon->vertices.front() == polygon->vertices.back()) {
    polygon->vertices.pop_back();
  }
  size_t count = polygon->closed ? polygon->vertices.size() : polygon->vertices.size() - 1;
  for (size_t i = 0; i < count; ++i) {
    auto first = polygon->vertices[i];
    auto last = polygon->vertices[(i + 1) % polygon->vertices.size()];
    tgfx::Path edge;
    edge.moveTo(first.x, first.y);
    edge.lineTo(last.x, last.y);
    auto measure = tgfx::PathMeasure::MakeFrom(edge);
    tgfx::Point tangent;
    auto length = measure->getLength();
    if (length <= 0 || !measure->getPosTan(0, nullptr, &tangent)) {
      return false;
    }
    polygon->directions.push_back(tangent);
    polygon->lengths.push_back(length);
  }
  return true;
}

bool BuildCornerModel(const PreparedLeafSource& leaf, const CornerPolygon& polygon,
                      const RoundCorner* corner, const void* endpoint, SVGAnimationWriter* writer,
                      SVGExpressionEvaluator* expression, std::vector<PathVerb>* verbs,
                      std::vector<size_t>* points) {
  const auto* layer = leaf.frame->LookupLayer(leaf.layerPath);
  if (layer == nullptr || polygon.vertices.size() < 2) {
    return false;
  }
  auto radius = SourceExpression(expression, *writer, *leaf.frame, *layer, corner, endpoint,
                                 "radius", corner->radius);
  radius = expression->Binary(SVGExpressionOperator::Max, radius, expression->Constant(0));
  const auto count = polygon.vertices.size();
  std::vector<size_t> distances(count, expression->Constant(0));
  std::vector<double> handles(count, 0);
  std::vector<bool> rounded(count, false);
  for (size_t i = 0; i < count; ++i) {
    if (!polygon.closed && (i == 0 || i + 1 == count)) {
      continue;
    }
    auto previous = (i + count - 1) % count;
    const auto& incoming = polygon.directions[previous];
    const auto& outgoing = polygon.directions[i];
    if (std::fabs(incoming.x - outgoing.x) <= 1e-4 && std::fabs(incoming.y - outgoing.y) <= 1e-4) {
      continue;
    }
    float dot = std::clamp(-incoming.x * outgoing.x - incoming.y * outgoing.y, -1.0f, 1.0f);
    float halfAngle = std::acos(dot) / 2.0f;
    float tangent = std::tan(halfAngle);
    double distanceScale =
        std::fabs(tangent) < 1e-4 ? std::numeric_limits<float>::max() : 1.0f / tangent;
    double incomingLimit =
        polygon.lengths[previous] * (!polygon.closed && previous == 0 ? 1.0f : 0.5f);
    double outgoingLimit = polygon.lengths[i] * (!polygon.closed && i + 2 == count ? 1.0f : 0.5f);
    auto distance = ScaleModel(expression, radius, distanceScale);
    distances[i] = expression->Binary(SVGExpressionOperator::Min, distance,
                                      expression->Constant(std::min(incomingLimit, outgoingLimit)));
    float directionDot = std::clamp(incoming.x * outgoing.x + incoming.y * outgoing.y, -1.0f, 1.0f);
    float directionAngle = std::acos(directionDot);
    float sine = std::sin(directionAngle / 2.0f);
    double chord = std::hypot(static_cast<double>(incoming.x + outgoing.x),
                              static_cast<double>(incoming.y + outgoing.y));
    handles[i] = std::fabs(sine) < 1e-4
                     ? 0
                     : static_cast<double>((4.0f * (1.0f - std::cos(directionAngle / 2.0f))) /
                                           (3.0f * sine)) *
                           chord / (2 * sine);
    rounded[i] = true;
  }
  std::vector<std::array<size_t, 2>> starts(count);
  std::vector<std::array<size_t, 2>> ends(count);
  for (size_t i = 0; i < count; ++i) {
    const auto& vertex = polygon.vertices[i];
    const auto& incoming = polygon.directions[(i + count - 1) % polygon.directions.size()];
    const auto& outgoing = polygon.directions[i % polygon.directions.size()];
    starts[i] = {SubtractModel(expression, expression->Constant(vertex.x),
                               ScaleModel(expression, distances[i], incoming.x)),
                 SubtractModel(expression, expression->Constant(vertex.y),
                               ScaleModel(expression, distances[i], incoming.y))};
    ends[i] = {AddModel(expression, expression->Constant(vertex.x),
                        ScaleModel(expression, distances[i], outgoing.x)),
               AddModel(expression, expression->Constant(vertex.y),
                        ScaleModel(expression, distances[i], outgoing.y))};
  }
  verbs->clear();
  points->clear();
  verbs->push_back(PathVerb::Move);
  auto first = polygon.closed && rounded[0] ? starts[0] : ends[0];
  points->insert(points->end(), first.begin(), first.end());
  const auto edgeCount = polygon.closed ? count : count - 1;
  for (size_t iteration = 0; iteration <= edgeCount; ++iteration) {
    size_t index = iteration % count;
    if (iteration > 0) {
      verbs->push_back(PathVerb::Line);
      points->insert(points->end(), starts[index].begin(), starts[index].end());
    }
    if (rounded[index] && (iteration < edgeCount || !polygon.closed)) {
      auto previous = (index + count - 1) % polygon.directions.size();
      auto handle = ScaleModel(expression, distances[index], handles[index]);
      verbs->push_back(PathVerb::Cubic);
      points->insert(
          points->end(),
          {AddModel(expression, starts[index][0],
                    ScaleModel(expression, handle, polygon.directions[previous].x)),
           AddModel(expression, starts[index][1],
                    ScaleModel(expression, handle, polygon.directions[previous].y)),
           SubtractModel(expression, ends[index][0],
                         ScaleModel(expression, handle,
                                    polygon.directions[index % polygon.directions.size()].x)),
           SubtractModel(expression, ends[index][1],
                         ScaleModel(expression, handle,
                                    polygon.directions[index % polygon.directions.size()].y)),
           ends[index][0], ends[index][1]});
    }
  }
  if (polygon.closed) {
    verbs->push_back(PathVerb::Close);
  }
  return true;
}

bool CanonicalizeCornerPath(const std::vector<PathVerb>& topology,
                            std::vector<PathVerb>* actualVerbs, std::vector<double>* actualPoints) {
  bool hasCurves =
      std::find(actualVerbs->begin(), actualVerbs->end(), PathVerb::Cubic) != actualVerbs->end();
  size_t verbIndex = 0;
  size_t cursor = 0;
  std::vector<double> points;
  double x = 0;
  double y = 0;
  double firstX = 0;
  double firstY = 0;
  for (size_t index = 0; index < topology.size(); ++index) {
    auto verb = topology[index];
    if (verbIndex < actualVerbs->size() && (*actualVerbs)[verbIndex] == verb) {
      auto count = PointsForVerb(verb) * 2;
      if (count > actualPoints->size() - cursor) {
        return false;
      }
      points.insert(points.end(), actualPoints->begin() + cursor,
                    actualPoints->begin() + cursor + count);
      if (count > 0) {
        x = (*actualPoints)[cursor + count - 2];
        y = (*actualPoints)[cursor + count - 1];
      }
      if (verb == PathVerb::Move) {
        firstX = x;
        firstY = y;
      }
      cursor += count;
      ++verbIndex;
    } else if (verb == PathVerb::Cubic && !hasCurves) {
      points.insert(points.end(), {x, y, x, y, x, y});
    } else if (verb == PathVerb::Line) {
      if (!hasCurves && index + 1 < topology.size() && topology[index + 1] == PathVerb::Close) {
        x = firstX;
        y = firstY;
      }
      points.insert(points.end(), {x, y});
    } else {
      return false;
    }
  }
  if (cursor != actualPoints->size() || verbIndex != actualVerbs->size()) {
    return false;
  }
  *actualVerbs = topology;
  *actualPoints = std::move(points);
  return true;
}

enum class PreparedOutput {
  Geometry,
  Transform,
  Paint,
  Opacity,
  StrokeWidth,
  DashOffset,
  Primitive,
  Gradient
};

struct PreparedActiveRange {
  double start = 0;
  double end = 0;
  bool last = false;
};

class PreparedOutputEvaluator : public SVGNumericTrackEvaluator {
 public:
  std::shared_ptr<PreparedFrameCache> cache = nullptr;
  PreparedLeafSource reference = {};
  SVGExpressionEvaluator expression = {};
  SVGExpressionEvaluator winding = {};
  std::vector<SVGCompiledTransformPart> transformParts = {};
  PreparedActiveRange active = {};
  PreparedOutput output = PreparedOutput::Geometry;
  SVGErrorMetric metric = SVGErrorMetric::Scalar;
  std::vector<PathVerb> verbs = {};
  std::vector<double> inactiveValue = {};
  size_t pointLimit = 1000000;
  double geometryTolerance = 0.001;
  double documentScale = 1;
  double transformExtent = 1;
  size_t primitiveComponent = 0;
  bool canonicalCubics = false;
  bool cornerCanonical = false;
  bool sampledTrim = false;
  std::string gradientAttribute = {};
  size_t stopIndex = std::numeric_limits<size_t>::max();

  SVGErrorMetric errorMetric() const override {
    return metric;
  }

  bool isActive(double time) const {
    return time >= active.start && (time < active.end || (active.last && time == active.end));
  }

  bool evaluate(double time, std::vector<double>* values) const override {
    if (!isActive(time)) {
      *values = inactiveValue;
      return !values->empty();
    }
    if (cache == nullptr || !std::isfinite(time) || time < 0 || time >= 0x1p63) {
      return false;
    }
    const auto* leaf = cache->find(static_cast<int64_t>(time), reference.key);
    if (leaf == nullptr) {
      if (cache->at(static_cast<int64_t>(time)) == nullptr) {
        return false;
      }
      if (output == PreparedOutput::Opacity) {
        *values = {0};
        return true;
      }
      // A sampled trim has no analytic expression to fall back to, so a missing leaf is a gap in
      // the actual source geometry rather than a scalar value that could be extrapolated.
      if (sampledTrim) {
        return false;
      }
      return expression.evaluate(time, values);
    }
    if (leaf->op.paints.empty() || leaf->op.paintSnapshots.empty()) {
      return false;
    }
    const auto& paint = leaf->op.paintSnapshots.front();
    switch (output) {
      case PreparedOutput::Geometry: {
        if (leaf->op.shape == nullptr) {
          return false;
        }
        std::vector<PathVerb> actualVerbs;
        if (!SplitPath(leaf->op.shape->getPath(), pointLimit, geometryTolerance, &actualVerbs,
                       values) ||
            (canonicalCubics && !NormalizeLineCubics(&actualVerbs, values)) ||
            (cornerCanonical && !CanonicalizeCornerPath(verbs, &actualVerbs, values))) {
          return false;
        }
        return actualVerbs == verbs;
      }
      case PreparedOutput::Transform: {
        const auto& matrix = leaf->op.matrix;
        double a = matrix.getScaleX();
        double b = matrix.getSkewY();
        double c = matrix.getSkewX();
        double d = matrix.getScaleY();
        double sx = std::hypot(a, b);
        double angle = sx > 0 ? std::atan2(b, a) : (c != 0 || d != 0 ? std::atan2(-c, d) : 0);
        double cosine = std::cos(angle);
        double sine = std::sin(angle);
        double sy = cosine * d - sine * c;
        double skew = sx > 0 ? std::atan((cosine * c + sine * d) / sx) : 0;
        angle *= 57.2957795130823208768;
        std::vector<double> hint;
        if (winding.evaluate(time, &hint)) {
          angle += 360 * std::round((hint.front() - angle) / 360);
        }
        *values = {matrix.getTranslateX(),       matrix.getTranslateY(), angle, sx, sy,
                   skew * 57.2957795130823208768};
        return true;
      }
      case PreparedOutput::Paint: {
        const auto& color = paint.shaderIsSolid ? paint.shaderSolidColor : paint.colorSource.color;
        *values = {color.red, color.green, color.blue, color.alpha};
        return true;
      }
      case PreparedOutput::Opacity: {
        double value = static_cast<double>(paint.scopePainterAlpha) * paint.glyphAlpha;
        const auto* layer = leaf->frame->LookupLayer(leaf->layerPath);
        while (layer != nullptr && !layer->compositesAlpha) {
          value *= layer->alpha;
          layer = layer->parentLayer < leaf->frame->layers.size()
                      ? &leaf->frame->layers[layer->parentLayer]
                      : nullptr;
        }
        *values = {value};
        return true;
      }
      case PreparedOutput::StrokeWidth:
        *values = {leaf->op.paints.front().stroke.width};
        return true;
      case PreparedOutput::DashOffset:
        return expression.evaluate(time, values);
      case PreparedOutput::Gradient: {
        const auto& color = paint.colorSource;
        if (gradientAttribute == "gradientTransform") {
          auto matrix = paint.fitMatrix * color.matrix;
          *values = {matrix.getScaleX(), matrix.getSkewY(),      matrix.getSkewX(),
                     matrix.getScaleY(), matrix.getTranslateX(), matrix.getTranslateY()};
        } else if (stopIndex != std::numeric_limits<size_t>::max()) {
          if (stopIndex >= color.colors.size()) {
            return false;
          }
          if (gradientAttribute == "offset") {
            auto value = color.positions.empty()
                             ? (color.colors.size() <= 1
                                    ? 0
                                    : static_cast<double>(stopIndex) / (color.colors.size() - 1))
                             : color.positions[stopIndex];
            *values = {value};
          } else if (gradientAttribute == "stop-color") {
            const auto& value = color.colors[stopIndex];
            *values = {value.red, value.green, value.blue};
          } else {
            *values = {color.colors[stopIndex].alpha};
          }
        } else if (gradientAttribute == "x1") {
          *values = {color.start.x};
        } else if (gradientAttribute == "y1") {
          *values = {color.start.y};
        } else if (gradientAttribute == "x2") {
          *values = {color.end.x};
        } else if (gradientAttribute == "y2") {
          *values = {color.end.y};
        } else if (gradientAttribute == "cx") {
          *values = {color.center.x};
        } else if (gradientAttribute == "cy") {
          *values = {color.center.y};
        } else if (gradientAttribute == "r") {
          *values = {color.radius};
        } else {
          return false;
        }
        return true;
      }
      case PreparedOutput::Primitive: {
        if (leaf->op.shape == nullptr) {
          return false;
        }
        auto path = leaf->op.shape->getPath();
        auto bounds = path.getBounds();
        double roundness = 0;
        tgfx::RRect rectangle;
        if (path.isRRect(&rectangle)) {
          roundness = rectangle.radii()[0].x;
        }
        const double components[] = {bounds.left,      bounds.top,         bounds.width(),
                                     bounds.height(),  roundness,          bounds.centerX(),
                                     bounds.centerY(), bounds.width() / 2, bounds.height() / 2};
        if (primitiveComponent >= 9) {
          return false;
        }
        *values = {components[primitiveComponent]};
        return true;
      }
    }
    return false;
  }

  double residualBound(double start, double end, const std::vector<double>& a,
                       const std::vector<double>& b) const override {
    if (end <= active.start || start >= active.end) {
      return 0;
    }
    if (start < active.start || end > active.end) {
      return std::numeric_limits<double>::infinity();
    }
    if (output == PreparedOutput::Geometry && sampledTrim) {
      if (a.size() != b.size() || a.empty() || a.size() % 2 != 0) {
        return std::numeric_limits<double>::infinity();
      }
      double displacement = 0;
      for (size_t i = 0; i < a.size(); i += 2) {
        double dx = a[i] - b[i];
        double dy = a[i + 1] - b[i + 1];
        if (!std::isfinite(dx) || !std::isfinite(dy)) {
          return std::numeric_limits<double>::infinity();
        }
        displacement = std::max(displacement, std::hypot(dx, dy));
      }
      // The trimmed contour is static, so the largest control-point travel is the certificate's
      // main term; a midpoint probe must never replace this whole-interval displacement.
      return std::nextafter(displacement * documentScale, std::numeric_limits<double>::infinity());
    }
    if (output == PreparedOutput::Transform) {
      std::vector<double> errors;
      std::vector<SVGExpressionBounds> ranges;
      if (!expression.residualBounds(start, end, a, b, &errors) ||
          !expression.bounds(start, end, &ranges)) {
        return std::numeric_limits<double>::infinity();
      }
      return SVGTrackCompiler::TransformError(transformParts, ranges, errors, transformExtent) *
             documentScale;
    }
    auto error = expression.residualBound(start, end, a, b);
    return std::nextafter(error * documentScale, std::numeric_limits<double>::infinity());
  }

  double quantizationBound(double start, double end, const std::vector<double>& a,
                           const std::vector<double>& b) const override {
    if (output == PreparedOutput::Transform && start < active.end && end > active.start) {
      std::vector<SVGExpressionBounds> ranges;
      if (!expression.bounds(start, end, &ranges)) {
        return std::numeric_limits<double>::infinity();
      }
      std::vector<double> errors;
      for (size_t i = 0; i < a.size(); ++i) {
        auto magnitude = std::max({1.0, std::fabs(a[i]), std::fabs(b[i])});
        errors.push_back(8 * std::numeric_limits<float>::epsilon() * magnitude + 1e-6);
      }
      return SVGTrackCompiler::TransformError(transformParts, ranges, errors, transformExtent) *
             documentScale;
    }
    return std::nextafter(
        SVGNumericTrackEvaluator::quantizationBound(start, end, a, b) * documentScale,
        std::numeric_limits<double>::infinity());
  }
};

void InitPreparedBudget(const std::shared_ptr<SVGExportBudget>& shared,
                        const SVGExportOptions& options, SVGTrackBudget* budget) {
  budget->shared = shared;
  budget->maxSamplesPerTrack = shared->limits.maxSamplesPerTrack;
  budget->maxTotalSamples = shared->limits.maxTotalSamples;
  budget->maxDepth = shared->limits.maxSubdivisionDepth;
  budget->tolerance = options.animation.maxPositionError;
  budget->alphaTolerance = options.animation.maxAlphaError;
  budget->colorTolerance = 1.0 / 255;
}

bool CompilePreparedOutput(PreparedOutputEvaluator* evaluator, const SVGTrackClock& clock,
                           const std::vector<double>& boundaries, const SVGExportOptions& options,
                           const std::shared_ptr<SVGExportBudget>& shared,
                           SVGCompiledNumericTrack* result) {
  SVGTrackBudget budget;
  InitPreparedBudget(shared, options, &budget);
  budget.instancePath = evaluator->reference.layerPath;
  budget.tolerance = evaluator->metric == SVGErrorMetric::Alpha ? budget.alphaTolerance
                     : evaluator->metric == SVGErrorMetric::Color
                         ? budget.colorTolerance
                         : options.animation.maxPositionError;
  auto time = evaluator->active.start;
  if (!evaluator->evaluate(time, &evaluator->inactiveValue)) {
    return false;
  }
  return SVGTrackCompiler::CompileLinear(*evaluator, {}, clock, &budget, result, boundaries);
}

SVGCompiledTrack VisibilityGate(const SVGTrackClock& clock, const std::vector<double>& boundaries,
                                const PreparedActiveRange& active) {
  SVGCompiledTrack gate;
  gate.clock = clock;
  gate.initialValue = active.start == 0;
  for (size_t i = 0; i + 1 < boundaries.size(); ++i) {
    bool visible = boundaries[i] >= active.start && boundaries[i] < active.end;
    gate.segments.push_back({boundaries[i],
                             boundaries[i + 1],
                             visible,
                             visible,
                             SVGCompiledSegmentKind::Hold,
                             {0, 0, 1, 1}});
    gate.certificates.push_back({boundaries[i], boundaries[i + 1], 0, 0, 0});
    gate.events.push_back({boundaries[i], visible,
                           i == 0 ? visible : std::get<bool>(gate.segments[i - 1].startValue)});
  }
  gate.events.push_back(
      {boundaries.back(), active.last,
       gate.segments.empty() ? false : std::get<bool>(gate.segments.back().startValue)});
  return gate;
}

bool BuildDecomposedTransformModel(const PreparedLeafSource& source, const tgfx::Matrix& rawMatrix,
                                   SVGAnimationWriter* writer, PreparedOutputEvaluator* evaluator) {
  const auto* layer = source.frame->LookupLayer(source.layerPath);
  if (layer == nullptr) {
    return false;
  }
  auto* expression = &evaluator->expression;
  std::vector<size_t> matrix;
  if (!BuildTransformModel(source, source.glyphLeaf ? rawMatrix : tgfx::Matrix::I(), writer,
                           expression, &matrix, false, !source.glyphLeaf)) {
    return false;
  }
  auto hint = expression->Constant(std::atan2(rawMatrix.getSkewY(), rawMatrix.getScaleX()) *
                                   57.2957795130823208768);
  for (const auto& dependency : source.op.dependencies) {
    const auto* node = SourceNode(*layer, dependency.sourceTag);
    if (node == nullptr) {
      continue;
    }
    if (dependency.kind == tgfx::VectorGeometryDependency::Kind::GroupTransform &&
        (node->nodeType() == NodeType::Group || node->nodeType() == NodeType::TextBox)) {
      auto rotation = SourceExpression(expression, *writer, *source.frame, *layer, node,
                                       dependency.runtimeEndpoint, "rotation",
                                       static_cast<const Group*>(node)->rotation);
      hint = AddModel(expression, hint, rotation);
    } else if (dependency.kind == tgfx::VectorGeometryDependency::Kind::Repeater) {
      auto* repeater = static_cast<const Repeater*>(node);
      for (const auto& copy : source.op.copyProvenance) {
        if (copy.sourceTag == node && copy.runtimeEndpoint == dependency.runtimeEndpoint) {
          auto rotation =
              SourceExpression(expression, *writer, *source.frame, *layer, node,
                               dependency.runtimeEndpoint, "rotation", repeater->rotation);
          auto offset = SourceExpression(expression, *writer, *source.frame, *layer, node,
                                         dependency.runtimeEndpoint, "offset", repeater->offset);
          auto progress = AddModel(
              expression, expression->Constant(static_cast<double>(copy.copyIndex)), offset);
          hint = AddModel(expression, hint, MultiplyModel(expression, rotation, progress));
          break;
        }
      }
    }
  }
  evaluator->winding = *expression;
  evaluator->winding.Outputs({hint});
  auto normX =
      expression->Unary(SVGExpressionOperator::Sqrt,
                        AddModel(expression, MultiplyModel(expression, matrix[0], matrix[0]),
                                 MultiplyModel(expression, matrix[1], matrix[1])));
  auto normY =
      expression->Unary(SVGExpressionOperator::Sqrt,
                        AddModel(expression, MultiplyModel(expression, matrix[2], matrix[2]),
                                 MultiplyModel(expression, matrix[3], matrix[3])));
  auto angle = expression->Binary(SVGExpressionOperator::Atan2, matrix[1], matrix[0]);
  auto fallback =
      expression->Select(ScaleModel(expression, normY, -1), expression->Constant(0),
                         expression->Binary(SVGExpressionOperator::Atan2,
                                            ScaleModel(expression, matrix[2], -1), matrix[3]));
  angle = expression->Select(ScaleModel(expression, normX, -1), fallback, angle);
  auto sine = expression->Unary(SVGExpressionOperator::Sin, angle);
  auto cosine = expression->Unary(SVGExpressionOperator::Cos, angle);
  auto scaleY = SubtractModel(expression, MultiplyModel(expression, cosine, matrix[3]),
                              MultiplyModel(expression, sine, matrix[2]));
  auto shear = AddModel(expression, MultiplyModel(expression, cosine, matrix[2]),
                        MultiplyModel(expression, sine, matrix[3]));
  auto skew = expression->Select(
      ScaleModel(expression, normX, -1), expression->Constant(0),
      expression->Unary(SVGExpressionOperator::Atan,
                        expression->Binary(SVGExpressionOperator::Divide, shear, normX)));
  auto degrees = ScaleModel(expression, angle, 57.2957795130823208768);
  auto turns = expression->Unary(
      SVGExpressionOperator::Floor,
      ScaleModel(
          expression,
          AddModel(expression, SubtractModel(expression, hint, degrees), expression->Constant(180)),
          1.0 / 360));
  degrees = AddModel(expression, degrees, ScaleModel(expression, turns, 360));
  expression->Outputs({matrix[4], matrix[5], degrees, normX, scaleY,
                       ScaleModel(expression, skew, 57.2957795130823208768)});
  evaluator->transformParts = {{"translate", 0, 2},
                               {"rotate", 2, 1},
                               {"scale", 3, 2},
                               {"skewX", 5, 1}};
  return true;
}

bool BuildPrimitiveModel(const PreparedLeafSource& source, const Node* node,
                         SVGAnimationWriter* writer, SVGExpressionEvaluator* expression,
                         std::vector<size_t>* values) {
  const auto* layer = source.frame->LookupLayer(source.layerPath);
  if (layer == nullptr || source.op.shape == nullptr) {
    return false;
  }
  auto bounds = source.op.shape->getPath().getBounds();
  const char* names[] = {"position.x", "position.y", "size.width", "size.height", "roundness"};
  const double defaults[] = {
      bounds.centerX(), bounds.centerY(), bounds.width(), bounds.height(),
      node->nodeType() == NodeType::Rectangle ? static_cast<const Rectangle*>(node)->roundness : 0};
  size_t parameters[5] = {};
  for (size_t i = 0; i < 5; ++i) {
    parameters[i] = SourceExpression(expression, *writer, *source.frame, *layer, node,
                                     source.op.sourceEndpoint, names[i], defaults[i]);
  }
  auto minimum = expression->Constant(5e-3f);
  auto width = expression->Binary(SVGExpressionOperator::Max, parameters[2], minimum);
  auto height = expression->Binary(SVGExpressionOperator::Max, parameters[3], minimum);
  auto halfWidth = ScaleModel(expression, width, 0.5);
  auto halfHeight = ScaleModel(expression, height, 0.5);
  auto roundness = expression->Unary(SVGExpressionOperator::Clamp, parameters[4], 0,
                                     std::numeric_limits<float>::max());
  roundness =
      expression->Binary(SVGExpressionOperator::Min, roundness,
                         expression->Binary(SVGExpressionOperator::Min, halfWidth, halfHeight));
  *values = {SubtractModel(expression, parameters[0], halfWidth),
             SubtractModel(expression, parameters[1], halfHeight),
             width,
             height,
             roundness,
             parameters[0],
             parameters[1],
             halfWidth,
             halfHeight};
  return true;
}

double MatrixNorm(const tgfx::Matrix3D& matrix) {
  auto w = std::fabs(matrix.getRowColumn(3, 3));
  if (w == 0 || matrix.getRowColumn(3, 0) != 0 || matrix.getRowColumn(3, 1) != 0) {
    return std::numeric_limits<double>::infinity();
  }
  return std::max({1.0,
                   static_cast<double>(std::fabs(matrix.getRowColumn(0, 0)) +
                                       std::fabs(matrix.getRowColumn(0, 1))) /
                       w,
                   static_cast<double>(std::fabs(matrix.getRowColumn(1, 0)) +
                                       std::fabs(matrix.getRowColumn(1, 1))) /
                       w});
}

double WholeScalarMagnitude(const Channel* channel, const SVGTrackClock& clock) {
  std::vector<double> frames;
  if (!SVGTrackCompiler::CollectFrames(channel, clock.endFrame(), &frames)) {
    return std::numeric_limits<double>::infinity();
  }
  double magnitude = 0;
  for (size_t i = 0; i + 1 < frames.size(); ++i) {
    std::vector<SVGInterval> ranges;
    if (!SVGTrackCompiler::Range(channel, frames[i], frames[i + 1], &ranges) || ranges.empty()) {
      return std::numeric_limits<double>::infinity();
    }
    magnitude = std::max({magnitude, std::fabs(ranges[0].low), std::fabs(ranges[0].high)});
  }
  return magnitude;
}

bool FlatPlaneThroughout(const SVGFrameSnapshot& frame, const SVGInstanceLayerSnapshot* layer,
                         const SVGAnimationPlan* plan) {
  size_t depth = 0;
  while (layer != nullptr && depth++ < 64) {
    const auto& matrix = layer->matrix3D;
    if (matrix.getRowColumn(2, 0) != 0 || matrix.getRowColumn(2, 1) != 0 ||
        matrix.getRowColumn(2, 3) != 0) {
      return false;
    }
    const auto* bindings =
        layer->isBindingTarget ? plan->BindingsFor(layer->instancePath, layer->source) : nullptr;
    if (bindings != nullptr) {
      for (const auto& binding : *bindings) {
        const auto& name = binding.channel->name;
        if ((name == "z" || name == "rotation.x" || name == "rotation.y" || name == "anchor.z") &&
            WholeScalarMagnitude(binding.channel, SVGTrackCompiler::Clock(binding)) != 0) {
          return false;
        }
        if (name == "matrix3D") {
          std::vector<double> keys;
          if (!SVGTrackCompiler::CollectFrames(
                  binding.channel, SVGTrackCompiler::Clock(binding).endFrame(), &keys)) {
            return false;
          }
          for (size_t i = 0; i + 1 < keys.size(); ++i) {
            std::vector<SVGInterval> values;
            if (!SVGTrackCompiler::Range(binding.channel, keys[i], keys[i + 1], &values) ||
                values.size() != 16) {
              return false;
            }
            for (size_t component : {2u, 6u, 14u}) {
              if (values[component].low != 0 || values[component].high != 0) {
                return false;
              }
            }
          }
        }
      }
    }
    layer = layer->parentLayer < frame.layers.size() ? &frame.layers[layer->parentLayer] : nullptr;
  }
  return true;
}

double DocumentScale(const PreparedLeafSource& leaf, const SVGAnimationPlan* plan) {
  const auto* current = leaf.frame->LookupLayer(leaf.layerPath);
  double result = 1;
  bool flat = FlatPlaneThroughout(*leaf.frame, current, plan);
  size_t depth = 0;
  while (current != nullptr && depth++ < 64) {
    double norm = MatrixNorm(current->matrix3D);
    const auto* bindings = current->isBindingTarget
                               ? plan->BindingsFor(current->instancePath, current->source)
                               : nullptr;
    if (bindings != nullptr) {
      for (const auto& binding : *bindings) {
        const auto& name = binding.channel->name;
        if ((name == "perspective" || name == "anchor.z") && !flat) {
          return std::numeric_limits<double>::infinity();
        }
        if (name == "scale.x" || name == "scale.y" || name == "scale.z") {
          norm *= std::max(1.0,
                           WholeScalarMagnitude(binding.channel, SVGTrackCompiler::Clock(binding)));
        } else if (name == "rotation.z" || name == "rotation.x" || name == "rotation.y") {
          norm *= 1.41421356237309504880;
        } else if (name == "skew.x" || name == "skew.y") {
          auto angle = WholeScalarMagnitude(binding.channel, SVGTrackCompiler::Clock(binding));
          if (angle >= 90) {
            return std::numeric_limits<double>::infinity();
          }
          norm *= 1 + std::fabs(std::tan(angle * 0.017453292519943295769));
        } else if (name == "matrix" || name == "matrix3D") {
          std::vector<double> frames;
          if (!SVGTrackCompiler::CollectFrames(
                  binding.channel, SVGTrackCompiler::Clock(binding).endFrame(), &frames)) {
            return std::numeric_limits<double>::infinity();
          }
          double bound = 1;
          for (size_t i = 0; i + 1 < frames.size(); ++i) {
            std::vector<SVGInterval> values;
            if (!SVGTrackCompiler::Range(binding.channel, frames[i], frames[i + 1], &values)) {
              return std::numeric_limits<double>::infinity();
            }
            if (name == "matrix" && values.size() == 6) {
              auto skew = std::max(std::fabs(values[3].low), std::fabs(values[3].high));
              if (skew >= 90) {
                return std::numeric_limits<double>::infinity();
              }
              auto scale = std::max({1.0, std::fabs(values[4].low), std::fabs(values[4].high),
                                     std::fabs(values[5].low), std::fabs(values[5].high)});
              bound = std::max(
                  bound, 2 * scale * (1 + std::fabs(std::tan(skew * 0.017453292519943295769))));
            } else if (name == "matrix3D" && values.size() == 16) {
              if (values[3].low != 0 || values[3].high != 0 || values[7].low != 0 ||
                  values[7].high != 0) {
                return std::numeric_limits<double>::infinity();
              }
              auto w = std::min(std::fabs(values[15].low), std::fabs(values[15].high));
              if ((values[15].low <= 0 && values[15].high >= 0) || w <= 0) {
                return std::numeric_limits<double>::infinity();
              }
              auto a = std::max(std::fabs(values[0].low), std::fabs(values[0].high));
              auto b = std::max(std::fabs(values[1].low), std::fabs(values[1].high));
              auto c = std::max(std::fabs(values[4].low), std::fabs(values[4].high));
              auto d = std::max(std::fabs(values[5].low), std::fabs(values[5].high));
              bound = std::max(bound, std::max(a + c, b + d) / w);
            }
          }
          norm *= bound;
        }
      }
    }
    result = std::nextafter(result * norm, std::numeric_limits<double>::infinity());
    current = current->parentLayer < leaf.frame->layers.size()
                  ? &leaf.frame->layers[current->parentLayer]
                  : nullptr;
  }
  return result;
}

const Node* PaintSource(const PreparedLeafSource& leaf) {
  const auto* layer = leaf.frame->LookupLayer(leaf.layerPath);
  if (layer == nullptr || layer->instanceIndex >= leaf.frame->instances.size()) {
    return nullptr;
  }
  for (const auto& endpoint : leaf.frame->instances[layer->instanceIndex]->resourceEndpoints) {
    if (endpoint.identity == leaf.op.colorSource.get() && endpoint.node != nullptr &&
        endpoint.node->nodeType() != NodeType::ColorStop &&
        endpoint.node->nodeType() != NodeType::Image) {
      return endpoint.node;
    }
  }
  return nullptr;
}

bool DynamicGeometryBeforeMerge(const PreparedLeafSource& leaf, SVGAnimationWriter* writer) {
  const auto* layer = leaf.frame->LookupLayer(leaf.layerPath);
  if (layer == nullptr) {
    return true;
  }
  bool merged = false;
  for (const auto& dependency : leaf.op.dependencies) {
    merged = merged || dependency.kind == tgfx::VectorGeometryDependency::Kind::Merge;
  }
  if (!merged) {
    return false;
  }
  for (const auto& origin : leaf.op.sourceProvenance) {
    auto* node = SourceNode(*layer, origin.sourceTag);
    if (NodeAnimated(*writer, *leaf.frame, *layer, node, origin.runtimeEndpoint)) {
      return true;
    }
  }
  for (const auto& dependency : leaf.op.dependencies) {
    if (dependency.kind == tgfx::VectorGeometryDependency::Kind::Merge) {
      return false;
    }
    const auto* node = SourceNode(*layer, dependency.sourceTag);
    if (NodeAnimated(*writer, *leaf.frame, *layer, node, dependency.runtimeEndpoint)) {
      return true;
    }
  }
  return false;
}

const SVGAnimationBinding* LaterWrite(const SVGAnimationBinding* a, const SVGAnimationBinding* b) {
  if (a == nullptr) {
    return b;
  }
  if (b == nullptr) {
    return a;
  }
  return a->driverOrdinal < b->driverOrdinal ||
                 (a->driverOrdinal == b->driverOrdinal && a->writeOrdinal < b->writeOrdinal)
             ? b
             : a;
}

bool BuildPaintModel(const PreparedLeafSource& leaf, SVGAnimationWriter* writer,
                     SVGExpressionEvaluator* expression) {
  const auto* layer = leaf.frame->LookupLayer(leaf.layerPath);
  if (layer == nullptr || leaf.op.paintSnapshots.empty()) {
    return false;
  }
  const auto& snapshot = leaf.op.paintSnapshots.front();
  const auto* resource = PaintSource(leaf);
  const auto* painter = SourceNode(*layer, leaf.op.painterTag);
  const auto* color = writer->plan()->Find(layer->instancePath, resource, "color");
  const auto* paintColor =
      leaf.frame->IsBindingEndpoint(layer->instancePath, painter, leaf.op.painterEndpoint)
          ? writer->plan()->Find(layer->instancePath, painter, "color")
          : nullptr;
  const auto* effective = LaterWrite(color, paintColor);
  const auto& value =
      snapshot.shaderIsSolid ? snapshot.shaderSolidColor : snapshot.colorSource.color;
  std::vector<size_t> roots;
  const double defaults[] = {value.red, value.green, value.blue, value.alpha};
  for (size_t i = 0; i < 4; ++i) {
    roots.push_back(effective == nullptr ? expression->Constant(defaults[i])
                                         : expression->Keyframe(*effective, i));
  }
  expression->Outputs(roots);
  return true;
}

bool DynamicShapeModifier(const PreparedLeafSource& leaf, SVGAnimationWriter* writer) {
  const auto* layer = leaf.frame->LookupLayer(leaf.layerPath);
  if (layer == nullptr) {
    return true;
  }
  for (const auto& dependency : leaf.op.dependencies) {
    if (dependency.kind == tgfx::VectorGeometryDependency::Kind::GroupTransform ||
        dependency.kind == tgfx::VectorGeometryDependency::Kind::Repeater) {
      continue;
    }
    const auto* node = SourceNode(*layer, dependency.sourceTag);
    if (NodeAnimated(*writer, *leaf.frame, *layer, node, dependency.runtimeEndpoint)) {
      return true;
    }
  }
  return false;
}

const RoundCorner* SingleDynamicCorner(const PreparedLeafSource& leaf, SVGAnimationWriter* writer,
                                       const void** endpoint) {
  const auto* layer = leaf.frame->LookupLayer(leaf.layerPath);
  if (layer == nullptr) {
    return nullptr;
  }
  const RoundCorner* result = nullptr;
  for (const auto& dependency : leaf.op.dependencies) {
    if (dependency.kind == tgfx::VectorGeometryDependency::Kind::GroupTransform ||
        dependency.kind == tgfx::VectorGeometryDependency::Kind::Repeater) {
      continue;
    }
    const auto* node = SourceNode(*layer, dependency.sourceTag);
    if (dependency.kind != tgfx::VectorGeometryDependency::Kind::RoundCorner || node == nullptr ||
        node->nodeType() != NodeType::RoundCorner || result != nullptr ||
        !NodeAnimated(*writer, *leaf.frame, *layer, node, dependency.runtimeEndpoint)) {
      return nullptr;
    }
    result = static_cast<const RoundCorner*>(node);
    *endpoint = dependency.runtimeEndpoint;
  }
  return result;
}

const TrimPath* SingleDynamicTrim(const PreparedLeafSource& leaf, SVGAnimationWriter* writer,
                                  const void** endpoint) {
  const auto* layer = leaf.frame->LookupLayer(leaf.layerPath);
  if (layer == nullptr) {
    return nullptr;
  }
  const TrimPath* result = nullptr;
  for (const auto& dependency : leaf.op.dependencies) {
    if (dependency.kind == tgfx::VectorGeometryDependency::Kind::GroupTransform ||
        dependency.kind == tgfx::VectorGeometryDependency::Kind::Repeater) {
      continue;
    }
    const auto* node = SourceNode(*layer, dependency.sourceTag);
    if (dependency.kind != tgfx::VectorGeometryDependency::Kind::TrimPath || node == nullptr ||
        node->nodeType() != NodeType::TrimPath || result != nullptr ||
        !NodeAnimated(*writer, *leaf.frame, *layer, node, dependency.runtimeEndpoint)) {
      return nullptr;
    }
    result = static_cast<const TrimPath*>(node);
    *endpoint = dependency.runtimeEndpoint;
  }
  return result;
}

bool IsTrimGeometryLeaf(const PreparedLeafSource& leaf, SVGAnimationWriter* writer) {
  const void* endpoint = nullptr;
  if (SingleDynamicTrim(leaf, writer, &endpoint) == nullptr || leaf.glyphLeaf ||
      leaf.op.shape == nullptr) {
    return false;
  }
  const auto* layer = leaf.frame->LookupLayer(leaf.layerPath);
  const auto* source = layer == nullptr ? nullptr : SourceNode(*layer, leaf.op.sourceTag);
  if (source == nullptr ||
      NodeAnimated(*writer, *leaf.frame, *layer, source, leaf.op.sourceEndpoint)) {
    return false;
  }
  return source->nodeType() == NodeType::Rectangle || source->nodeType() == NodeType::Path ||
         source->nodeType() == NodeType::Polystar || source->nodeType() == NodeType::Ellipse;
}

bool TrimGeometry(const PreparedLeafSource& leaf, PreparedFrameCache* cache, int64_t elapsedUs,
                  size_t pointLimit, std::vector<PathVerb>* verbs, std::vector<double>* points) {
  const auto* leaves = cache->at(elapsedUs);
  if (leaves == nullptr) {
    return false;
  }
  const auto* sample = cache->find(elapsedUs, leaf.key);
  if (sample == nullptr || sample->op.shape == nullptr) {
    // A trimmed draw may legitimately disappear while its range is empty; a surviving draw from
    // the same source means the leaf identity moved to a branch this model cannot partition.
    for (const auto& candidate : *leaves) {
      if (candidate.op.sourceTag == leaf.op.sourceTag) {
        return false;
      }
    }
    verbs->clear();
    points->clear();
    return true;
  }
  return SplitPath(sample->op.shape->getPath(), pointLimit, 0.001, verbs, points);
}

double TrimClockStep(const SVGAnimationWriter& writer, const TrimPath* trim,
                     const SVGTrackClock& clock) {
  double rate = 60;
  const auto* bindings = writer.BindingsFor(trim);
  if (bindings != nullptr) {
    for (const auto& binding : *bindings) {
      if (binding.animation != nullptr && binding.animation->frameRate > 0) {
        rate = std::max(rate, static_cast<double>(binding.animation->frameRate));
      }
    }
  }
  // The document clock counts microseconds, so one authored frame spans frameRate / rate frames.
  return clock.frameRate / rate;
}

enum class TrimTopology { Stable, Split, Rejected };

TrimTopology FindTrimSplit(const PreparedLeafSource& leaf, PreparedFrameCache* cache,
                           const SVGAnimationWriter& writer, const TrimPath* trim,
                           const PreparedActiveRange& active, const SVGTrackClock& clock,
                           size_t pointLimit, size_t sampleLimit, double* splitFrame) {
  if (splitFrame == nullptr || active.end <= active.start || !(clock.frameRate > 0) ||
      sampleLimit < 2) {
    return TrimTopology::Rejected;
  }
  auto step = TrimClockStep(writer, trim, clock);
  if (!std::isfinite(step) || step < 1) {
    step = 1;
  }
  auto count = static_cast<size_t>(std::ceil((active.end - active.start) / step)) + 1;
  if (count > sampleLimit || count < 2) {
    return TrimTopology::Rejected;
  }
  auto startUs = static_cast<int64_t>(std::ceil(active.start));
  auto endUs = static_cast<int64_t>(std::floor(active.end));
  if (endUs <= startUs) {
    return TrimTopology::Stable;
  }
  std::vector<PathVerb> reference;
  std::vector<double> points;
  if (!TrimGeometry(leaf, cache, startUs, pointLimit, &reference, &points)) {
    return TrimTopology::Rejected;
  }
  auto stepUs = std::max<int64_t>(1, static_cast<int64_t>(std::ceil(step)));
  auto previous = startUs;
  for (auto us = std::min(startUs + stepUs, endUs);; us = std::min(us + stepUs, endUs)) {
    std::vector<PathVerb> actual;
    if (!TrimGeometry(leaf, cache, us, pointLimit, &actual, &points)) {
      return TrimTopology::Rejected;
    }
    if (actual != reference) {
      int64_t low = previous;
      int64_t high = us;
      while (high - low > 1) {
        auto middle = low + (high - low) / 2;
        std::vector<PathVerb> probe;
        if (!TrimGeometry(leaf, cache, middle, pointLimit, &probe, &points)) {
          return TrimTopology::Rejected;
        }
        if (probe == reference) {
          low = middle;
        } else {
          high = middle;
        }
      }
      if (high > startUs && high < endUs) {
        *splitFrame = static_cast<double>(high);
        return TrimTopology::Split;
      }
      return TrimTopology::Stable;
    }
    previous = us;
    if (us >= endUs) {
      break;
    }
  }
  return TrimTopology::Stable;
}

double AffineNormOver(SVGExpressionEvaluator expression, const std::vector<size_t>& matrix,
                      double start, double end) {
  expression.Outputs(matrix);
  std::vector<SVGExpressionBounds> values;
  if (matrix.size() != 6 || !expression.bounds(start, end, &values)) {
    return std::numeric_limits<double>::infinity();
  }
  double magnitudes[4] = {};
  for (size_t i = 0; i < 4; ++i) {
    magnitudes[i] = std::max(std::fabs(values[i].value.low), std::fabs(values[i].value.high)) +
                    values[i].roundoff;
  }
  return std::max({1.0, magnitudes[0] + magnitudes[2], magnitudes[1] + magnitudes[3]});
}

bool BuildBasicRecord(const PreparedLeafSource& leaf, const PreparedActiveRange& active,
                      const std::shared_ptr<PreparedFrameCache>& cache, const SVGTrackClock& clock,
                      const std::vector<double>& boundaries, const SVGExportOptions& options,
                      const std::shared_ptr<SVGExportBudget>& shared, SVGAnimationWriter* writer,
                      SVGPreparedCompiledRecord* record, double* splitFrame, bool* skipRecord,
                      std::vector<std::string>* warnings) {
  const auto* layer = leaf.frame->LookupLayer(leaf.layerPath);
  if (layer == nullptr || leaf.op.paintSnapshots.empty()) {
    return false;
  }
  const auto* source = SourceNode(*layer, leaf.op.sourceTag);
  if (DynamicGeometryBeforeMerge(leaf, writer)) {
    return FailPrepared(
        shared, leaf.layerPath, source,
        "dynamic boolean input lacks a closed intersection/topology certificate (class B)",
        warnings);
  }
  const void* trimEndpoint = nullptr;
  const auto* trim = SingleDynamicTrim(leaf, writer, &trimEndpoint);
  bool sourceAnimated = NodeAnimated(*writer, *leaf.frame, *layer, source, leaf.op.sourceEndpoint);
  bool trimSupported =
      trim != nullptr && !sourceAnimated && !leaf.glyphLeaf && leaf.op.shape != nullptr &&
      source != nullptr &&
      (source->nodeType() == NodeType::Rectangle || source->nodeType() == NodeType::Path ||
       source->nodeType() == NodeType::Polystar || source->nodeType() == NodeType::Ellipse);
  std::vector<PathVerb> trimVerbs;
  std::vector<double> trimPoints;
  if (trimSupported) {
    auto topology = FindTrimSplit(leaf, cache.get(), *writer, trim, active, clock,
                                  shared->limits.maxGeometryPoints,
                                  shared->limits.maxSamplesPerTrack, splitFrame);
    if (topology == TrimTopology::Rejected) {
      return FailPrepared(shared, leaf.layerPath, source,
                          "trim topology cannot be enclosed by an integer-frame proof", warnings);
    }
    if (topology == TrimTopology::Split) {
      return false;
    }
    if (!TrimGeometry(leaf, cache.get(), static_cast<int64_t>(std::ceil(active.start)),
                      shared->limits.maxGeometryPoints, &trimVerbs, &trimPoints)) {
      return FailPrepared(shared, leaf.layerPath, source,
                          "trim source geometry has no stable initial verb topology", warnings);
    }
    if (trimVerbs.empty() && skipRecord != nullptr) {
      *skipRecord = true;
      return true;
    }
  }
  *record = {};
  record->key = leaf.key;
  record->sourceGlyphOrdinal = leaf.sourceGlyphOrdinal;
  record->prototype = leaf.op;
  record->prototypeFrame = leaf.frame;
  record->visibilityGate = VisibilityGate(clock, boundaries, active);
  PreparedOutputEvaluator opacity;
  opacity.cache = cache;
  opacity.reference = leaf;
  opacity.active = active;
  opacity.output = PreparedOutput::Opacity;
  opacity.metric = SVGErrorMetric::Alpha;
  size_t alpha = 0;
  if (!BuildOpacityModel(leaf, writer, &opacity.expression, &alpha, &record->layerAlphaIncluded)) {
    return false;
  }
  opacity.expression.Outputs({alpha});
  if (!CompilePreparedOutput(&opacity, clock, boundaries, options, shared, &record->opacity)) {
    return false;
  }
  const auto& color = leaf.op.paintSnapshots.front();
  if (color.colorSource.kind == tgfx::VectorColorSnapshot::Kind::Solid || color.shaderIsSolid) {
    PreparedOutputEvaluator paint;
    paint.cache = cache;
    paint.reference = leaf;
    paint.active = active;
    paint.output = PreparedOutput::Paint;
    paint.metric = SVGErrorMetric::Color;
    if (!BuildPaintModel(leaf, writer, &paint.expression) ||
        !CompilePreparedOutput(&paint, clock, boundaries, options, shared, &record->paint)) {
      return false;
    }
  }
  const auto* painter = SourceNode(*layer, leaf.op.painterTag);
  if (leaf.op.paints.front().style == tgfx::PaintStyle::Stroke) {
    PreparedOutputEvaluator width;
    width.cache = cache;
    width.reference = leaf;
    width.active = active;
    width.output = PreparedOutput::StrokeWidth;
    width.metric = SVGErrorMetric::Position;
    width.documentScale = DocumentScale(leaf, writer->plan());
    auto root =
        SourceExpression(&width.expression, *writer, *leaf.frame, *layer, painter,
                         leaf.op.painterEndpoint, "width", leaf.op.paints.front().stroke.width);
    width.expression.Outputs({root});
    if (!CompilePreparedOutput(&width, clock, boundaries, options, shared, &record->strokeWidth)) {
      return false;
    }
    PreparedOutputEvaluator dashOffset;
    dashOffset.cache = cache;
    dashOffset.reference = leaf;
    dashOffset.active = active;
    dashOffset.output = PreparedOutput::DashOffset;
    dashOffset.metric = SVGErrorMetric::Position;

    auto dashRoot = SourceExpression(&dashOffset.expression, *writer, *leaf.frame, *layer, painter,
                                     leaf.op.painterEndpoint, "dashOffset", 0.0);
    dashOffset.expression.Outputs({dashRoot});
    if (!CompilePreparedOutput(&dashOffset, clock, boundaries, options, shared,
                               &record->strokeDashOffset)) {
      return false;
    }
  }
  tgfx::VectorDrawOp raw;
  if (source != nullptr && !PrepareRawSource(cache->session, options, leaf, &raw)) {
    return FailPrepared(shared, leaf.layerPath, source, "actual raw source prepare failed",
                        warnings);
  }
  if (source == nullptr) {
    raw.matrix = tgfx::Matrix::I();
  }
  double documentScale = DocumentScale(leaf, writer->plan());
  if (!std::isfinite(documentScale)) {
    return FailPrepared(shared, leaf.layerPath, source,
                        "complete ancestor projection lacks finite document-space bounds",
                        warnings);
  }
  PreparedOutputEvaluator transform;
  transform.cache = cache;
  transform.reference = leaf;
  transform.active = active;
  transform.output = PreparedOutput::Transform;
  transform.metric = SVGErrorMetric::Position;
  transform.documentScale = documentScale;
  const auto bodyBounds = leaf.op.shape != nullptr ? leaf.op.shape->getPath().getBounds()
                                                   : leaf.op.textBlob->getBounds();
  transform.transformExtent = std::max({1.0, std::fabs(static_cast<double>(bodyBounds.left)),
                                        std::fabs(static_cast<double>(bodyBounds.right)),
                                        std::fabs(static_cast<double>(bodyBounds.top)),
                                        std::fabs(static_cast<double>(bodyBounds.bottom))});
  if (!BuildDecomposedTransformModel(leaf, raw.matrix, writer, &transform) ||
      !CompilePreparedOutput(&transform, clock, boundaries, options, shared, &record->transform)) {
    return false;
  }
  record->transformParts = transform.transformParts;
  const void* cornerEndpoint = nullptr;
  const auto* corner = SingleDynamicCorner(leaf, writer, &cornerEndpoint);
  if (DynamicShapeModifier(leaf, writer) && corner == nullptr && trim == nullptr) {
    return FailPrepared(shared, leaf.layerPath, source,
                        "prepared modifier requires a complete source geometry enclosure",
                        warnings);
  }
  if (corner != nullptr) {
    if (sourceAnimated || raw.shape == nullptr) {
      return FailPrepared(shared, leaf.layerPath, source,
                          "corner input needs its source angle/length enclosure", warnings);
    }
    CornerPolygon polygon;
    if (!ReadCornerPolygon(raw.shape->getPath(), &polygon)) {
      return FailPrepared(shared, leaf.layerPath, source,
                          "corner curve input needs a parameter-root enclosure", warnings);
    }
    PreparedOutputEvaluator geometry;
    geometry.cache = cache;
    geometry.reference = leaf;
    geometry.active = active;
    geometry.output = PreparedOutput::Geometry;
    geometry.metric = SVGErrorMetric::Position;
    geometry.pointLimit = shared->limits.maxGeometryPoints;
    geometry.cornerCanonical = true;
    std::vector<size_t> points;
    if (!BuildCornerModel(leaf, polygon, corner, cornerEndpoint, writer, &geometry.expression,
                          &geometry.verbs, &points)) {
      return false;
    }
    std::vector<size_t> captured;
    std::vector<size_t> outer;
    if (!BuildTransformModel(leaf, raw.matrix, writer, &geometry.expression, &captured, true,
                             false) ||
        !BuildTransformModel(leaf, tgfx::Matrix::I(), writer, &geometry.expression, &outer, false,
                             true)) {
      return false;
    }
    geometry.documentScale =
        documentScale * AffineNormOver(geometry.expression, outer, active.start, active.end);
    points = ApplyAffineModel(&geometry.expression, captured, points);
    geometry.expression.Outputs(points);
    if (!CompilePreparedOutput(&geometry, clock, boundaries, options, shared, &record->geometry)) {
      return false;
    }
    record->geometryVerbs = geometry.verbs;
    return true;
  }
  bool staticOutlineModifier = false;
  for (const auto& dependency : leaf.op.dependencies) {
    staticOutlineModifier = staticOutlineModifier ||
                            dependency.kind == tgfx::VectorGeometryDependency::Kind::TrimPath ||
                            dependency.kind == tgfx::VectorGeometryDependency::Kind::RoundCorner;
  }
  if (staticOutlineModifier && corner == nullptr && trim == nullptr) {
    return FailPrepared(
        shared, leaf.layerPath, source,
        "an animated source outline under a static modifier needs per-frame geometry", warnings);
  }
  if (trim != nullptr) {
    if (!trimSupported) {
      return FailPrepared(shared, leaf.layerPath, source,
                          "trim input requires a static Rectangle/Path/Polystar/Ellipse source",
                          warnings);
    }
    PreparedOutputEvaluator geometry;
    geometry.cache = cache;
    geometry.reference = leaf;
    geometry.active = active;
    geometry.output = PreparedOutput::Geometry;
    geometry.metric = SVGErrorMetric::Position;
    geometry.documentScale = documentScale;
    geometry.pointLimit = shared->limits.maxGeometryPoints;
    geometry.sampledTrim = true;
    geometry.verbs = std::move(trimVerbs);
    if (!CompilePreparedOutput(&geometry, clock, boundaries, options, shared, &record->geometry)) {
      return false;
    }
    record->geometryVerbs = geometry.verbs;
    return true;
  }
  bool primitive =
      source != nullptr && !leaf.glyphLeaf &&
      (source->nodeType() == NodeType::Rectangle || source->nodeType() == NodeType::Ellipse);
  if (primitive && sourceAnimated && leaf.op.capturedInnerMatrix.isIdentity()) {
    SVGExpressionEvaluator primitiveExpression;
    std::vector<size_t> roots;
    if (!BuildPrimitiveModel(leaf, source, writer, &primitiveExpression, &roots)) {
      return false;
    }
    const char* names[] = {"x", "y", "width", "height", "rx", "ry"};
    const size_t indices[] = {0, 1, 2, 3, 4, 4};
    const char* ellipseNames[] = {"cx", "cy", "rx", "ry"};
    const size_t ellipseIndices[] = {5, 6, 7, 8};
    size_t count = source->nodeType() == NodeType::Rectangle ? 6 : 4;
    record->primitiveHost = source->nodeType() == NodeType::Rectangle
                                ? SVGPreparedPrimitiveHost::Rectangle
                                : SVGPreparedPrimitiveHost::Ellipse;
    for (size_t i = 0; i < count; ++i) {
      PreparedOutputEvaluator attribute;
      attribute.cache = cache;
      attribute.reference = leaf;
      attribute.active = active;
      attribute.output = PreparedOutput::Primitive;
      attribute.metric = SVGErrorMetric::Position;
      attribute.documentScale = documentScale;
      attribute.primitiveComponent =
          source->nodeType() == NodeType::Rectangle ? indices[i] : ellipseIndices[i];
      attribute.expression = primitiveExpression;
      attribute.expression.Outputs({roots[attribute.primitiveComponent]});
      SVGPreparedAttributeTrack track;
      track.attributeName = source->nodeType() == NodeType::Rectangle ? names[i] : ellipseNames[i];
      track.serializer = SerializeSVGPreparedNumbers;
      track.parser = ParseSVGPreparedNumbers;
      if (!CompilePreparedOutput(&attribute, clock, boundaries, options, shared, &track.track)) {
        return false;
      }
      record->attributes.push_back(std::move(track));
    }
  } else if (source != nullptr &&
             (source->nodeType() == NodeType::Path || source->nodeType() == NodeType::Polystar) &&
             sourceAnimated) {
    PreparedOutputEvaluator geometry;
    geometry.cache = cache;
    geometry.reference = leaf;
    geometry.active = active;
    geometry.output = PreparedOutput::Geometry;
    geometry.metric = SVGErrorMetric::Position;
    geometry.documentScale = documentScale;
    geometry.pointLimit = shared->limits.maxGeometryPoints;
    std::vector<size_t> points;
    if (source->nodeType() == NodeType::Path) {
      if (!BuildPointPathModel(leaf, static_cast<const Path*>(source), writer, &geometry.expression,
                               &geometry.verbs, &points)) {
        return false;
      }
    } else {
      geometry.canonicalCubics = true;
      if (!BuildPolystarModel(leaf, static_cast<const Polystar*>(source), writer,
                              &geometry.expression, &geometry.verbs, &points,
                              shared->remaining(SVGBudgetKind::GeometryPoints))) {
        return false;
      }
    }
    std::vector<size_t> captured;
    if (!BuildTransformModel(leaf, raw.matrix, writer, &geometry.expression, &captured, true,
                             false)) {
      return false;
    }
    points = ApplyAffineModel(&geometry.expression, captured, points);
    geometry.expression.Outputs(points);
    if (!CompilePreparedOutput(&geometry, clock, boundaries, options, shared, &record->geometry)) {
      return false;
    }
    record->geometryVerbs = geometry.verbs;
  } else if (sourceAnimated) {
    return FailPrepared(shared, leaf.layerPath, source,
                        "dynamic source requires its original geometry/layout enclosure", warnings);
  }
  return true;
}

}  // namespace

bool SerializeSVGPreparedNumbers(const std::vector<double>& values, std::string* result,
                                 void* context) {
  if (result == nullptr) {
    return false;
  }
  size_t first = 0;
  size_t count = 0;
  if (!NumericRange(values, static_cast<SVGPreparedAttributeContext*>(context), &first, &count)) {
    return false;
  }
  std::string output;
  for (size_t i = first; i < first + count; ++i) {
    if (i > first) {
      output += " ";
    }
    output += PreciseNumber(values[i]);
  }
  *result = std::move(output);
  return true;
}

bool ParseSVGPreparedNumbers(const std::string& value, std::vector<double>* result, void*) {
  if (result == nullptr) {
    return false;
  }
  std::vector<double> values;
  const char* cursor = value.c_str();
  while (*cursor != 0) {
    while (*cursor == ' ' || *cursor == ',') {
      ++cursor;
    }
    if (*cursor == 0) {
      break;
    }
    char* end = nullptr;
    auto number = std::strtod(cursor, &end);
    if (end == cursor || !std::isfinite(number)) {
      return false;
    }
    values.push_back(number);
    cursor = end;
  }
  *result = std::move(values);
  return true;
}

bool SerializeSVGPreparedPath(const std::vector<double>& values, std::string* result,
                              void* context) {
  auto* topology = static_cast<SVGPreparedAttributeContext*>(context);
  if (result == nullptr || topology == nullptr) {
    return false;
  }
  size_t first = 0;
  size_t count = 0;
  if (!NumericRange(values, topology, &first, &count)) {
    return false;
  }
  size_t cursor = first;
  std::string output;
  for (auto verb : topology->verbs) {
    auto points = PointsForVerb(verb);
    if (points > (first + count - cursor) / 2) {
      return false;
    }
    if (!output.empty()) {
      output += " ";
    }
    switch (verb) {
      case PathVerb::Move:
        output += "M";
        break;
      case PathVerb::Line:
        output += "L";
        break;
      case PathVerb::Quad:
        output += "Q";
        break;
      case PathVerb::Cubic:
        output += "C";
        break;
      case PathVerb::Close:
        output += "Z";
        break;
    }
    for (size_t i = 0; i < points; ++i) {
      if (i > 0) {
        output += " ";
      }
      output += PreciseNumber(values[cursor++]);
      output += " ";
      output += PreciseNumber(values[cursor++]);
    }
  }
  if (cursor != first + count) {
    return false;
  }
  *result = std::move(output);
  return true;
}

bool ParseSVGPreparedPath(const std::string& value, std::vector<double>* result, void* context) {
  auto* topology = static_cast<SVGPreparedAttributeContext*>(context);
  if (topology == nullptr || result == nullptr) {
    return false;
  }
  auto path = PathDataFromSVGString(value);
  if (path.verbs() != topology->verbs) {
    return false;
  }
  std::vector<double> values;
  for (const auto& point : path.points()) {
    if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
      return false;
    }
    values.push_back(point.x);
    values.push_back(point.y);
  }
  *result = std::move(values);
  return true;
}

bool SerializeSVGPreparedColor(const std::vector<double>& values, std::string* result,
                               void* context) {
  if (result == nullptr) {
    return false;
  }
  size_t first = 0;
  size_t count = 0;
  if (!NumericRange(values, static_cast<SVGPreparedAttributeContext*>(context), &first, &count) ||
      count < 3 || values[first] < 0 || values[first] > 1 || values[first + 1] < 0 ||
      values[first + 1] > 1 || values[first + 2] < 0 || values[first + 2] > 1) {
    return false;
  }
  *result = "rgb(" + PreciseNumber(values[first] * 100) + "%," +
            PreciseNumber(values[first + 1] * 100) + "%," + PreciseNumber(values[first + 2] * 100) +
            "%)";
  return true;
}

bool ParseSVGPreparedColor(const std::string& value, std::vector<double>* result, void*) {
  if (result == nullptr || value.rfind("rgb(", 0) != 0 || value.size() < 6 || value.back() != ')') {
    return false;
  }
  std::vector<double> values;
  const char* cursor = value.c_str() + 4;
  for (size_t i = 0; i < 3; ++i) {
    char* end = nullptr;
    auto number = std::strtod(cursor, &end);
    if (end == cursor || *end != '%' || !std::isfinite(number) || number < 0 || number > 100) {
      return false;
    }
    values.push_back(number / 100);
    cursor = end + 1;
    if (i < 2) {
      if (*cursor != ',') {
        return false;
      }
      ++cursor;
    }
  }
  if (*cursor != ')' || cursor[1] != 0) {
    return false;
  }
  *result = std::move(values);
  return true;
}

namespace {

bool IncludeCompiledBounds(const SVGPreparedCompiledRecord& record, tgfx::Rect* result) {
  auto bounds = record.prototype.shape != nullptr ? record.prototype.shape->getPath().getBounds()
                                                  : record.prototype.textBlob->getBounds();
  if (!record.geometry.segments.empty()) {
    bool initialized = false;
    for (const auto& segment : record.geometry.segments) {
      for (const auto* values : {&segment.startValue, &segment.endValue}) {
        if (values->size() % 2 != 0) {
          return false;
        }
        for (size_t i = 0; i < values->size(); i += 2) {
          auto x = static_cast<float>((*values)[i]);
          auto y = static_cast<float>((*values)[i + 1]);
          if (!std::isfinite(x) || !std::isfinite(y)) {
            return false;
          }
          if (!initialized) {
            bounds = tgfx::Rect::MakeLTRB(x, y, x, y);
            initialized = true;
          } else {
            bounds.left = std::min(bounds.left, x);
            bounds.top = std::min(bounds.top, y);
            bounds.right = std::max(bounds.right, x);
            bounds.bottom = std::max(bounds.bottom, y);
          }
        }
      }
    }
    double error = 0;
    for (const auto& certificate : record.geometry.certificates) {
      error = std::max(error, certificate.approximationError + certificate.quantizationError);
    }
    bounds.outset(static_cast<float>(error), static_cast<float>(error));
  }
  double stroke =
      record.prototype.paints.empty() ? 0 : record.prototype.paints.front().stroke.width;
  for (const auto& segment : record.strokeWidth.segments) {
    if (!segment.startValue.empty() && !segment.endValue.empty()) {
      stroke = std::max({stroke, segment.startValue.front(), segment.endValue.front()});
    }
  }
  if (record.prototype.paints.front().style == tgfx::PaintStyle::Stroke) {
    double miter = record.prototype.paints.front().stroke.miterLimit;
    bounds.outset(static_cast<float>(std::max(0.0, stroke) * std::max(1.0, miter)),
                  static_cast<float>(std::max(0.0, stroke) * std::max(1.0, miter)));
  }
  if (record.transform.segments.empty()) {
    record.prototype.matrix.mapRect(&bounds);
    result->join(bounds);
    return true;
  }
  auto radius = std::max({1.0, std::fabs(static_cast<double>(bounds.left)),
                          std::fabs(static_cast<double>(bounds.top)),
                          std::fabs(static_cast<double>(bounds.right)),
                          std::fabs(static_cast<double>(bounds.bottom))});
  for (const auto& segment : record.transform.segments) {
    if (segment.startValue.size() != 6 || segment.endValue.size() != 6) {
      return false;
    }
    double sx = std::max(std::fabs(segment.startValue[3]), std::fabs(segment.endValue[3]));
    double sy = std::max(std::fabs(segment.startValue[4]), std::fabs(segment.endValue[4]));
    double low = std::min(segment.startValue[5], segment.endValue[5]) * 0.017453292519943295769;
    double high = std::max(segment.startValue[5], segment.endValue[5]) * 0.017453292519943295769;
    constexpr double Pi = 3.14159265358979323846;
    if (std::ceil((low - Pi / 2) / Pi) <= std::floor((high - Pi / 2) / Pi)) {
      return false;
    }
    auto shear = std::max(std::fabs(std::tan(low)), std::fabs(std::tan(high)));
    auto extent = radius * 1.41421356237309504880 * std::max(sx * (1 + shear), sy);
    auto left = std::min(segment.startValue[0], segment.endValue[0]) - extent;
    auto top = std::min(segment.startValue[1], segment.endValue[1]) - extent;
    auto right = std::max(segment.startValue[0], segment.endValue[0]) + extent;
    auto bottom = std::max(segment.startValue[1], segment.endValue[1]) + extent;
    if (!std::isfinite(left) || !std::isfinite(top) || !std::isfinite(right) ||
        !std::isfinite(bottom)) {
      return false;
    }
    result->join(tgfx::Rect::MakeLTRB(static_cast<float>(left), static_cast<float>(top),
                                      static_cast<float>(right), static_cast<float>(bottom)));
  }
  return true;
}

bool BuildRecordRange(const PreparedLeafSource& prototype, double start, double end, bool last,
                      const std::shared_ptr<PreparedFrameCache>& cache, const SVGTrackClock& clock,
                      const std::vector<double>& boundaries, const SVGExportOptions& options,
                      const std::shared_ptr<SVGExportBudget>& shared, SVGAnimationWriter* writer,
                      SVGPreparedTrackPlan* result, std::vector<std::string>* warnings,
                      size_t depth) {
  const auto* layer = prototype.frame->LookupLayer(prototype.layerPath);
  const Node* source = layer == nullptr ? nullptr : layer->source;
  if (depth > shared->limits.maxSubdivisionDepth) {
    return FailPrepared(shared, prototype.layerPath, source,
                        "trim topology partition exceeds the subdivision budget", warnings);
  }
  if (!shared->consume(SVGBudgetKind::GeneratedElements, 1, prototype.layerPath, source) ||
      !shared->consume(SVGBudgetKind::Samples, boundaries.size(), prototype.layerPath, source)) {
    return false;
  }
  double splitFrame = std::numeric_limits<double>::infinity();
  bool skipRecord = false;
  PreparedActiveRange active = {start, end, last};
  SVGPreparedCompiledRecord record;
  if (!BuildBasicRecord(prototype, active, cache, clock, boundaries, options, shared, writer,
                        &record, &splitFrame, &skipRecord, warnings)) {
    if (!std::isfinite(splitFrame) || splitFrame <= start || splitFrame >= end) {
      return false;
    }
    std::vector<double> partitioned = boundaries;
    partitioned.push_back(splitFrame);
    std::sort(partitioned.begin(), partitioned.end());
    partitioned.erase(std::unique(partitioned.begin(), partitioned.end()), partitioned.end());
    const auto* right = cache->find(static_cast<int64_t>(splitFrame), prototype.key);
    // The right partition may legitimately begin empty after the trim range closes; the old
    // prototype still carries the stable key and paint, and its scan will skip that span.
    if (right == nullptr) {
      return BuildRecordRange(prototype, start, splitFrame, false, cache, clock, partitioned,
                              options, shared, writer, result, warnings, depth + 1) &&
             BuildRecordRange(prototype, splitFrame, end, last, cache, clock, partitioned, options,
                              shared, writer, result, warnings, depth + 1);
    }
    return BuildRecordRange(prototype, start, splitFrame, false, cache, clock, partitioned, options,
                            shared, writer, result, warnings, depth + 1) &&
           BuildRecordRange(*right, splitFrame, end, last, cache, clock, partitioned, options,
                            shared, writer, result, warnings, depth + 1);
  }
  if (skipRecord) {
    return true;
  }
  if (!IncludeCompiledBounds(record, &result->fullTimeBounds)) {
    return false;
  }
  result->records.push_back(std::move(record));
  return true;
}

}  // namespace

bool CompileSVGPreparedTracks(SVGExportSession* session, const std::string& layerPath,
                              const SVGExportOptions& options,
                              std::shared_ptr<SVGExportBudget> budget, SVGPreparedTrackPlan* result,
                              std::vector<std::string>* warnings) {
  if (session == nullptr || result == nullptr || layerPath.empty()) {
    return false;
  }
  if (budget == nullptr) {
    budget = session->sharedBudget();
  }
  if (budget == nullptr || budget->failed()) {
    return false;
  }
  *result = {};
  result->layerPath = layerPath;
  auto cache = std::make_shared<PreparedFrameCache>();
  cache->session = session;
  cache->layerPath = layerPath;
  const auto* initialLeaves = cache->at(0);
  if (initialLeaves == nullptr) {
    return FailPrepared(budget, layerPath, nullptr, "actual initial source prepare failed",
                        warnings);
  }
  result->initialFrame = cache->frames.at(0);
  const auto* layer = result->initialFrame->LookupLayer(layerPath);
  if (layer == nullptr) {
    return FailPrepared(budget, layerPath, nullptr, "actual source layer slot is missing",
                        warnings);
  }
  SVGTrackBudget trackBudget;
  InitPreparedBudget(budget, options, &trackBudget);
  trackBudget.instancePath = layerPath;
  SVGTrackClock clock;
  std::vector<double> boundaries;
  bool animated = false;
  const auto* plan = session->animationPlan();
  if (plan == nullptr || !ClockForLayer(plan, *result->initialFrame, *layer, &trackBudget, &clock,
                                        &boundaries, &animated)) {
    return FailPrepared(budget, layerPath, layer->source,
                        "source dependency clock could not be compiled", warnings);
  }
  if (!animated) {
    for (const auto& leaf : *initialLeaves) {
      SVGPreparedCompiledRecord record;
      record.key = leaf.key;
      record.sourceGlyphOrdinal = leaf.sourceGlyphOrdinal;
      record.prototype = leaf.op;
      record.prototypeFrame = leaf.frame;
      if (!IncludeCompiledBounds(record, &result->fullTimeBounds)) {
        return false;
      }
      result->records.push_back(std::move(record));
    }
    result->validEmpty = result->records.empty();
    return true;
  }
  SVGAnimationWriter writer(plan, warnings);
  writer.setFrameOracle(session);
  writer.BeginInstance(layer->instancePath);
  writer.SetLayerContext(layer);
  writer.ConfigureBudget(budget, options.animation.maxPositionError,
                         options.animation.maxAlphaError);
  for (size_t i = 0; i + 1 < boundaries.size(); ++i) {
    auto start = boundaries[i];
    auto end = boundaries[i + 1];
    std::vector<int64_t> candidates = {static_cast<int64_t>(start)};
    if (end - start > 1) {
      candidates.push_back(static_cast<int64_t>(start + 1));
      candidates.push_back(static_cast<int64_t>(std::floor(start + (end - start) / 2)));
    }
    std::vector<PreparedLeafSource> prototypes;
    std::vector<std::string> identities;
    std::vector<std::string> representations;
    std::vector<bool> trimLeaves;
    for (auto time : candidates) {
      const auto* leaves = cache->at(time);
      if (leaves == nullptr) {
        return false;
      }
      for (const auto& leaf : *leaves) {
        auto identity = PrototypeShapeIdentity(leaf, budget->limits.maxGeometryPoints,
                                               options.animation.maxPositionError / 4);
        if (identity.empty()) {
          return false;
        }
        auto representation = PrototypeShapeIdentity(leaf, budget->limits.maxGeometryPoints,
                                                     options.animation.maxPositionError / 4, false);
        bool trimLeaf = IsTrimGeometryLeaf(leaf, &writer);
        bool found = false;
        for (size_t index = 0; index < prototypes.size(); ++index) {
          if (prototypes[index].key == leaf.key) {
            if (identities[index] != identity &&
                (!trimLeaves[index] || !trimLeaf || representations[index] != representation)) {
              return FailPrepared(budget, layerPath, layer->source,
                                  "source representation branch requires its exact event partition",
                                  warnings);
            }
            found = true;
            break;
          }
        }
        if (!found) {
          prototypes.push_back(leaf);
          identities.push_back(std::move(identity));
          representations.push_back(std::move(representation));
          trimLeaves.push_back(trimLeaf);
        }
      }
    }
    bool last = i + 2 == boundaries.size() && clock.loop == LoopMode::Once;
    for (const auto& prototype : prototypes) {
      if (!BuildRecordRange(prototype, start, end, last, cache, clock, boundaries, options, budget,
                            &writer, result, warnings, 0)) {
        return false;
      }
    }
  }
  result->validEmpty = result->records.empty();
  return !budget->failed() && !writer.failed();
}

}  // namespace pagx
