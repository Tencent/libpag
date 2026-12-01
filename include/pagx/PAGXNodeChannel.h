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

#include <string>
#include <vector>
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Node.h"

namespace pagx {

/**
 * Reflective, by-name read/write access to a PAGX node's scalar properties. Channels use the same
 * attribute names as PAGX XML (e.g. "alpha", "position.x", "blendMode"). This API edits a
 * PAGXDocument; refresh any associated scene afterwards via PAGXDocument::notifyChange (use
 * RequiresLayout to decide the layoutChanged flag). Typical use: editor property panels and
 * data-driven CLI edits, where the caller holds a string channel name rather than a compile-time
 * field reference.
 *
 * Value encoding (KeyValue alternatives): scalars map directly (float/bool/int/string/Color), as do
 * whole transform matrices (a Layer's "matrix" as Matrix and "matrix3D" as Matrix3D);
 * enums are passed as their string name (e.g. blendMode = "multiply"); the Layer transform
 * components use "rotation.x", "scale.y", "skew.y"-style names that do not match their XML
 * attributes (rotationX, scaleY, skewY), so callers cannot derive a channel from an attribute name;
 * Point/Size fields are
 * addressed component-wise via suffixed channels ("position.x", "size.width"). Multi-component
 * fields without a component channel are not exposed. The set of channels available for each node
 * type can be enumerated at runtime via ListChannels(); ChannelExists() is the corresponding
 * existence predicate, useful to distinguish a typo from a known-but-not-animatable channel
 * (IsAnimatableChannel and RequiresLayout both return false for unknown channels).
 */

/**
 * Reads the value of the given channel on the node into out.
 * @param node  the node to read from; must not be null.
 * @param channel  the channel name (see the encoding notes above).
 * @param out  receives the value on success; must not be null.
 * @return true on success; false if node/out is null, the channel is unknown for the node type, or
 * an optional field is unset.
 */
bool GetNodeChannel(const Node* node, const std::string& channel, KeyValue* out);

/**
 * Writes value into the node field identified by channel. Edits are applied to the document;
 * refresh any associated scene separately via PAGXDocument::notifyChange.
 * @param node  the node to write to; must not be null.
 * @param channel  the channel name (see the encoding notes above).
 * @param value  the value to write; its KeyValue alternative must match the field's type.
 * @return true on success; false if node is null, the channel is unknown for the node type, the
 * KeyValue type does not match the field, an enum string is invalid, a Matrix value is not finite,
 * a Matrix3D value is not finite and invertible, or the channel is backed by a shared named
 * resource (a Fill/Stroke color resolved from a named SolidColor). The last case must fall back to
 * a full reparse because mutating the shared resource would recolour every layer using that id.
 */
bool SetNodeChannel(Node* node, const std::string& channel, const KeyValue& value);

/**
 * Resets the node field identified by channel to its default — the value a freshly created node of
 * the same type carries. Use this to "clear" a previously edited channel: for optional fields
 * (e.g. a TextModifier's strokeWidth) the default is the unset state, so resetting removes the
 * value. Only the addressed component is reset for component-wise channels ("position.x" resets x
 * but leaves y). Refresh any associated scene separately via PAGXDocument::notifyChange.
 * @param node  the node to reset; must not be null.
 * @param channel  the channel name (see the encoding notes above).
 * @return true on success; false if node is null, the channel is unknown for the node type, or the
 * channel is backed by a shared named resource (a Fill/Stroke color resolved from a named
 * SolidColor). The last case must fall back to a full reparse to avoid mutating the shared node.
 */
bool ResetNodeChannel(Node* node, const std::string& channel);

/**
 * Returns true if the given channel can be driven by an animation channel (i.e. an animation may
 * target it during playback). Returns false for channels that only take effect through a
 * layout/content rebuild and for unknown channels. Independent of RequiresLayout: a geometry
 * channel such as a shape's "size.width" is both animatable during playback and layout-affecting
 * when edited on the document.
 * @param type  the node type.
 * @param channel  the channel name.
 */
bool IsAnimatableChannel(NodeType type, const std::string& channel);

/**
 * Returns true if editing the given channel on the document requires a layout pass before the
 * change is visible in a scene. Callers that mutate a channel via SetNodeChannel should pass this
 * as the layoutChanged flag to PAGXDocument::notifyChange. Returns false for channels that refresh
 * without layout and for unknown channels.
 * @param type  the node type.
 * @param channel  the channel name.
 */
bool RequiresLayout(NodeType type, const std::string& channel);

/**
 * Returns true if the given channel name is defined for the node type, regardless of its flags.
 * Use this to distinguish a typo (channel does not exist) from a channel that exists but is not
 * animatable / does not require layout — IsAnimatableChannel and RequiresLayout collapse both into
 * false. Editor scenarios that pass user-provided channel names through Get/SetNodeChannel should
 * validate with this first to surface typos as a distinct error.
 * @param type  the node type.
 * @param channel  the channel name.
 */
bool ChannelExists(NodeType type, const std::string& channel);

/**
 * Returns the list of channel names defined for the given node type. The returned names match the
 * strings accepted by Get/SetNodeChannel/ResetNodeChannel and the queries above. Order is stable
 * within a release but is not guaranteed across releases. Returns an empty vector for node types
 * that expose no reflectable scalar channels.
 * @param type  the node type.
 */
std::vector<std::string> ListChannels(NodeType type);

/**
 * Writes a raw string value into the node field identified by channel, parsing it into the
 * KeyValue alternative the channel expects. The string uses the exact PAGX XML attribute syntax.
 * Dimension channels ("100" / "50%", where the percent form writes the declared sibling channel),
 * bool, color ("#RGB"/"#RRGGBB"/"#RRGGBBAA"/"srgb(...)"/"p3(...)"), enum, and string channels are
 * parsed with the same rules as document import, so an incremental edit produces the value a full
 * reparse would. The grammar comes from the channel's declared value type rather than its current
 * value, so optional channels can be written from an unset state. Float and int channels use the
 * strict scalar parsers shared with keyframe import: the whole string must be consumed, values must
 * be finite, and integers must fit in int without overflow. A false return for such inputs is not a
 * document error — treat it as "cannot go incremental" and fall back to a full reparse. This is the
 * convenience entry point for editors that hold the value as text (e.g. a source-editor attribute
 * edit); prefer SetNodeChannel when the value is already typed. Edits are applied to the document;
 * refresh any associated scene separately via PAGXDocument::notifyChange (use RequiresLayout to
 * decide the layoutChanged flag).
 * @param node  the node to write to; must not be null.
 * @param channel  the channel name (see the encoding notes above).
 * @param raw  the value in PAGX attribute string form.
 * @return true on success; false if node is null, the channel is unknown for the node type, the
 * string cannot be parsed into the channel's type, an enum string is invalid, or the channel is
 * backed by a named SolidColor resolved from an @id reference. The last case must fall back to a
 * full reparse because mutating a shared resource would recolour every other layer using that id.
 *
 * Stability: this editor support API is experimental. Channel names follow the PAGX source schema
 * and may gain new entries in minor releases; callers must treat an unknown channel as a signal to
 * reparse rather than assuming a fixed channel set.
 */
bool SetNodeChannelFromString(Node* node, const std::string& channel, const std::string& raw);

}  // namespace pagx
