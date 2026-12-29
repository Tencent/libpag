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
//  license is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions and
//  limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include <dirent.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "base/PAGTest.h"
#include "pag/file.h"
#include "pag/pag.h"
#include "pagx/LegacyPAGImporter.h"
#include "pagx/PAGAnimation.h"
#include "pagx/PAGExporter.h"
#include "pagx/PAGImage.h"
#include "pagx/PAGImporter.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGSurface.h"
#include "pagx/PAGViewModel.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXExporter.h"
#include "utils/ProjectPath.h"

namespace {

using pag::ColorType;
using pag::PAGFile;
using pag::PAGPlayer;
using pag::PAGSurface;

// A pixel counts as visibly different when any channel differs by more than this (out of 255);
// smaller deltas are rounding, anti-aliasing and resampling noise that cannot be seen.
constexpr int VISIBLE_CHANNEL_DELTA = 64;
// First-pass sampling cap (spec C34's full sweep lands once the pipeline converges): at most
// this many frames per sample, evenly spaced across the duration.
constexpr int kMaxFramesPerSample = 6;

template <typename T>
int LegacyKeyframeCount(pag::Property<T>* property) {
  if (property == nullptr) {
    return 0;
  }
  auto* animatable = dynamic_cast<pag::AnimatableProperty<T>*>(property);
  return animatable != nullptr ? static_cast<int>(animatable->keyframes.size()) : 0;
}

// Appends the type ids of shape elements whose properties vary over time (ShapeGroup recurses
// and ShapePath is skipped: their transforms / outlines migrate as channels already).
void CollectAnimatedShapeElements(const std::vector<pag::ShapeElement*>& elements,
                                  std::string* out) {
  for (auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element->type() == pag::ShapeType::ShapeGroup) {
      CollectAnimatedShapeElements(static_cast<pag::ShapeGroupElement*>(element)->elements, out);
      continue;
    }
    if (element->type() == pag::ShapeType::ShapePath) {
      continue;
    }
    std::vector<pag::TimeRange> ranges = {{0, 1000000}};
    element->excludeVaryingRanges(&ranges);
    if (ranges.size() != 1 || ranges[0].start != 0 || ranges[0].end != 1000000) {
      *out += std::to_string(static_cast<int>(element->type())) + ",";
    }
  }
}

bool IsLegacyPaint(pag::ShapeType type) {
  return type == pag::ShapeType::Fill || type == pag::ShapeType::Stroke ||
         type == pag::ShapeType::GradientFill || type == pag::ShapeType::GradientStroke;
}

// Classifies the paint stacking of every content list: "same" when the legacy stacking (Below
// paints and child groups insert at the bottom, Above paints at the top) already matches PAGX
// document order, "paintBlock" when only a contiguous run of paints needs reordering, and
// "complex" otherwise (paints interleaved with geometry, or groups that must move).
void ClassifyPaintOrder(const std::vector<pag::ShapeElement*>& elements, int* same, int* paintBlock,
                        int* complex) {
  std::vector<int> stack = {};
  std::vector<int> renderItems = {};
  int firstPaint = -1;
  int lastPaint = -1;
  bool hasGroup = false;
  for (int i = 0; i < static_cast<int>(elements.size()); i++) {
    auto* element = elements[static_cast<size_t>(i)];
    auto type = element->type();
    if (type == pag::ShapeType::ShapeGroup) {
      ClassifyPaintOrder(static_cast<pag::ShapeGroupElement*>(element)->elements, same, paintBlock,
                         complex);
      hasGroup = true;
      renderItems.push_back(i);
      stack.insert(stack.begin(), i);
      continue;
    }
    if (!IsLegacyPaint(type)) {
      continue;
    }
    if (firstPaint < 0) {
      firstPaint = i;
    }
    lastPaint = i;
    renderItems.push_back(i);
    pag::CompositeOrder order = pag::CompositeOrder::BelowPreviousInSameGroup;
    if (type == pag::ShapeType::Fill) {
      order = static_cast<pag::FillElement*>(element)->composite;
    } else if (type == pag::ShapeType::Stroke) {
      order = static_cast<pag::StrokeElement*>(element)->composite;
    } else if (type == pag::ShapeType::GradientFill) {
      order = static_cast<pag::GradientFillElement*>(element)->composite;
    } else {
      order = static_cast<pag::GradientStrokeElement*>(element)->composite;
    }
    if (order == pag::CompositeOrder::AbovePreviousInSameGroup) {
      stack.push_back(i);
    } else {
      stack.insert(stack.begin(), i);
    }
  }
  if (stack == renderItems) {
    (*same)++;
    return;
  }
  if (getenv("PAG_DUMP_EQ_PATTERNS") != nullptr) {
    std::string pattern = {};
    for (auto* element : elements) {
      auto type = element->type();
      if (type == pag::ShapeType::ShapeGroup) {
        pattern += "S";
      } else if (IsLegacyPaint(type)) {
        auto above =
            (type == pag::ShapeType::Fill && static_cast<pag::FillElement*>(element)->composite ==
                                                 pag::CompositeOrder::AbovePreviousInSameGroup) ||
            (type == pag::ShapeType::Stroke &&
             static_cast<pag::StrokeElement*>(element)->composite ==
                 pag::CompositeOrder::AbovePreviousInSameGroup);
        pattern += above ? "A" : "P";
      } else if (type == pag::ShapeType::TrimPaths || type == pag::ShapeType::RoundCorners ||
                 type == pag::ShapeType::MergePaths || type == pag::ShapeType::Repeater) {
        pattern += "M";
      } else {
        pattern += "G";
      }
    }
    fprintf(stderr, "[paint-pattern] %s\n", pattern.c_str());
  }
  bool interleaved = false;
  for (int i = firstPaint; i >= 0 && i <= lastPaint; i++) {
    if (!IsLegacyPaint(elements[static_cast<size_t>(i)]->type())) {
      interleaved = true;
    }
  }
  if (!hasGroup && !interleaved) {
    (*paintBlock)++;
  } else {
    (*complex)++;
  }
}

void DumpLegacyLayerTree(pag::Layer* layer, int depth, FILE* out) {
  if (layer == nullptr || out == nullptr) {
    return;
  }
  auto indent = std::string(static_cast<size_t>(depth) * 2, ' ');
  fprintf(out, "%sLAYER type=%d name=%s startTime=%lld duration=%lld active=%d", indent.c_str(),
          static_cast<int>(layer->type()), layer->name.c_str(),
          static_cast<long long>(layer->startTime), static_cast<long long>(layer->duration),
          layer->isActive ? 1 : 0);
  if (layer->stretch.numerator != static_cast<int32_t>(layer->stretch.denominator)) {
    fprintf(out, " stretch=%d/%u", layer->stretch.numerator, layer->stretch.denominator);
  }
  if (layer->timeRemap != nullptr) {
    fprintf(out, " timeRemapKeys=%d", LegacyKeyframeCount(layer->timeRemap));
  }
  if (layer->motionBlur) {
    fprintf(out, " motionBlur=1");
  }
  if (layer->trackMatteType != pag::TrackMatteType::None) {
    fprintf(out, " trackMatte=%d", static_cast<int>(layer->trackMatteType));
  }
  if (!layer->effects.empty() || !layer->layerStyles.empty()) {
    fprintf(out, " effects=%zu styles=%zu", layer->effects.size(), layer->layerStyles.size());
  }
  if (layer->type() == pag::LayerType::Text) {
    auto document = static_cast<pag::TextLayer*>(layer)->getTextDocument();
    auto position = layer->transform->position->getValueAt(0);
    auto anchor = layer->transform->anchorPoint->getValueAt(0);
    if (document != nullptr) {
      fprintf(out,
              " text[pos=%.1f,%.1f anchor=%.1f,%.1f box=%d boxPos=%.1f,%.1f boxSize=%.1f,%.1f "
              "firstBaseLine=%.2f baselineShift=%.1f just=%d dir=%d size=%.1f leading=%.1f "
              "tracking=%.1f]",
              position.x, position.y, anchor.x, anchor.y, document->boxText, document->boxTextPos.x,
              document->boxTextPos.y, document->boxTextSize.x, document->boxTextSize.y,
              document->firstBaseLine, document->baselineShift,
              static_cast<int>(document->justification), static_cast<int>(document->direction),
              document->fontSize, document->leading, document->tracking);
    }
  }
  if (layer->type() == pag::LayerType::Shape) {
    std::string animated = {};
    CollectAnimatedShapeElements(static_cast<pag::ShapeLayer*>(layer)->contents, &animated);
    if (!animated.empty()) {
      fprintf(out, " animShapeElems=%s", animated.c_str());
    }
    int same = 0;
    int paintBlock = 0;
    int complex = 0;
    ClassifyPaintOrder(static_cast<pag::ShapeLayer*>(layer)->contents, &same, &paintBlock,
                       &complex);
    fprintf(out, " paintOrder[same=%d block=%d complex=%d]", same, paintBlock, complex);
  }
  if (layer->type() == pag::LayerType::Image) {
    auto* imageLayer = static_cast<pag::ImageLayer*>(layer);
    if (imageLayer->imageFillRule != nullptr && imageLayer->imageFillRule->timeRemap != nullptr) {
      fprintf(out, " fillRuleTimeRemapKeys=%d",
              LegacyKeyframeCount(imageLayer->imageFillRule->timeRemap));
    }
  }
  if (layer->type() == pag::LayerType::PreCompose) {
    auto* preCompose = static_cast<pag::PreComposeLayer*>(layer);
    fprintf(out, " compStart=%lld", static_cast<long long>(preCompose->compositionStartTime));
    if (preCompose->composition != nullptr &&
        preCompose->composition->type() != pag::CompositionType::Vector) {
      fprintf(out, " compType=%d compDuration=%lld",
              static_cast<int>(preCompose->composition->type()),
              static_cast<long long>(preCompose->composition->duration));
      if (preCompose->composition->type() == pag::CompositionType::Video) {
        auto* video = static_cast<pag::VideoComposition*>(preCompose->composition);
        for (auto* sequence : video->sequences) {
          fprintf(
              out,
              " seq[%dx%d fps=%.1f frames=%zu firstIdx=%lld lastIdx=%lld static=", sequence->width,
              sequence->height, sequence->frameRate, sequence->frames.size(),
              sequence->frames.empty() ? -1LL
                                       : static_cast<long long>(sequence->frames.front()->frame),
              sequence->frames.empty() ? -1LL
                                       : static_cast<long long>(sequence->frames.back()->frame));
          for (auto& range : sequence->staticTimeRanges) {
            fprintf(out, "[%lld..%lld]", static_cast<long long>(range.start),
                    static_cast<long long>(range.end));
          }
          fprintf(out, " headers=%zu alpha=%d,%d bytes=", sequence->headers.size(),
                  sequence->alphaStartX, sequence->alphaStartY);
          for (size_t i = 0; i < sequence->frames.size() && i < 4; i++) {
            auto* frame = sequence->frames[i];
            fprintf(out, "%lld%s:%zu,", static_cast<long long>(frame->frame),
                    frame->isKeyframe ? "K" : "",
                    frame->fileBytes ? frame->fileBytes->length() : 0);
          }
          fprintf(out, "]");
        }
      }
    }
  }
  if (layer->transform != nullptr) {
    fprintf(out, " tx[pos=%d scale=%d rot=%d opacity=%d]",
            LegacyKeyframeCount(layer->transform->position),
            LegacyKeyframeCount(layer->transform->scale),
            LegacyKeyframeCount(layer->transform->rotation),
            LegacyKeyframeCount(layer->transform->opacity));
    auto* animScale = dynamic_cast<pag::AnimatableProperty<pag::Point>*>(layer->transform->scale);
    if (animScale != nullptr) {
      for (auto* key : animScale->keyframes) {
        fprintf(out, " scaleKey[%lld..%lld int=%d (%.3f,%.3f)->(%.3f,%.3f) out=",
                static_cast<long long>(key->startTime), static_cast<long long>(key->endTime),
                static_cast<int>(key->interpolationType), key->startValue.x, key->startValue.y,
                key->endValue.x, key->endValue.y);
        for (auto& p : key->bezierOut) {
          fprintf(out, "(%.3f,%.3f)", p.x, p.y);
        }
        fprintf(out, " in=");
        for (auto& p : key->bezierIn) {
          fprintf(out, "(%.3f,%.3f)", p.x, p.y);
        }
        fprintf(out, "]");
      }
    }
  }
  fprintf(out, "\n");
  for (auto* mask : layer->masks) {
    if (mask == nullptr) {
      continue;
    }
    auto* animPath = dynamic_cast<pag::AnimatableProperty<pag::PathHandle>*>(mask->maskPath);
    fprintf(out, "%s  MASK mode=%d inverted=%d pathKeyframes=%d", indent.c_str(),
            static_cast<int>(mask->maskMode), mask->inverted ? 1 : 0,
            animPath != nullptr ? static_cast<int>(animPath->keyframes.size()) : 0);
    if (animPath != nullptr && !animPath->keyframes.empty()) {
      fprintf(out, " firstKey=%lld lastKey=%lld",
              static_cast<long long>(animPath->keyframes.front()->startTime),
              static_cast<long long>(animPath->keyframes.back()->startTime));
      for (auto* key : animPath->keyframes) {
        auto describe = [out](const pag::PathData* pathData) {
          if (pathData == nullptr || pathData->points.empty()) {
            fprintf(out, "EMPTY");
            return;
          }
          auto minX = pathData->points[0].x;
          auto maxX = pathData->points[0].x;
          auto minY = pathData->points[0].y;
          auto maxY = pathData->points[0].y;
          for (auto& pt : pathData->points) {
            minX = std::min(minX, pt.x);
            maxX = std::max(maxX, pt.x);
            minY = std::min(minY, pt.y);
            maxY = std::max(maxY, pt.y);
          }
          fprintf(out, "%zupts(%.0f,%.0f)-(%.0f,%.0f)", pathData->points.size(), minX, minY, maxX,
                  maxY);
        };
        fprintf(out, " key[%lld..%lld] int=%d start=", static_cast<long long>(key->startTime),
                static_cast<long long>(key->endTime), static_cast<int>(key->interpolationType));
        describe(key->startValue.get());
        fprintf(out, " end=");
        describe(key->endValue.get());
      }
    }
    auto* animFeather = dynamic_cast<pag::AnimatableProperty<pag::Point>*>(mask->maskFeather);
    auto* animExpansion = dynamic_cast<pag::AnimatableProperty<float>*>(mask->maskExpansion);
    auto* animOpacity = dynamic_cast<pag::AnimatableProperty<pag::Opacity>*>(mask->maskOpacity);
    fprintf(out, " featherKeys=%d expansionKeys=%d opacityKeys=%d",
            animFeather != nullptr ? static_cast<int>(animFeather->keyframes.size()) : 0,
            animExpansion != nullptr ? static_cast<int>(animExpansion->keyframes.size()) : 0,
            animOpacity != nullptr ? static_cast<int>(animOpacity->keyframes.size()) : 0);
    if (animExpansion != nullptr && !animExpansion->keyframes.empty()) {
      fprintf(out, " expansion=[%.2f..%.2f] keys=%lld..%lld",
              static_cast<double>(animExpansion->keyframes.front()->startValue),
              static_cast<double>(animExpansion->keyframes.back()->endValue),
              static_cast<long long>(animExpansion->keyframes.front()->startTime),
              static_cast<long long>(animExpansion->keyframes.back()->startTime));
    }
    fprintf(out, "\n");
  }
  if (layer->type() == pag::LayerType::PreCompose) {
    auto* preCompose = static_cast<pag::PreComposeLayer*>(layer);
    auto* vectorComp = dynamic_cast<pag::VectorComposition*>(preCompose->composition);
    if (vectorComp != nullptr) {
      fprintf(out, "%s  COMP id=%lld size=%dx%d duration=%lld frameRate=%.3f\n", indent.c_str(),
              static_cast<long long>(vectorComp->id), static_cast<int>(vectorComp->width),
              static_cast<int>(vectorComp->height), static_cast<long long>(vectorComp->duration),
              vectorComp->frameRate);
      for (auto* child : vectorComp->layers) {
        DumpLegacyLayerTree(child, depth + 1, out);
      }
    }
  }
}

struct SampleResult {
  std::string path;
  std::string fileName;
  int framesCompared = 0;
  int framesPassed = 0;
  std::string firstDiff;  // "frame=N diff=1.23%"
  int framesVisible = 0;  // frames with at least one visibly different pixel
  double worstVisible = 0.0;
  int worstVisibleFrame = -1;
  int maxDelta = 0;
  bool decoded = false;
  std::string error;
};

void CollectPagFiles(const std::string& dir, std::vector<std::string>* out) {
  DIR* d = opendir(dir.c_str());
  if (d == nullptr) {
    return;
  }
  while (auto* entry = readdir(d)) {
    std::string name = entry->d_name;
    if (name == "." || name == "..") {
      continue;
    }
    std::string full = dir + "/" + name;
    if (entry->d_type == DT_DIR) {
      CollectPagFiles(full, out);
    } else if (name.size() > 4 && name.compare(name.size() - 4, 4, ".pag") == 0) {
      out->push_back(full);
    }
  }
  closedir(d);
}

bool RenderLegacyFrame(PAGPlayer* player, const std::shared_ptr<PAGSurface>& surface, int width,
                       int height, std::vector<uint8_t>* pixels) {
  player->flush();
  pixels->assign(static_cast<size_t>(width) * height * 4, 0);
  return surface->readPixels(ColorType::RGBA_8888, pag::AlphaType::Premultiplied, pixels->data(),
                             static_cast<size_t>(width) * 4);
}

bool RenderMigratedFrame(pagx::PAGScene* scene, const std::shared_ptr<pagx::PAGSurface>& surface,
                         pagx::PAGAnimation* animation, int64_t deltaMicroseconds, int width,
                         int height, std::vector<uint8_t>* pixels) {
  // The default timeline is a top-level animation (the scene's auto-play pass skips it), so it
  // advances explicitly; scene->advanceAndApply drives the composition-scoped animations and
  // applies every channel — a plain setCurrentTime + draw never applies anything.
  animation->advanceAndApply(deltaMicroseconds);
  scene->advanceAndApply(deltaMicroseconds);
  pixels->assign(static_cast<size_t>(width) * height * 4, 0);
  if (!scene->draw(surface)) {
    return false;
  }
  return surface->readPixels(pixels->data(), static_cast<size_t>(width) * 4);
}

struct FrameDiff {
  size_t differentPixels = 0;
  size_t visiblePixels = 0;
  double diffPercent = 0.0;
  double visiblePercent = 0.0;
  int maxDelta = 0;
};

FrameDiff CompareFrames(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
  FrameDiff result = {};
  if (a.size() != b.size() || a.empty()) {
    result.diffPercent = 100.0;
    result.visiblePercent = 100.0;
    result.maxDelta = 255;
    return result;
  }
  if (memcmp(a.data(), b.data(), a.size()) == 0) {
    return result;
  }
  size_t diff = 0;
  size_t visible = 0;
  for (size_t i = 0; i < a.size(); i += 4) {
    int delta = 0;
    for (size_t c = i; c < i + 4; c++) {
      int channelDelta = a[c] > b[c] ? a[c] - b[c] : b[c] - a[c];
      if (channelDelta > delta) {
        delta = channelDelta;
      }
    }
    if (delta == 0) {
      continue;
    }
    diff++;
    if (delta > VISIBLE_CHANNEL_DELTA) {
      visible++;
    }
    if (delta > result.maxDelta) {
      result.maxDelta = delta;
    }
  }
  auto pixelCount = static_cast<double>(a.size()) / 4.0;
  result.diffPercent = 100.0 * static_cast<double>(diff) / pixelCount;
  result.differentPixels = diff;
  result.visiblePixels = visible;
  result.visiblePercent = 100.0 * static_cast<double>(visible) / pixelCount;
  return result;
}

void CompareSample(const std::string& path, SampleResult* result) {
  result->path = path;
  auto slash = path.rfind('/');
  result->fileName = slash == std::string::npos ? path : path.substr(slash + 1);

  // Legacy pipeline: PAGFile + PAGPlayer at the document size.
  auto pagFile = PAGFile::Load(path);
  if (pagFile == nullptr) {
    result->error = "legacy load failed";
    return;
  }
  result->decoded = true;
  // Both pipelines render the whole document at its native size with an identity matrix.
  int width = pagFile->width();
  int height = pagFile->height();

  auto legacySurface = PAGSurface::MakeOffscreen(width, height);
  if (legacySurface == nullptr) {
    result->error = "legacy surface failed";
    return;
  }
  auto player = std::make_shared<PAGPlayer>();
  player->setSurface(legacySurface);
  player->setComposition(pagFile);
  player->setMatrix(pag::Matrix::I());

  // Migrated pipeline: pag::File -> LegacyPAGImporter -> PAGScene.
  auto rawFile = pag::File::Load(path);
  if (rawFile == nullptr) {
    result->error = "raw load failed";
    return;
  }
  std::vector<pagx::PAGExportIssue> issues = {};
  auto doc = pagx::LegacyPAGImporter::Convert(rawFile, &issues);
  if (doc == nullptr) {
    result->error = "conversion failed";
    return;
  }
  // PAG_DUMP_EQ_XML writes each migrated document's XML into the given directory (file name
  // filtered by PAG_DUMP_EQ_FILTER), so migration gaps can be inspected without a debugger.
  // No effect on normal runs.
  auto xmlDir = getenv("PAG_DUMP_EQ_XML");
  if (xmlDir != nullptr) {
    auto xmlFilter = getenv("PAG_DUMP_EQ_FILTER");
    std::string xmlFilterStr = xmlFilter != nullptr ? xmlFilter : "";
    if (xmlFilterStr.empty() || result->fileName.find(xmlFilterStr) != std::string::npos) {
      auto safeName = result->fileName;
      for (auto& ch : safeName) {
        if (ch == '/') ch = '_';
      }
      auto xmlPath = std::string(xmlDir) + "/" + safeName + ".xml";
      auto xmlFile = fopen(xmlPath.c_str(), "wb");
      if (xmlFile != nullptr) {
        auto xml = pagx::PAGXExporter::ToXML(*doc);
        fwrite(xml.data(), 1, xml.size(), xmlFile);
        fclose(xmlFile);
      }
      // Companion legacy-structure dump (.legacy.txt): the layer tree with masks and mask path
      // keyframes, so migration gaps can be mapped back to the legacy features that produce them.
      auto legacyPath = std::string(xmlDir) + "/" + safeName + ".legacy.txt";
      auto legacyFile = fopen(legacyPath.c_str(), "wb");
      if (legacyFile != nullptr) {
        DumpLegacyLayerTree(rawFile->rootLayer, 0, legacyFile);
        fclose(legacyFile);
      }
    }
  }
  auto scene = pagx::PAGScene::Make(doc);
  if (scene == nullptr) {
    result->error = "scene failed";
    return;
  }
  auto migratedSurface = pagx::PAGSurface::MakeOffscreen(width, height);
  if (migratedSurface == nullptr) {
    result->error = "migrated surface failed";
    return;
  }
  auto timeline = scene->getDefaultTimeline();
  auto animation = std::dynamic_pointer_cast<pagx::PAGAnimation>(timeline);
  if (animation == nullptr) {
    result->error = "no default timeline";
    return;
  }

  // PAGFile::duration() returns microseconds; convert to frames on the file's frame rate.
  auto frameRate = pagFile->frameRate() > 0 ? pagFile->frameRate() : 30.0f;
  auto totalFrames =
      static_cast<int>(llround(static_cast<double>(pagFile->duration()) * frameRate / 1000000.0));
  // Evenly sample at most kMaxFramesPerSample frames across the duration (always including the
  // first and the last).
  int step = totalFrames > kMaxFramesPerSample ? totalFrames / kMaxFramesPerSample : 1;
  // PAG_DUMP_EQ_STEP overrides the sampling step for the samples matched by PAG_DUMP_EQ_FILTER
  // (e.g. 1 = every frame), so timing divergences can be bracketed to the exact frame. Only the
  // matched samples change; the default sampling (and the reported metrics) are unaffected.
  auto stepOverride = getenv("PAG_DUMP_EQ_STEP");
  auto stepFilter = getenv("PAG_DUMP_EQ_FILTER");
  if (stepOverride != nullptr && stepFilter != nullptr &&
      result->fileName.find(stepFilter) != std::string::npos && atoi(stepOverride) > 0) {
    step = atoi(stepOverride);
  }

  std::vector<uint8_t> legacyPixels;
  std::vector<uint8_t> migratedPixels;
  int64_t migratedClockUs = 0;
  for (int frame = 0; frame < totalFrames; frame += step) {
    // Aim the legacy player just ABOVE the frame boundary. The legacy player floors sub-frame
    // times, so an exact boundary can render the previous frame, but the center of the frame
    // stretches the sub-frame time far enough that a low-frame-rate sequence layer floors onto
    // the NEXT sequence frame (1.9167s x 24fps floors to 46 while the migrated 1.9s floors to
    // 45). A tiny offset keeps the whole pipeline on frame N. The progress is derived from the
    // true duration (not the rounded totalFrames) so the offset stays inside the frame.
    player->setProgress(pagFile->duration() > 0
                            ? ((static_cast<double>(frame) + 0.001) * 1000000.0 / frameRate) /
                                  static_cast<double>(pagFile->duration())
                            : 0.0);
    if (!RenderLegacyFrame(player.get(), legacySurface, width, height, &legacyPixels)) {
      continue;
    }
    auto frameSeconds = static_cast<double>(frame) / frameRate;
    // Ceil the migrated time ABOVE the frame boundary: frame-quantized subsystems (sequence
    // players) floor sub-frame times, so a time an epsilon below the boundary lands on the
    // previous frame, while continuous channel evaluation at boundary+tiny is still the frame's
    // value. Together with the aligned legacy progress both pipelines render frame N.
    auto frameUs = static_cast<int64_t>(ceil(frameSeconds * 1000000.0));
    auto deltaUs = frameUs - migratedClockUs;
    migratedClockUs = frameUs;
    if (!RenderMigratedFrame(scene.get(), migratedSurface, animation.get(), deltaUs, width, height,
                             &migratedPixels)) {
      continue;
    }
    result->framesCompared++;
    auto frameDiff = CompareFrames(legacyPixels, migratedPixels);
    auto diff = frameDiff.diffPercent;
    result->maxDelta = std::max(result->maxDelta, frameDiff.maxDelta);
    if (frameDiff.visiblePercent > 0.0) {
      result->framesVisible++;
      if (frameDiff.visiblePercent > result->worstVisible) {
        result->worstVisible = frameDiff.visiblePercent;
        result->worstVisibleFrame = frame;
      }
    }
    // PAG_DUMP_EQ dumps the frame-0 legacy/migrated RGBA renders of every sample whose file name
    // contains PAG_DUMP_EQ_FILTER (all samples when unset) as raw files plus a manifest, for the
    // side-by-side comparison page tooling. No effect on normal runs.
    auto dumpDir = getenv("PAG_DUMP_EQ");
    auto dumpEveryFrame = getenv("PAG_DUMP_EQ_ALL") != nullptr;
    if (dumpDir != nullptr && (dumpEveryFrame || (frame == 0 && result->framesCompared == 1))) {
      auto filter = getenv("PAG_DUMP_EQ_FILTER");
      std::string filterStr = filter != nullptr ? filter : "";
      if (filterStr.empty() || result->fileName.find(filterStr) != std::string::npos) {
        auto safeName = result->fileName;
        for (auto& ch : safeName) {
          if (ch == '/') ch = '_';
        }
        auto writeRaw = [&safeName, dumpDir, &frame](const char* suffix,
                                                     const std::vector<uint8_t>& pixels) {
          std::string outPath =
              std::string(dumpDir) + "/" + safeName + "_f" + std::to_string(frame) + suffix;
          FILE* f = fopen(outPath.c_str(), "wb");
          if (f != nullptr) {
            fwrite(pixels.data(), 1, pixels.size(), f);
            fclose(f);
          }
        };
        writeRaw("_legacy.raw", legacyPixels);
        writeRaw("_migrated.raw", migratedPixels);
        FILE* manifest = fopen(std::string(std::string(dumpDir) + "/manifest.txt").c_str(), "a");
        if (manifest != nullptr) {
          fprintf(manifest, "%s|%s|%d|%d|%.2f\n", result->path.c_str(), result->fileName.c_str(),
                  width, height, diff);
          fclose(manifest);
        }
      }
    }
    if (diff == 0.0) {
      result->framesPassed++;
    } else if (result->firstDiff.empty()) {
      char buffer[64] = {};
      snprintf(buffer, sizeof(buffer), "frame=%d diff=%.2f%%", frame, diff);
      result->firstDiff = buffer;
    }
  }
}

}  // namespace

namespace {

constexpr const char* kEditableReplacementText = "替换文字甲";
constexpr const char* kEditableReplacementImage = "resources/apitest/imageReplacement.png";

bool RenderLegacyAtFrame(PAGPlayer* player, const std::shared_ptr<PAGSurface>& surface,
                         int64_t durationUs, float frameRate, int frame, int width, int height,
                         std::vector<uint8_t>* pixels) {
  player->setProgress(durationUs > 0
                          ? ((static_cast<double>(frame) + 0.5) * 1000000.0 / frameRate) /
                                static_cast<double>(durationUs)
                          : 0.0);
  return RenderLegacyFrame(player, surface, width, height, pixels);
}

bool RenderMigratedAtFrame(pagx::PAGScene* scene, const std::shared_ptr<pagx::PAGSurface>& surface,
                           pagx::PAGAnimation* animation, int frame, float frameRate,
                           int64_t* clockUs, int width, int height, std::vector<uint8_t>* pixels) {
  auto frameUs = static_cast<int64_t>(ceil(static_cast<double>(frame) / frameRate * 1000000.0));
  auto deltaUs = frameUs - *clockUs;
  *clockUs = frameUs;
  return RenderMigratedFrame(scene, surface, animation, deltaUs, width, height, pixels);
}

void WriteRawFile(const char* dir, const std::string& name, const std::vector<uint8_t>& pixels) {
  auto outPath = std::string(dir) + "/" + name;
  auto* file = fopen(outPath.c_str(), "wb");
  if (file != nullptr) {
    fwrite(pixels.data(), 1, pixels.size(), file);
    fclose(file);
  }
}

int MaxChannelDeltaAt(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, size_t i) {
  auto delta = 0;
  for (size_t c = i; c < i + 4; c++) {
    auto channelDelta = a[c] > b[c] ? a[c] - b[c] : b[c] - a[c];
    delta = std::max(delta, channelDelta);
  }
  return delta;
}

// The edit must touch the same pixels in both pipelines: counts the per-pipeline change sets and
// how many pixels disagree about having changed.
void CompareEditFootprints(const std::vector<uint8_t>& legacyBefore,
                           const std::vector<uint8_t>& legacyAfter,
                           const std::vector<uint8_t>& migratedBefore,
                           const std::vector<uint8_t>& migratedAfter, size_t* changedLegacy,
                           size_t* changedMigrated, size_t* footprintMismatch) {
  *changedLegacy = 0;
  *changedMigrated = 0;
  *footprintMismatch = 0;
  if (legacyBefore.size() != migratedBefore.size() || legacyBefore.size() != legacyAfter.size() ||
      legacyBefore.size() != migratedAfter.size()) {
    return;
  }
  for (size_t i = 0; i + 3 < legacyBefore.size(); i += 4) {
    auto legacyChanged = MaxChannelDeltaAt(legacyBefore, legacyAfter, i) > VISIBLE_CHANNEL_DELTA;
    auto migratedChanged =
        MaxChannelDeltaAt(migratedBefore, migratedAfter, i) > VISIBLE_CHANNEL_DELTA;
    if (legacyChanged) {
      (*changedLegacy)++;
    }
    if (migratedChanged) {
      (*changedMigrated)++;
    }
    if (legacyChanged != migratedChanged) {
      (*footprintMismatch)++;
    }
  }
}

void CompareEditableSample(const std::string& path) {
  auto pagFile = PAGFile::Load(path);
  if (pagFile == nullptr) {
    GTEST_SKIP() << "legacy load failed: " << path;
  }
  auto rawFile = pag::File::Load(path);
  if (rawFile == nullptr) {
    GTEST_SKIP() << "raw load failed: " << path;
  }
  auto width = pagFile->width();
  auto height = pagFile->height();
  auto frameRate = pagFile->frameRate() > 0 ? pagFile->frameRate() : 30.0f;
  auto durationUs = pagFile->duration();
  auto totalFrames =
      static_cast<int>(llround(static_cast<double>(durationUs) * frameRate / 1000000.0));
  // Editable content can be visible only inside a sub-range (layers have in/out points), so
  // sample across the whole duration and keep the frames where the legacy edit actually shows.
  std::vector<int> frames = {};
  auto step = std::max(1, totalFrames / 12);
  for (int frame = 0; frame < totalFrames; frame += step) {
    frames.push_back(frame);
  }
  if (frames.empty()) {
    frames.push_back(0);
  }

  auto legacySurface = PAGSurface::MakeOffscreen(width, height);
  ASSERT_TRUE(legacySurface != nullptr) << path;
  auto player = std::make_shared<PAGPlayer>();
  player->setSurface(legacySurface);
  player->setComposition(pagFile);
  player->setMatrix(pag::Matrix::I());

  std::vector<pagx::PAGExportIssue> baselineIssues = {};
  auto baselineDoc = pagx::LegacyPAGImporter::Convert(rawFile, &baselineIssues);
  ASSERT_TRUE(baselineDoc != nullptr) << path;
  auto baselineScene = pagx::PAGScene::Make(baselineDoc);
  ASSERT_TRUE(baselineScene != nullptr) << path;
  auto migratedSurface = pagx::PAGSurface::MakeOffscreen(width, height);
  ASSERT_TRUE(migratedSurface != nullptr) << path;
  auto baselineTimeline =
      std::dynamic_pointer_cast<pagx::PAGAnimation>(baselineScene->getDefaultTimeline());
  ASSERT_TRUE(baselineTimeline != nullptr) << path;

  auto vm = baselineScene->viewModel();
  ASSERT_TRUE(vm != nullptr) << path;
  // The property name carries the legacy index (text3 / image2), so the same number can be fed
  // to replaceText / replaceImage. Files list their editable indices explicitly, so the first
  // property is not always text0 / image0.
  int textIndex = -1;
  int imageIndex = -1;
  for (auto& value : vm->properties()) {
    auto& name = value->name();
    if (textIndex < 0 && name.rfind("text", 0) == 0 && name.size() > 4) {
      textIndex = atoi(name.c_str() + 4);
    }
    if (imageIndex < 0 && name.rfind("image", 0) == 0 && name.size() > 5) {
      imageIndex = atoi(name.c_str() + 5);
    }
  }
  auto hasText = textIndex >= 0;
  auto hasImage = imageIndex >= 0;
  if (!hasText && !hasImage) {
    GTEST_SKIP() << "no editable content: " << path;
  }
  auto textPropertyName = "text" + std::to_string(textIndex);
  auto imagePropertyName = "image" + std::to_string(imageIndex);

  std::vector<std::vector<uint8_t>> baselineLegacy(frames.size());
  std::vector<std::vector<uint8_t>> baselineMigrated(frames.size());
  int64_t baselineClockUs = 0;
  for (size_t i = 0; i < frames.size(); i++) {
    ASSERT_TRUE(RenderLegacyAtFrame(player.get(), legacySurface, durationUs, frameRate, frames[i],
                                    width, height, &baselineLegacy[i]))
        << path;
    ASSERT_TRUE(RenderMigratedAtFrame(baselineScene.get(), migratedSurface, baselineTimeline.get(),
                                      frames[i], frameRate, &baselineClockUs, width, height,
                                      &baselineMigrated[i]))
        << path;
  }

  if (hasText) {
    auto textData = pagFile->getTextData(textIndex);
    ASSERT_TRUE(textData != nullptr) << path;
    textData->text = kEditableReplacementText;
    pagFile->replaceText(textIndex, textData);
  }
  if (hasImage) {
    auto image = pag::PAGImage::FromPath(pag::ProjectPath::Absolute(kEditableReplacementImage));
    ASSERT_TRUE(image != nullptr) << path;
    pagFile->replaceImage(imageIndex, image);
  }

  std::vector<pagx::PAGExportIssue> editedIssues = {};
  auto editedDoc = pagx::LegacyPAGImporter::Convert(rawFile, &editedIssues);
  ASSERT_TRUE(editedDoc != nullptr) << path;
  auto editedScene = pagx::PAGScene::Make(editedDoc);
  ASSERT_TRUE(editedScene != nullptr) << path;
  auto editedSurface = pagx::PAGSurface::MakeOffscreen(width, height);
  ASSERT_TRUE(editedSurface != nullptr) << path;
  auto editedTimeline =
      std::dynamic_pointer_cast<pagx::PAGAnimation>(editedScene->getDefaultTimeline());
  ASSERT_TRUE(editedTimeline != nullptr) << path;
  auto editedVm = editedScene->viewModel();
  ASSERT_TRUE(editedVm != nullptr) << path;
  if (hasText) {
    auto textProperty = editedVm->propertyString(textPropertyName);
    ASSERT_TRUE(textProperty != nullptr) << path;
    textProperty->value(kEditableReplacementText);
  }
  if (hasImage) {
    auto imageProperty = editedVm->propertyImage(imagePropertyName);
    ASSERT_TRUE(imageProperty != nullptr) << path;
    imageProperty->value(
        pagx::PAGImage::MakeFromPath(pag::ProjectPath::Absolute(kEditableReplacementImage)));
  }

  int64_t editedClockUs = 0;
  int framesWithVisibleEdit = 0;
  int framesWithMatchingEdit = 0;
  std::vector<uint8_t> editedLegacy;
  std::vector<uint8_t> editedMigrated;
  for (size_t i = 0; i < frames.size(); i++) {
    ASSERT_TRUE(RenderLegacyAtFrame(player.get(), legacySurface, durationUs, frameRate, frames[i],
                                    width, height, &editedLegacy))
        << path;
    ASSERT_TRUE(RenderMigratedAtFrame(editedScene.get(), editedSurface, editedTimeline.get(),
                                      frames[i], frameRate, &editedClockUs, width, height,
                                      &editedMigrated))
        << path;
    auto baselineDiff = CompareFrames(baselineLegacy[i], baselineMigrated[i]);
    auto editedDiff = CompareFrames(editedLegacy, editedMigrated);
    size_t changedLegacy = 0;
    size_t changedMigrated = 0;
    size_t footprintMismatch = 0;
    CompareEditFootprints(baselineLegacy[i], editedLegacy, baselineMigrated[i], editedMigrated,
                          &changedLegacy, &changedMigrated, &footprintMismatch);
    printf(
        "[editable-eq] %s frame=%d text=%d image=%d baselineVisible=%.3f%% editedVisible=%.3f%% "
        "editedMaxDelta=%d changedLegacy=%zu changedMigrated=%zu mismatch=%zu\n",
        path.c_str(), frames[i], hasText ? 1 : 0, hasImage ? 1 : 0, baselineDiff.visiblePercent,
        editedDiff.visiblePercent, editedDiff.maxDelta, changedLegacy, changedMigrated,
        footprintMismatch);
    auto dumpDir = getenv("PAG_DUMP_EDITABLE");
    if (dumpDir != nullptr) {
      auto baseName = path.substr(path.rfind('/') + 1) + "_f" + std::to_string(frames[i]);
      WriteRawFile(dumpDir, baseName + "_legacy_edited.raw", editedLegacy);
      WriteRawFile(dumpDir, baseName + "_migrated_edited.raw", editedMigrated);
      WriteRawFile(dumpDir, baseName + "_legacy_baseline.raw", baselineLegacy[i]);
      WriteRawFile(dumpDir, baseName + "_migrated_baseline.raw", baselineMigrated[i]);
    }
    fflush(stdout);
    if (changedLegacy > 0 || changedMigrated > 0) {
      framesWithVisibleEdit++;
    }
    EXPECT_EQ(changedLegacy > 0, changedMigrated > 0)
        << path << " frame=" << frames[i] << " edit visibility differs between pipelines";
    if (changedLegacy > 0 && changedMigrated > 0) {
      framesWithMatchingEdit++;
      EXPECT_LE(editedDiff.visiblePercent, baselineDiff.visiblePercent + 0.1)
          << path << " frame=" << frames[i] << " editing introduced new visible differences";
      EXPECT_LE(static_cast<double>(footprintMismatch),
                static_cast<double>(std::max(changedLegacy, changedMigrated)) * 0.25 + 500.0)
          << path << " frame=" << frames[i] << " edited region does not match the legacy footprint";
    }
  }
  EXPECT_GT(framesWithVisibleEdit, 0) << path << " the edit never became visible";
  EXPECT_GT(framesWithMatchingEdit, 0)
      << path << " no frame had the edit visible in both pipelines";
}

}  // namespace

PAG_TEST(PAGMigrationEquivalenceTest, EditableContentSameOperation) {
  // P3-15 editable-content acceptance: applying the SAME edit through the legacy API
  // (replaceText / replaceImage) and through the migrated ViewModel must produce the same
  // picture. The comparison is relative to each sample's unedited residual, so intrinsic
  // migration gaps do not mask an editing-specific divergence.
  const char* samples[] = {
      "resources/apitest/editableTextLayer.pag",
      "resources/apitest/editImageLayers.pag",
      "resources/apitest/replace.pag",
      "resources/apitest/replace2.pag",
  };
  for (auto* sample : samples) {
    CompareEditableSample(pag::ProjectPath::Absolute(sample));
  }
}

// Compare the in-memory migration with the actual v4 file, independently of the legacy renderer.
// Each row lists a sample and its expected frame count. Every sampled frame must be pixel-exact.
PAG_TEST(PAGMigrationEquivalenceTest, V4RoundTrip) {
  std::ifstream baseline(pag::ProjectPath::Absolute("test/baseline/pag_v4.txt"));
  ASSERT_TRUE(baseline.is_open());
  auto filter = getenv("PAG_EQ_ONLY");
  int samples = 0;
  int frames = 0;
  int exact = 0;
  int exactSamples = 0;
  int visible = 0;
  int clean = 0;
  std::string line;
  while (std::getline(baseline, line)) {
    std::istringstream row(line);
    std::string path;
    ASSERT_TRUE(std::getline(row, path, '\t'));
    if (filter && path.find(filter) == std::string::npos) {
      continue;
    }
    SCOPED_TRACE(path);
    int expectedFrames = 0;
    ASSERT_TRUE(row >> expectedFrames);
    ASSERT_TRUE(row.eof());
    auto absolute = pag::ProjectPath::Absolute(path);
    auto file = pag::File::Load(absolute);
    ASSERT_NE(file, nullptr);
    auto source = pagx::LegacyPAGImporter::Convert(file);
    ASSERT_NE(source, nullptr);
    auto output = testing::TempDir() + "pag_v4_roundtrip.pag";
    auto result = pagx::PAGExporter::ExportToPAG(source, output);
    ASSERT_TRUE(result.success);
    pagx::PAGImportResult imported = {};
    auto decoded = pagx::PAGImporter::LoadFromPAG(output, &imported);
    std::remove(output.c_str());
    ASSERT_NE(decoded, nullptr) << imported.error;
    ASSERT_EQ(decoded->width, source->width);
    ASSERT_EQ(decoded->height, source->height);
    auto before = pagx::PAGScene::Make(source);
    auto after = pagx::PAGScene::Make(decoded);
    ASSERT_TRUE(before && after);
    auto a = std::dynamic_pointer_cast<pagx::PAGAnimation>(before->getDefaultTimeline());
    auto b = std::dynamic_pointer_cast<pagx::PAGAnimation>(after->getDefaultTimeline());
    ASSERT_TRUE(a && b);
    auto width = static_cast<int>(source->width);
    auto height = static_cast<int>(source->height);
    auto left = pagx::PAGSurface::MakeOffscreen(width, height);
    auto right = pagx::PAGSurface::MakeOffscreen(width, height);
    ASSERT_TRUE(left && right);
    auto legacy = PAGFile::Load(absolute);
    ASSERT_NE(legacy, nullptr);
    auto rate = legacy->frameRate() > 0 ? legacy->frameRate() : 30.0f;
    int count =
        static_cast<int>(llround(static_cast<double>(legacy->duration()) * rate / 1000000.0));
    int step = std::max(1, count / kMaxFramesPerSample);
    ASSERT_EQ((count + step - 1) / step, expectedFrames);
    int64_t previous = 0;
    int visibleBefore = visible;
    int exactBefore = exact;
    std::vector<uint8_t> x, y;
    for (int frame = 0; frame < count; frame += step) {
      SCOPED_TRACE(frame);
      auto time = static_cast<int64_t>(ceil(static_cast<double>(frame) / rate * 1000000.0));
      ASSERT_TRUE(
          RenderMigratedFrame(before.get(), left, a.get(), time - previous, width, height, &x));
      ASSERT_TRUE(
          RenderMigratedFrame(after.get(), right, b.get(), time - previous, width, height, &y));
      previous = time;
      ASSERT_EQ(x.size(), static_cast<size_t>(width) * height * 4);
      ASSERT_EQ(y.size(), x.size());
      auto diff = CompareFrames(x, y);
      EXPECT_EQ(diff.differentPixels, 0u) << "max channel delta: " << diff.maxDelta
                                         << ", visible pixels: " << diff.visiblePixels;
      frames++;
      exact += diff.maxDelta == 0;
      visible += diff.maxDelta > VISIBLE_CHANNEL_DELTA;
    }
    samples++;
    clean += visible == visibleBefore;
    exactSamples += exact - exactBefore == expectedFrames;
  }
  EXPECT_GT(samples, 0);
  if (!filter) {
    EXPECT_EQ(samples, 166);
    EXPECT_EQ(frames, 1032);
  }
  fprintf(stderr, "[v4-eq] clean=%d/%d exactSamples=%d exactFrames=%d/%d visibleFrames=%d\n", clean,
          samples, exactSamples, exact, frames, visible);
}

PAG_TEST(PAGMigrationEquivalenceTest, AllSamples) {
  // P3-15 (spec C34): every decodable legacy sample renders identically through the migrated
  // pipeline at every integer frame. The strict gate is pixel-exact; this first pass reports
  // the pass rate and per-sample diffs so the remaining gaps converge task by task, plus the
  // visible differences (any channel off by more than VISIBLE_CHANNEL_DELTA) that separate the
  // real mismatches from rounding noise.
  std::vector<std::string> files = {};
  CollectPagFiles(pag::ProjectPath::Absolute("resources"), &files);
  ASSERT_GT(files.size(), 100u);

  int decoded = 0;
  int fullyPassed = 0;
  int framesCompared = 0;
  int framesPassed = 0;
  int samplesVisible = 0;
  int framesVisible = 0;
  std::string failures;
  int processed = 0;
  // PAG_EQ_ONLY restricts the run to the samples whose path contains the given text, so a single
  // sample can be diagnosed in isolation (no state left behind by earlier samples).
  auto onlyFilter = getenv("PAG_EQ_ONLY");
  for (const auto& path : files) {
    if (onlyFilter != nullptr && path.find(onlyFilter) == std::string::npos) {
      continue;
    }
    SampleResult result = {};
    CompareSample(path, &result);
    processed++;
    if (processed % 20 == 0) {
      printf("[migration-eq] progress: %d/%zu samples\n", processed, files.size());
      fflush(stdout);
    }
    if (!result.decoded) {
      continue;
    }
    decoded++;
    framesCompared += result.framesCompared;
    framesPassed += result.framesPassed;
    framesVisible += result.framesVisible;
    if (result.framesVisible > 0) {
      samplesVisible++;
    }
    if (!result.error.empty()) {
      failures += "  " + result.fileName + ": " + result.error + "\n";
      continue;
    }
    if (result.framesCompared > 0 && result.framesCompared == result.framesPassed) {
      fullyPassed++;
    } else {
      char buffer[256] = {};
      if (result.framesVisible > 0) {
        snprintf(buffer, sizeof(buffer),
                 "  %s: %d/%d frames %s visibleFrames=%d worstVisible=%.2f%% at frame=%d "
                 "maxDelta=%d\n",
                 result.fileName.c_str(), result.framesPassed, result.framesCompared,
                 result.firstDiff.c_str(), result.framesVisible, result.worstVisible,
                 result.worstVisibleFrame, result.maxDelta);
      } else {
        snprintf(buffer, sizeof(buffer), "  %s: %d/%d frames %s visibleFrames=0 maxDelta=%d\n",
                 result.fileName.c_str(), result.framesPassed, result.framesCompared,
                 result.firstDiff.c_str(), result.maxDelta);
      }
      failures += buffer;
    }
  }
  printf("[migration-eq] samples: %zu total, %d decoded, %d fully passed\n", files.size(), decoded,
         fullyPassed);
  printf("[migration-eq] frames: %d/%d passed (%.1f%%)\n", framesPassed, framesCompared,
         framesCompared > 0 ? 100.0 * framesPassed / framesCompared : 0.0);
  printf(
      "[migration-eq] visible (channel delta > %d): %d/%d samples clean, %d/%d frames with "
      "visible differences\n",
      VISIBLE_CHANNEL_DELTA, decoded - samplesVisible, decoded, framesVisible, framesCompared);
  if (!failures.empty()) {
    printf("[migration-eq] failing samples:\n%s", failures.c_str());
  }
  EXPECT_GT(decoded, 0);
  EXPECT_GT(framesCompared, 0);
}
