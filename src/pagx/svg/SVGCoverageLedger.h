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

#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Node.h"

namespace pagx {

/**
 * Implementation status of one animatable channel with respect to the SVG exporter. This is an
 * implementation ledger, not the N/G/B/U capability classification of the design document:
 * "classified" only means the channel has been considered, never that it is exported today.
 */
enum class SVGChannelStatus : uint8_t {
  /**
   * The exporter emits an SMIL track for this channel today.
   */
  Supported,
  /**
   * Expressing this channel is planned but not implemented; the exporter reports a warning.
   */
  Planned,
  /**
   * SVG has no representation of this channel, so it will never be exported.
   */
  NotExpressible,
};

/**
 * One row of the ledger: the node type, the channel name, its status and a short reason.
 */
struct SVGChannelEntry {
  NodeType type;
  const char* channel;
  SVGChannelStatus status;
  const char* note;
};

/** Capability taxonomy from the design document: N/G/B/U. */
enum class SVGCapabilityClass : uint8_t {
  /** Native equivalent attribute/SMIL with a provable representation. */
  Native,
  /** Bounded generated expression, geometry or glyph expansion. */
  Generated,
  /** Requires an explicit finite-scene bake (currently disabled). */
  Baked,
  /** No effective runtime payload/writer or no SVG representation. */
  Unsupported,
};

/** How the writer represents one channel in the SVG output. */
enum class SVGChannelRepresentation : uint8_t {
  None,
  Attribute,
  Transform,
  Opacity,
  Visibility,
  SampledData,
};

/** The real output dependency that consumes a channel, independently of its node declaration. */
enum class SVGChannelConsumer : uint8_t {
  None,
  LayerPose,
  LayerComposite,
  GroupPose,
  Geometry,
  PreparedText,
  Painter,
  ColorSource,
  Gradient,
  GradientStop,
  Filter,
  ImageDictionary,
};

/** Operator and representation conditions checked by the actual output compiler. */
enum class SVGChannelCondition : uint32_t {
  None = 0,
  ContinuousProof = 1u << 0,
  AffineProjection = 1u << 1,
  PreparedGeometry = 1u << 2,
  FiniteDictionary = 1u << 3,
  FullTimeNoOp = 1u << 4,
  PaintSpace = 1u << 5,
  OrderedPose = 1u << 6,
  SerializedReconstruction = 1u << 7,
};

constexpr SVGChannelCondition operator|(SVGChannelCondition left, SVGChannelCondition right) {
  return static_cast<SVGChannelCondition>(static_cast<uint32_t>(left) |
                                          static_cast<uint32_t>(right));
}

constexpr bool HasCondition(SVGChannelCondition value, SVGChannelCondition flag) {
  return (static_cast<uint32_t>(value) & static_cast<uint32_t>(flag)) != 0;
}

/** Static preconditions required before the runtime writer can be used. */
enum class SVGChannelPrerequisite : uint32_t {
  None = 0,
  HostWriter = 1u << 0,
  LayoutApplied = 1u << 1,
  TextLayout = 1u << 2,
  Resource = 1u << 3,
};

/** Machine-checkable rejection conditions attached to a descriptor. */
enum class SVGChannelReject : uint32_t {
  None = 0,
  MissingTarget = 1u << 0,
  MissingWriter = 1u << 1,
  UnsupportedOutput = 1u << 2,
  InvalidPayload = 1u << 3,
  NonFinite = 1u << 4,
  Budget = 1u << 5,
  UnprovenContinuity = 1u << 6,
  TopologyChange = 1u << 7,
  BakeDisabled = 1u << 8,
};

constexpr SVGChannelPrerequisite operator|(SVGChannelPrerequisite left,
                                           SVGChannelPrerequisite right) {
  return static_cast<SVGChannelPrerequisite>(static_cast<uint32_t>(left) |
                                             static_cast<uint32_t>(right));
}

constexpr SVGChannelReject operator|(SVGChannelReject left, SVGChannelReject right) {
  return static_cast<SVGChannelReject>(static_cast<uint32_t>(left) | static_cast<uint32_t>(right));
}

constexpr bool HasPrerequisite(SVGChannelPrerequisite value, SVGChannelPrerequisite flag) {
  return (static_cast<uint32_t>(value) & static_cast<uint32_t>(flag)) != 0;
}

constexpr bool HasReject(SVGChannelReject value, SVGChannelReject flag) {
  return (static_cast<uint32_t>(value) & static_cast<uint32_t>(flag)) != 0;
}

/** The single capability descriptor consumed by the Plan, ledger and generated documentation. */
struct SVGChannelDescriptor {
  NodeType type = NodeType::Document;
  std::string channel = {};
  SVGChannelStatus status = SVGChannelStatus::NotExpressible;
  SVGCapabilityClass capability = SVGCapabilityClass::Unsupported;
  SVGChannelRepresentation representation = SVGChannelRepresentation::None;
  SVGChannelConsumer consumer = SVGChannelConsumer::None;
  SVGChannelCondition conditions = SVGChannelCondition::None;
  std::vector<SVGChannelRepresentation> representations = {};
  SVGChannelPrerequisite prerequisites = SVGChannelPrerequisite::None;
  SVGChannelReject rejects = SVGChannelReject::None;
  ChannelValueType authorType = ChannelValueType::Float;
  ChannelValueType runtimeType = ChannelValueType::Float;
  /** True only when the prepared compiler can express this channel from an owned prototype. */
  bool preparedTrack = false;
  std::string note = {};
};

/** Resolves the descriptor for a reflective channel or the table-external Path point family. */
SVGChannelDescriptor DescribeSVGChannel(NodeType type, const std::string& channel);

/** Checks the actual writer's consumer, representation and typed payload against one descriptor. */
bool ValidateSVGChannelOutput(const SVGChannelDescriptor& descriptor, SVGChannelConsumer consumer,
                              SVGChannelRepresentation representation, ChannelValueType payload,
                              std::string* reason);

/** Returns whether the Plan may bind this channel; both Plan and descriptor share this decision. */
bool IsSVGChannelSupported(NodeType type, const std::string& channel);

/**
 * Returns whether prepared compiled tracks can express this element's geometry and channels. The
 * decision comes from the channel descriptors; a type without a proved prepared representation is
 * rejected rather than guessed.
 */
bool IsSVGPreparedTrackNode(NodeType type);

/**
 * Returns whether any animatable channel of this effect type has a supported native output.
 * When none does, `reason` receives the first blocking descriptor note.
 */
bool SVGEffectHasDescriptorOutput(NodeType type, std::string* reason);

/**
 * Every animatable channel the PAGX reflection table knows about, in the order of
 * PAGXNodeChannel.cpp. The list is pinned by SVGCoverageLedgerIsComplete, so adding an Animatable
 * channel without recording it here fails the test suite.
 */
const std::vector<SVGChannelEntry>& SVGChannelLedger();

/**
 * Returns the ledger row for (type, channel), or nullptr when the pair is not recorded.
 */
const SVGChannelEntry* FindSVGChannelEntry(NodeType type, const std::string& channel);

/**
 * Number of node types that own at least one animatable channel.
 */
size_t SVGClassifiedNodeTypeCount();

}  // namespace pagx
