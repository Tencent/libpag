/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2026 Tencent. All rights reserved.
//
//  Licensed under the Apache License, Version 2.0 (the "License");
//  you may not use this file except in compliance with the License.
//  You may obtain a copy of the License at http://www.apache.org/licenses/LICENSE-2.0
//
//  Unless required by applicable law or agreed to in writing, software distributed under the
//  License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. See the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include <cstdlib>
#include "pagx/DocumentAccess.h"
#include "pagx/html/importer/HTMLBackgroundLayout.h"
#include "pagx/html/importer/HTMLParserContext.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/utils/StringParser.h"
#include "pagx/xml/XMLDOM.h"

namespace pagx {
using namespace html;

static float SVGDimension(const DOMNode& root,
                          const std::unordered_map<std::string, std::string>& style,
                          HTMLValueParser& parser, const char* name) {
  auto it = style.find(name);
  auto* value = it == style.end() ? root.findAttribute(name) : &it->second;
  if (!value || value->empty() || value->find('%') != std::string::npos) return NAN;
  // SVG presentation dimensions also allow unitless user units.
  float number = 0;
  if (ParseScalarFloat(*value, number) && number >= 0) return number;
  HTMLLengthPercentage length;
  if (!ParseHTMLLengthPercentage(*value, parser, length) || length.pixels < 0) return NAN;
  return length.pixels;
}

static void ReadNaturalDimension(const DOMNode& element, const char* name, float& value) {
  const auto* attr = element.findAttribute(name);
  float number = 0;
  if (attr && ParseScalarFloat(*attr, number) && number > 0) value = number;
}

// Embedded SVG is written verbatim inside a Layer. Parse in that context so a document-only
// declaration, a second root or malformed markup cannot invalidate the entire PAGX file.
static std::shared_ptr<DOMNode> EmbeddedSVGRoot(const std::string& content) {
  auto fragment = "<Layer>" + content + "</Layer>";
  auto dom = XMLDOM::Make(reinterpret_cast<const uint8_t*>(fragment.data()), fragment.size());
  auto root = dom ? dom->getRootNode()->firstChild : nullptr;
  if (!root || root->type != DOMNodeType::Element || root->name != "svg" || root->nextSibling) {
    return nullptr;
  }
  return root;
}

HTMLParserContext::ImageMetadata HTMLParserContext::readImageMetadata(
    const std::shared_ptr<DOMNode>& element, Image* image, const std::string& svgSource,
    const std::string& svgContent) {
  if (!image && svgSource.empty() && svgContent.empty()) return {};
  std::string key = image ? "raster:" + image->id
                          : (svgContent.empty() ? "file:" + svgSource : "data:" + svgContent);
  auto found = _imageMetadata.find(key);
  ImageMetadata metadata;
  auto& intrinsic = metadata.size;
  if (found != _imageMetadata.end()) metadata = found->second;
  else {
    if (image) {
      auto size = decodeImageNativeSize(image);
      if (size.first > 0 && size.second > 0) {
        intrinsic.width = static_cast<float>(size.first);
        intrinsic.height = static_cast<float>(size.second);
        intrinsic.ratio = intrinsic.width / intrinsic.height;
      }
    } else {
      std::shared_ptr<DOMNode> root;
      if (svgContent.empty()) {
        auto dom = XMLDOM::MakeFromFile(svgSource);
        if (dom) root = dom->getRootNode();
      } else {
        root = EmbeddedSVGRoot(svgContent);
        if (!root) {
          metadata.invalidInlineSVG = true;
          warn("html: invalid inline SVG image omitted");
        }
      }
      if (root && root->name == "svg") {
        std::unordered_map<std::string, std::string> style;
        if (auto* attr = root->findAttribute("style")) ParseStyleString(*attr, style);
        intrinsic.width = SVGDimension(*root, style, *_valueParser, "width");
        intrinsic.height = SVGDimension(*root, style, *_valueParser, "height");
        if (intrinsic.width > 0 && intrinsic.height > 0)
          intrinsic.ratio = intrinsic.width / intrinsic.height;
        else if (auto* attr = root->findAttribute("viewBox")) {
          auto viewBox = ParseFloatList(*attr);
          if (viewBox.size() == 4 && viewBox[2] > 0 && viewBox[3] > 0)
            intrinsic.ratio = viewBox[2] / viewBox[3];
        }
      }
    }
    _imageMetadata.emplace(std::move(key), metadata);
  }
  if (!element) return metadata;
  // Browser-supplied natural sizes are per instance (density, orientation, and the browser's
  // fallback viewport for dimensionless SVG). They must never replace the cached resource
  // dimensions: a bare SVG viewBox supplies an aspect ratio, not a natural width/height.
  ReadNaturalDimension(*element, "data-pagx-image-width", intrinsic.width);
  ReadNaturalDimension(*element, "data-pagx-image-height", intrinsic.height);
  if (intrinsic.width > 0 && intrinsic.height > 0)
    intrinsic.ratio = intrinsic.width / intrinsic.height;
  return metadata;
}

ImagePattern* HTMLParserContext::makeObjectPattern(Image* image, ScaleMode scaleMode) {
  auto* pattern = _document->makeNode<ImagePattern>();
  pattern->image = image;
  pattern->scaleMode = scaleMode;
  // Geometry bounds the painted object (including the explicit intersection for None).
  // Clamp to avoid blending transparent texels into an upscaled edge. LetterBox needs
  // transparent space where the image does not cover the geometry.
  if (scaleMode != ScaleMode::LetterBox) {
    pattern->tileModeX = pattern->tileModeY = TileMode::Clamp;
  }
  return pattern;
}

void HTMLParserContext::emitImageContent(Layer* layer, const HTMLBoxAttributes& box,
                                         const HTMLImageIntrinsicSize& intrinsic, Image* image,
                                         const std::string& svgSource,
                                         const std::string& svgContent) {
  auto content = BackgroundBoxRect(box, "content-box");
  Rect object;
  if (!ResolveHTMLObjectRect(intrinsic, box.objectFit, box.objectPosition,
                             {content.x, content.y, content.width, content.height}, object)) {
    warn("html: could not resolve replaced image geometry");
    return;
  }
  if (object.width <= 0 || object.height <= 0 || content.width <= 0 || content.height <= 0) return;
  const bool rounded = box.corners.rounded();
  if (image && !rounded) {
    auto nativeSize = decodeImageNativeSize(image);
    if (nativeSize.first > 0 && nativeSize.second > 0) {
      // The visible geometry is the intersection of the content and object boxes. A pattern
      // matrix carries object-fit/position, eliminating both a clipping Layer and an offset
      // image Layer. Keep a painter scope so the image Fill cannot recolor the CSS background.
      float left = std::max(content.x, object.x);
      float top = std::max(content.y, object.y);
      float right = std::min(content.x + content.width, object.x + object.width);
      float bottom = std::min(content.y + content.height, object.y + object.height);
      if (right <= left || bottom <= top) return;
      auto* group = _document->makeNode<Group>();
      auto* rect = _document->makeNode<Rectangle>();
      rect->width = right - left;
      rect->height = bottom - top;
      rect->position = {left + rect->width / 2, top + rect->height / 2};
      auto* pattern = makeObjectPattern(image, ScaleMode::None);
      pattern->matrix =
          Matrix::Translate(object.x, object.y) *
          Matrix::Scale(object.width / nativeSize.first, object.height / nativeSize.second);
      auto* fill = _document->makeNode<Fill>();
      fill->color = pattern;
      if (!layer->children.empty()) fill->placement = LayerPlacement::Foreground;
      group->elements = {rect, fill};
      layer->contents.push_back(group);
      return;
    }
  }
  auto* clip = box.borderRadiusSet ? _layerBuilder->makeBackgroundClip(box, content)
                                   : _document->makeNode<Layer>();
  clip->left = content.x;
  clip->top = content.y;
  clip->width = content.width;
  clip->height = content.height;
  clip->includeInLayout = false;
  clip->clipToBounds = true;
  layer->children.push_back(clip);
  if (clip->mask) {
    clip->mask->left = clip->mask->top = 0;
  }
  auto* objectLayer = _document->makeNode<Layer>();
  objectLayer->left = object.x - content.x;
  objectLayer->top = object.y - content.y;
  objectLayer->width = object.width;
  objectLayer->height = object.height;
  objectLayer->includeInLayout = false;
  clip->children.push_back(objectLayer);
  if (image) {
    auto* rect = _document->makeNode<Rectangle>();
    rect->percentWidth = rect->percentHeight = 100;
    objectLayer->contents.push_back(rect);
    auto* fill = _document->makeNode<Fill>();
    fill->color = makeObjectPattern(image, ScaleMode::Stretch);
    objectLayer->contents.push_back(fill);
  } else {
    // This is an SVG viewport, not a transform of already-imported vector coordinates.
    objectLayer->importDirective.format = "svg";
    objectLayer->importDirective.useSVGViewport = true;
    objectLayer->importDirective.source = svgSource;
    objectLayer->importDirective.content = svgContent;
  }
}

static void CollectImageParents(Layer* parent, std::unordered_map<Layer*, Layer*>& parents) {
  for (auto* child : parent->children) {
    parents[child] = parent;
    CollectImageParents(child, parents);
  }
}

void HTMLParserContext::finishImageLayouts() {
  std::unordered_map<Layer*, Rect> measurements;
  auto backgrounds = _layerBuilder->takePendingBackgrounds();
  for (auto& pending : backgrounds) measurements.try_emplace(pending.layer);
  std::unordered_map<Layer*, Layer*> parents;
  for (const auto& pending : _pendingImageLayouts) {
    if (pending.layer->flex > 0 && parents.empty()) {
      for (auto* root : _document->layers) CollectImageParents(root, parents);
    }
    auto found = parents.find(pending.layer);
    if (pending.layer->flex > 0 && found != parents.end()) {
      // Flex allocates the main axis only if that dimension isn't fixed.
      if (found->second->layout == LayoutMode::Horizontal) pending.layer->width = NAN;
      if (found->second->layout == LayoutMode::Vertical) pending.layer->height = NAN;
    }
    if (HTMLLayerBuilder::needsLayoutSize(pending.layer, pending.box)) {
      measurements.try_emplace(pending.layer);
    }
  }
  detail::DocumentAccess::MeasureLayers(*_document, measurements);
  for (auto& pending : backgrounds) {
    const auto& bounds = measurements.at(pending.layer);
    _styleCascade->resolveUsedBoxSize(pending.box, bounds.width, bounds.height);
    _layerBuilder->finishBackground(pending);
    applyRoundedOverflowClip(pending.layer, pending.box);
  }
  for (auto& pending : _pendingImageLayouts) {
    auto it = measurements.find(pending.layer);
    auto bounds = it == measurements.end()
                      ? Rect::MakeXYWH(0, 0, pending.box.widthPx, pending.box.heightPx)
                      : it->second;
    auto box = pending.box;
    _styleCascade->resolveUsedBoxSize(box, bounds.width, bounds.height);
    // Keep the parent's layout slot separate from the fixed captured content and decorations.
    auto* paint = _document->makeNode<Layer>();
    paint->width = bounds.width;
    paint->height = bounds.height;
    paint->includeInLayout = false;
    box.flexGrowSet = false;
    _layerBuilder->applyBackgroundVisuals(paint, box);
    emitImageContent(paint, box, pending.intrinsic, pending.image, pending.svgSource,
                     pending.svgContent);
    pending.layer->children.push_back(_layerBuilder->maybeSplitBoxShadowFromClip(paint));
    _layerBuilder->applyBoxTransform(pending.layer, box, pending.element->name);
    applyMaskOrClip(pending.layer, box);
  }
  _pendingImageLayouts.clear();
}
}  // namespace pagx
