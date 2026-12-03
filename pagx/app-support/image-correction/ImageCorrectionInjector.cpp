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
//  license is distributed on an "AS IS" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "image-correction/ImageCorrectionInjector.h"
#include <unordered_set>
#include <utility>
#include "base/utils/Log.h"
#include "image-correction/ImageColorCorrectionEffect.h"
#include "pagx/tgfx.h"

namespace pagx {
namespace {

struct RefState {
  ImageNodeRef ref = {};
  ColorCorrection correction = {};
  ColorCorrectionState state = ColorCorrectionState::Absent;
  bool active = false;
};

bool BuildRefStates(const std::vector<ImageNodeRef>& refs, std::vector<RefState>* states) {
  states->reserve(refs.size());
  for (const auto& ref : refs) {
    if (ref.owner == nullptr || ref.image == nullptr) {
      return false;
    }
    RefState state = {};
    state.ref = ref;
    state.state = ParseColorCorrection(*ref.image, &state.correction);
    state.active = state.state == ColorCorrectionState::Active;
    states->push_back(state);
  }
  return true;
}

std::shared_ptr<PAGImage> CorrectImage(const InjectSource& source,
                                       const ColorCorrection& correction,
                                       std::shared_ptr<tgfx::Image>* correctedImage) {
  if (source.decoded == nullptr) {
    return nullptr;
  }
  auto result = ApplyColorCorrection(source.decoded, correction);
  if (result == nullptr || result == source.decoded) {
    return nullptr;
  }
  *correctedImage = result;
  return MakeFrom(result);
}

bool ClearImages(const std::vector<ImageNodeRef>& refs, bool activeOnly) {
  std::vector<ImageRuntimePayload> payloads = {};
  payloads.reserve(refs.size());
  for (const auto& ref : refs) {
    if (ref.owner == nullptr || ref.image == nullptr) {
      return false;
    }
    if (activeOnly &&
        ParseColorCorrection(*ref.image, nullptr) != ColorCorrectionState::Active) {
      continue;
    }
    payloads.push_back({ref.owner, ref.image, nullptr});
  }
  if (payloads.empty()) {
    return true;
  }
  return payloads.front().owner->loadImages(payloads);
}

}  // namespace

InjectOutcome InjectResult::outcome() const {
  if (!injected) {
    return InjectOutcome::NotApplied;
  }
  return degraded.empty() ? InjectOutcome::Applied : InjectOutcome::AppliedWithFallback;
}

InjectResult InjectCorrectedImages(const std::vector<ImageNodeRef>& refs,
                                   const InjectSource& source) {
  auto result = InjectResult();
  if (refs.empty()) {
    result.injected = true;
    return result;
  }
  std::vector<RefState> states = {};
  if (!BuildRefStates(refs, &states)) {
    LOGE("InjectCorrectedImages: rejected a batch with a null owner or image node.");
    return result;
  }
  // Invalid and UnsupportedVersion both render the original image, but they mean different things:
  // a broken parameter set versus one written by a newer exporter. Report them in one aggregate
  // line per injection so a malformed document stays visible without logging every frame.
  size_t rejectedCorrections = 0;
  const Image* firstRejectedImage = nullptr;
  for (const auto& state : states) {
    if (state.state == ColorCorrectionState::Invalid ||
        state.state == ColorCorrectionState::UnsupportedVersion) {
      ++rejectedCorrections;
      if (firstRejectedImage == nullptr) {
        firstRejectedImage = state.ref.image;
      }
    }
  }
  if (rejectedCorrections > 0) {
    LOGE("InjectCorrectedImages: %zu image node(s) have invalid or unsupported color correction "
         "parameters and render the original. firstPath=%s",
         rejectedCorrections, firstRejectedImage->filePath.c_str());
  }

  bool reportedMissingSource = false;
  std::unordered_set<std::string> failedKeys = {};
  for (auto& state : states) {
    if (!state.active) {
      continue;
    }
    auto key = state.correction.canonical();
    if (result.corrected.find(key) != result.corrected.end()) {
      continue;
    }
    if (failedKeys.find(key) != failedKeys.end()) {
      result.degraded.push_back(state.ref.image);
      continue;
    }
    if (source.decoded == nullptr && !reportedMissingSource) {
      reportedMissingSource = true;
      LOGE(
          "InjectCorrectedImages: no decoded source image; corrected nodes fall back to the "
          "original.");
    }
    std::shared_ptr<tgfx::Image> correctedImage = nullptr;
    auto corrected = CorrectImage(source, state.correction, &correctedImage);
    if (corrected == nullptr) {
      failedKeys.insert(key);
      result.degraded.push_back(state.ref.image);
      continue;
    }
    result.correctedBytes +=
        EstimateCorrectedTextureBytes(correctedImage->width(), correctedImage->height());
    result.corrected[key] = std::move(corrected);
  }

  std::vector<ImageRuntimePayload> payloads = {};
  payloads.reserve(states.size());
  for (const auto& state : states) {
    // A null original denotes the byte-loading channel. Failed active nodes clear their payload to
    // render Image::data, while non-active nodes keep any image previously attached by the host.
    if (!state.active && source.original == nullptr) {
      continue;
    }
    auto payload = source.original;
    if (state.active) {
      auto iterator = result.corrected.find(state.correction.canonical());
      if (iterator != result.corrected.end()) {
        payload = iterator->second;
      }
    }
    payloads.push_back({state.ref.owner, state.ref.image, std::move(payload)});
  }
  // Every document dispatches through the entry point of one owner, so any document of the batch
  // can submit the payloads; loadImages() routes each one to the document recorded in it.
  result.injected = states.front().ref.owner->loadImages(payloads);
  if (!result.injected) {
    LOGE(
        "InjectCorrectedImages: the document rejected the batch; nodes keep their previous "
        "payload.");
  }
  return result;
}

InjectResult InjectDecodedCorrection(const std::vector<ImageNodeRef>& refs,
                                     const std::shared_ptr<tgfx::Image>& decoded, const char* stage,
                                     const std::string& filePath) {
  InjectSource source = {};
  source.decoded = decoded;
  auto result = InjectCorrectedImages(refs, source);
  LogInjectOutcome(stage, filePath, result);
  return result;
}

void LogInjectOutcome(const char* stage, const std::string& filePath, const InjectResult& result) {
  switch (result.outcome()) {
    case InjectOutcome::Applied:
      return;
    case InjectOutcome::AppliedWithFallback:
      LOGI("[PAGX] %s: %zu color corrected node(s) fell back to the source path=%s", stage,
           result.degraded.size(), filePath.c_str());
      return;
    case InjectOutcome::NotApplied:
      LOGE("[PAGX] %s: color correction batch rejected, nodes keep their previous image path=%s",
           stage, filePath.c_str());
      return;
  }
}

bool ClearInjectedImages(const std::vector<ImageNodeRef>& refs) {
  return ClearImages(refs, false);
}

bool ClearActiveInjectedImages(const std::vector<ImageNodeRef>& refs) {
  return ClearImages(refs, true);
}

}  // namespace pagx
