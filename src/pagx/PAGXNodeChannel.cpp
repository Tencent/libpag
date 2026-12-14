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

#include "pagx/PAGXNodeChannel.h"
#include <cmath>
#include <limits>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string_view>
#include <unordered_map>
#include "base/utils/Log.h"
#include "pagx/PAGXChannelTable.h"
#include "pagx/PAGXDefaults.h"
#include "pagx/nodes/BackgroundBlurStyle.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/ConicGradient.h"
#include "pagx/nodes/DiamondGradient.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/GlassStyle.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/LayerStyle.h"
#include "pagx/nodes/LayoutNode.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/MergePath.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/NoiseStyle.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/nodes/TextureFilter.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/runtime/Matrix3DDecompose.h"
#include "pagx/utils/LayerTransformUtils.h"
#include "pagx/utils/StringParser.h"
#include "pagx/utils/TextureFilterUtils.h"

namespace pagx {

// Short aliases for the channel flag combinations used by the tables below. Anim: has a runtime
// writer (animatable in place). Layout: editing it on the document needs a layout pass to show up.
// AnimLayout: both (e.g. a shape's size, which is animated in place but, when edited, must re-run
// layout because the rendered size is read through a layout-derived accessor). NoFlags: neither.
static constexpr ChannelFlags Anim = ChannelFlags::Animatable;
static constexpr ChannelFlags Layout = ChannelFlags::RequiresLayout;
static constexpr ChannelFlags AnimLayout = ChannelFlags::Animatable | ChannelFlags::RequiresLayout;
static constexpr ChannelFlags NoFlags = ChannelFlags::None;

// The access generators below turn a member pointer (and, for enums, the StringParser converters)
// into a uniform ChannelAccessor. A read copies the field into *getOut; a write validates the KeyValue
// alternative (or enum string, or that a Matrix3D is invertible) and copies into the field; a reset
// (both getOut and setIn null) copies the corresponding field of a default-constructed node of type
// T back into the field. Routing all three directions through one generated function keeps them
// symmetric and removes the per-field if/else boilerplate.

template <typename T, auto Field>
static bool AccessFloat(Node* node, KeyValue* getOut, const KeyValue* setIn) {
  auto* self = static_cast<T*>(node);
  if (getOut == nullptr && setIn == nullptr) {
    self->*Field = Default<T>().*Field;
    return true;
  }
  if (getOut != nullptr) {
    *getOut = self->*Field;
    return true;
  }
  const auto* value = std::get_if<float>(setIn);
  if (value == nullptr) {
    return false;
  }
  self->*Field = *value;
  return true;
}

template <typename T, auto Field>
static bool AccessSkewAngle(Node* node, KeyValue* getOut, const KeyValue* setIn) {
  auto* self = static_cast<T*>(node);
  if (getOut == nullptr && setIn == nullptr) {
    self->*Field = Default<T>().*Field;
    return true;
  }
  if (getOut != nullptr) {
    *getOut = self->*Field;
    return true;
  }
  const auto* value = std::get_if<float>(setIn);
  // A skew of +/-90 degrees has no finite tangent; larger magnitudes wrap modulo 180 degrees.
  if (value == nullptr || !std::isfinite(*value) || std::abs(*value) >= 90.0f) {
    return false;
  }
  self->*Field = *value;
  return true;
}

template <auto Field, int Component>
static bool AccessTextureFilterParam(Node* node, KeyValue* getOut, const KeyValue* setIn) {
  auto* self = static_cast<TextureFilter*>(node);
  if (getOut == nullptr && setIn == nullptr) {
    self->*Field = Default<TextureFilter>().*Field;
    return true;
  }
  if (getOut != nullptr) {
    *getOut = self->*Field;
    return true;
  }
  const auto* value = std::get_if<float>(setIn);
  if (value == nullptr || !std::isfinite(*value)) {
    return false;
  }
  float parameters[3] = {self->sizeX, self->sizeY, self->radius};
  parameters[Component] = *value;
  auto normalized = NormalizeTextureFilterParams(parameters[0], parameters[1], parameters[2]);
  self->sizeX = normalized.sizeX;
  self->sizeY = normalized.sizeY;
  self->radius = normalized.radius;
  return true;
}

template <typename T, auto Field>
static bool AccessPerspectiveDistance(Node* node, KeyValue* getOut, const KeyValue* setIn) {
  auto* self = static_cast<T*>(node);
  if (getOut == nullptr && setIn == nullptr) {
    self->*Field = Default<T>().*Field;
    return true;
  }
  if (getOut != nullptr) {
    *getOut = self->*Field;
    return true;
  }
  const auto* value = std::get_if<float>(setIn);
  // A negative distance is not a projection.
  if (value == nullptr || !std::isfinite(*value) || *value < 0.0f) {
    return false;
  }
  self->*Field = *value;
  return true;
}

template <typename T, auto Field>
static bool AccessBool(Node* node, KeyValue* getOut, const KeyValue* setIn) {
  auto* self = static_cast<T*>(node);
  if (getOut == nullptr && setIn == nullptr) {
    self->*Field = Default<T>().*Field;
    return true;
  }
  if (getOut != nullptr) {
    *getOut = self->*Field;
    return true;
  }
  const auto* value = std::get_if<bool>(setIn);
  if (value == nullptr) {
    return false;
  }
  self->*Field = *value;
  return true;
}

template <typename T, auto Field>
static bool AccessInt(Node* node, KeyValue* getOut, const KeyValue* setIn) {
  auto* self = static_cast<T*>(node);
  if (getOut == nullptr && setIn == nullptr) {
    self->*Field = Default<T>().*Field;
    return true;
  }
  if (getOut != nullptr) {
    *getOut = self->*Field;
    return true;
  }
  const auto* value = std::get_if<int>(setIn);
  if (value == nullptr) {
    return false;
  }
  self->*Field = *value;
  return true;
}

template <typename T, auto Field>
static bool AccessString(Node* node, KeyValue* getOut, const KeyValue* setIn) {
  auto* self = static_cast<T*>(node);
  if (getOut == nullptr && setIn == nullptr) {
    self->*Field = Default<T>().*Field;
    return true;
  }
  if (getOut != nullptr) {
    *getOut = self->*Field;
    return true;
  }
  const auto* value = std::get_if<std::string>(setIn);
  if (value == nullptr) {
    return false;
  }
  self->*Field = *value;
  return true;
}

template <typename T, auto Field>
static bool AccessColor(Node* node, KeyValue* getOut, const KeyValue* setIn) {
  auto* self = static_cast<T*>(node);
  if (getOut == nullptr && setIn == nullptr) {
    self->*Field = Default<T>().*Field;
    return true;
  }
  if (getOut != nullptr) {
    *getOut = self->*Field;
    return true;
  }
  const auto* value = std::get_if<Color>(setIn);
  if (value == nullptr) {
    return false;
  }
  self->*Field = *value;
  return true;
}

// Color channel access for Fill/Stroke nodes. Reads/writes the color through the underlying
// SolidColor child node, since Fill and Stroke own a ColorSource pointer (not a Color directly).
static bool AccessFillStrokeColor(Node* node, KeyValue* getOut, const KeyValue* setIn) {
  ColorSource* colorSource = nullptr;
  if (node->nodeType() == NodeType::Fill) {
    colorSource = static_cast<Fill*>(node)->color;
  } else if (node->nodeType() == NodeType::Stroke) {
    colorSource = static_cast<Stroke*>(node)->color;
  }
  if (colorSource == nullptr || colorSource->nodeType() != NodeType::SolidColor) {
    return false;
  }
  auto* solid = static_cast<SolidColor*>(colorSource);
  if (getOut != nullptr) {
    *getOut = solid->color;
    return true;
  }
  // A named SolidColor is a shared @id resource: writing it would recolour every layer referencing
  // the same id, while a full reparse creates a fresh unnamed SolidColor for this one fill. Refuse
  // both writes and resets so the caller falls back to a full reparse instead of mutating the
  // shared node. An inline unnamed SolidColor is owned by this fill and stays writable.
  if (!solid->id.empty()) {
    return false;
  }
  if (getOut == nullptr && setIn == nullptr) {
    solid->color = Default<SolidColor>().color;
    return true;
  }
  const auto* value = std::get_if<Color>(setIn);
  if (value == nullptr) {
    return false;
  }
  solid->color = *value;
  return true;
}

template <typename T, auto Field>
static bool AccessMatrix(Node* node, KeyValue* getOut, const KeyValue* setIn) {
  auto* self = static_cast<T*>(node);
  if (getOut == nullptr && setIn == nullptr) {
    self->*Field = Default<T>().*Field;
    return true;
  }
  if (getOut != nullptr) {
    *getOut = self->*Field;
    return true;
  }
  const auto* value = std::get_if<Matrix>(setIn);
  if (value == nullptr || !IsFiniteMatrix(*value)) {
    return false;
  }
  self->*Field = *value;
  return true;
}

template <typename T, auto Field>
static bool AccessMatrix3D(Node* node, KeyValue* getOut, const KeyValue* setIn) {
  auto* self = static_cast<T*>(node);
  if (getOut == nullptr && setIn == nullptr) {
    self->*Field = Default<T>().*Field;
    return true;
  }
  if (getOut != nullptr) {
    *getOut = self->*Field;
    return true;
  }
  const auto* value = std::get_if<Matrix3D>(setIn);
  if (value == nullptr || !IsInvertibleMatrix3D(*value)) {
    return false;
  }
  self->*Field = *value;
  return true;
}

// Point sub-component access: addresses position.x / position.y etc. XAxis selects x vs y.
template <typename T, auto Field, bool XAxis>
static bool AccessPointAxis(Node* node, KeyValue* getOut, const KeyValue* setIn) {
  auto* self = static_cast<T*>(node);
  float& component = XAxis ? (self->*Field).x : (self->*Field).y;
  if (getOut == nullptr && setIn == nullptr) {
    const auto& def = Default<T>().*Field;
    component = XAxis ? def.x : def.y;
    return true;
  }
  if (getOut != nullptr) {
    *getOut = component;
    return true;
  }
  const auto* value = std::get_if<float>(setIn);
  if (value == nullptr) {
    return false;
  }
  component = *value;
  return true;
}

// Size sub-component access: addresses size.width / size.height. WidthAxis selects width vs height.
template <typename T, auto Field, bool WidthAxis>
static bool AccessSizeAxis(Node* node, KeyValue* getOut, const KeyValue* setIn) {
  auto* self = static_cast<T*>(node);
  float& component = WidthAxis ? (self->*Field).width : (self->*Field).height;
  if (getOut == nullptr && setIn == nullptr) {
    const auto& def = Default<T>().*Field;
    component = WidthAxis ? def.width : def.height;
    return true;
  }
  if (getOut != nullptr) {
    *getOut = component;
    return true;
  }
  const auto* value = std::get_if<float>(setIn);
  if (value == nullptr) {
    return false;
  }
  component = *value;
  return true;
}

// Dimension axis access for LayoutNode-derived types. The XML width/height attribute spans two
// members (absolute + percent, see ReadDimension in the importer) and layout resolves percent
// over absolute, so a typed write to either member must clear the other: a stale percent would
// keep overriding a freshly written absolute value (and vice versa), diverging from what a full
// reparse produces. WidthAxis selects the width or height axis; PercentAxis selects which of the
// two members the channel addresses (reads still report that member alone).
template <typename T, bool WidthAxis, bool PercentAxis>
static bool AccessDimensionAxis(Node* node, KeyValue* getOut, const KeyValue* setIn) {
  auto* self = static_cast<T*>(node);
  float& absolute = WidthAxis ? self->width : self->height;
  float& percent = WidthAxis ? self->percentWidth : self->percentHeight;
  if (getOut == nullptr && setIn == nullptr) {
    // Reset: the attribute's default is "unspecified", i.e. both members NaN.
    absolute = NAN;
    percent = NAN;
    return true;
  }
  if (getOut != nullptr) {
    *getOut = PercentAxis ? percent : absolute;
    return true;
  }
  const auto* value = std::get_if<float>(setIn);
  if (value == nullptr) {
    return false;
  }
  if (PercentAxis) {
    percent = *value;
    absolute = NAN;
  } else {
    absolute = *value;
    percent = NAN;
  }
  return true;
}

// Padding sub-component access. Which: 0=left, 1=top, 2=right, 3=bottom.
template <typename T, auto Field, int Which>
static bool AccessPaddingComp(Node* node, KeyValue* getOut, const KeyValue* setIn) {
  auto* self = static_cast<T*>(node);
  Padding& padding = self->*Field;
  float* component =
      Which == 0 ? &padding.left
                 : (Which == 1 ? &padding.top : (Which == 2 ? &padding.right : &padding.bottom));
  if (getOut == nullptr && setIn == nullptr) {
    const Padding& def = Default<T>().*Field;
    *component =
        Which == 0 ? def.left : (Which == 1 ? def.top : (Which == 2 ? def.right : def.bottom));
    return true;
  }
  if (getOut != nullptr) {
    *getOut = *component;
    return true;
  }
  const auto* value = std::get_if<float>(setIn);
  if (value == nullptr) {
    return false;
  }
  *component = *value;
  return true;
}

template <typename T, auto Field>
static bool AccessOptionalFloat(Node* node, KeyValue* getOut, const KeyValue* setIn) {
  auto* self = static_cast<T*>(node);
  if (getOut == nullptr && setIn == nullptr) {
    self->*Field = Default<T>().*Field;
    return true;
  }
  if (getOut != nullptr) {
    if (!(self->*Field).has_value()) {
      return false;
    }
    *getOut = *(self->*Field);
    return true;
  }
  const auto* value = std::get_if<float>(setIn);
  if (value == nullptr) {
    return false;
  }
  self->*Field = *value;
  return true;
}

template <typename T, auto Field>
static bool AccessOptionalColor(Node* node, KeyValue* getOut, const KeyValue* setIn) {
  auto* self = static_cast<T*>(node);
  if (getOut == nullptr && setIn == nullptr) {
    self->*Field = Default<T>().*Field;
    return true;
  }
  if (getOut != nullptr) {
    if (!(self->*Field).has_value()) {
      return false;
    }
    *getOut = *(self->*Field);
    return true;
  }
  const auto* value = std::get_if<Color>(setIn);
  if (value == nullptr) {
    return false;
  }
  self->*Field = *value;
  return true;
}

// Enum access: enums are carried as their string name (matching the PAGX XML attribute values).
// The to/from/isValid converters are the same StringParser functions used by importer and exporter.
template <typename T, typename E, auto Field, std::string (*ToString)(E),
          E (*FromString)(const std::string&), bool (*IsValid)(const std::string&)>
static bool AccessEnum(Node* node, KeyValue* getOut, const KeyValue* setIn) {
  auto* self = static_cast<T*>(node);
  if (getOut == nullptr && setIn == nullptr) {
    self->*Field = Default<T>().*Field;
    return true;
  }
  if (getOut != nullptr) {
    *getOut = ToString(self->*Field);
    return true;
  }
  const auto* value = std::get_if<std::string>(setIn);
  if (value == nullptr || !IsValid(*value)) {
    return false;
  }
  self->*Field = FromString(*value);
  return true;
}

template <typename E, E (*FromString)(const std::string&), bool (*IsValid)(const std::string&)>
static bool ConvertEnumToRuntime(const KeyValue& value, KeyValue* out) {
  const auto* text = std::get_if<std::string>(&value);
  if (text == nullptr || !IsValid(*text) || out == nullptr) {
    return false;
  }
  *out = static_cast<int>(FromString(*text));
  return true;
}

template <typename E, std::string (*ToString)(E)>
static bool IsRuntimeEnumValueValid(const KeyValue& value) {
  const auto* number = std::get_if<int>(&value);
  return number != nullptr && !ToString(static_cast<E>(*number)).empty();
}

// These generators keep author and runtime types alongside the existing member accessors.
#define FIELD_TYPED(name, cls, access, valueType) \
  { name, cls, access, ChannelValueType::valueType, ChannelValueType::valueType }
#define FIELD_FLOAT(T, name, member, cls) \
  FIELD_TYPED(name, cls, (&AccessFloat<T, &T::member>), Float)
#define FIELD_SKEW(T, name, member, cls) \
  FIELD_TYPED(name, cls, (&AccessSkewAngle<T, &T::member>), Float)
#define FIELD_PERSPECTIVE(T, name, member, cls) \
  FIELD_TYPED(name, cls, (&AccessPerspectiveDistance<T, &T::member>), Float)
#define FIELD_BOOL(T, name, member, cls) FIELD_TYPED(name, cls, (&AccessBool<T, &T::member>), Bool)
#define FIELD_INT(T, name, member, cls) FIELD_TYPED(name, cls, (&AccessInt<T, &T::member>), Int)
#define FIELD_STRING(T, name, member, cls) \
  FIELD_TYPED(name, cls, (&AccessString<T, &T::member>), String)
#define FIELD_COLOR(T, name, member, cls) \
  FIELD_TYPED(name, cls, (&AccessColor<T, &T::member>), Color)
#define FIELD_MATRIX(T, name, member, cls) \
  FIELD_TYPED(name, cls, (&AccessMatrix<T, &T::member>), Matrix)
#define FIELD_MATRIX3D(T, name, member, cls) \
  FIELD_TYPED(name, cls, (&AccessMatrix3D<T, &T::member>), Matrix3D)
#define FIELD_POINT_X(T, name, member, cls) \
  FIELD_TYPED(name, cls, (&AccessPointAxis<T, &T::member, true>), Float)
#define FIELD_POINT_Y(T, name, member, cls) \
  FIELD_TYPED(name, cls, (&AccessPointAxis<T, &T::member, false>), Float)
#define FIELD_SIZE_W(T, name, member, cls) \
  FIELD_TYPED(name, cls, (&AccessSizeAxis<T, &T::member, true>), Float)
#define FIELD_SIZE_H(T, name, member, cls) \
  FIELD_TYPED(name, cls, (&AccessSizeAxis<T, &T::member, false>), Float)
#define FIELD_TEXTURE_FLOAT(name, member, component, cls) \
  FIELD_TYPED(name, cls, (&AccessTextureFilterParam<&TextureFilter::member, component>), Float)
#define FIELD_PADDING_L(T, name, member, cls) \
  FIELD_TYPED(name, cls, (&AccessPaddingComp<T, &T::member, 0>), Float)
#define FIELD_PADDING_T(T, name, member, cls) \
  FIELD_TYPED(name, cls, (&AccessPaddingComp<T, &T::member, 1>), Float)
#define FIELD_PADDING_R(T, name, member, cls) \
  FIELD_TYPED(name, cls, (&AccessPaddingComp<T, &T::member, 2>), Float)
#define FIELD_PADDING_B(T, name, member, cls) \
  FIELD_TYPED(name, cls, (&AccessPaddingComp<T, &T::member, 3>), Float)
#define FIELD_OPT_FLOAT(T, name, member, cls) \
  FIELD_TYPED(name, cls, (&AccessOptionalFloat<T, &T::member>), Float)
#define FIELD_OPT_COLOR(T, name, member, cls) \
  FIELD_TYPED(name, cls, (&AccessOptionalColor<T, &T::member>), Color)
// The width/height dimension channels and their percent siblings. Both accessors cross-clear the
// two members (see AccessDimensionAxis), so writing one clears the other: a stale percent would
// keep overriding a freshly written absolute value, and vice versa.
#define FIELD_DIMENSION(T, name, cls, WidthAxis) \
  FIELD_TYPED(name, cls, (&AccessDimensionAxis<T, WidthAxis, false>), Float)
#define FIELD_PERCENT(T, name, cls, WidthAxis) \
  FIELD_TYPED(name, cls, (&AccessDimensionAxis<T, WidthAxis, true>), Float)
#define FIELD_ENUM(T, name, member, cls, E)                                                   \
  {                                                                                           \
    name, cls, &AccessEnum<T, E, &T::member, E##ToString, E##FromString, IsValid##E##String>, \
        ChannelValueType::String, ChannelValueType::Int,                                      \
        &ConvertEnumToRuntime<E, E##FromString, IsValid##E##String>,                          \
        &IsRuntimeEnumValueValid<E, E##ToString>                                              \
  }

// The shared LayoutNode constraint fields (layout inputs) appended to every LayoutNode-derived type.
// T must derive from LayoutNode so the member pointers resolve through the base subobject.
template <typename T>
static void AppendLayoutNodeFields(std::vector<ChannelDef>& table) {
  std::vector<ChannelDef> shared = {
      FIELD_DIMENSION(T, "width", Layout, true),
      FIELD_DIMENSION(T, "height", Layout, false),
      FIELD_PERCENT(T, "percentWidth", Layout, true),
      FIELD_PERCENT(T, "percentHeight", Layout, false),
      FIELD_FLOAT(T, "left", left, Layout),
      FIELD_FLOAT(T, "right", right, Layout),
      FIELD_FLOAT(T, "top", top, Layout),
      FIELD_FLOAT(T, "bottom", bottom, Layout),
      FIELD_FLOAT(T, "centerX", centerX, Layout),
      FIELD_FLOAT(T, "centerY", centerY, Layout),
  };
  table.insert(table.end(), shared.begin(), shared.end());
}

static std::vector<ChannelDef> BuildLayerFields() {
  std::vector<ChannelDef> table = {
      FIELD_STRING(Layer, "name", name, NoFlags),
      FIELD_BOOL(Layer, "visible", visible, Anim),
      FIELD_FLOAT(Layer, "alpha", alpha, Anim),
      FIELD_ENUM(Layer, "blendMode", blendMode, Anim, BlendMode),
      FIELD_FLOAT(Layer, "x", x, AnimLayout),
      FIELD_FLOAT(Layer, "y", y, AnimLayout),
      FIELD_FLOAT(Layer, "z", z, Anim),
      FIELD_FLOAT(Layer, "rotation.x", rotationX, Anim),
      FIELD_FLOAT(Layer, "rotation.y", rotationY, Anim),
      FIELD_FLOAT(Layer, "rotation.z", rotationZ, Anim),
      FIELD_FLOAT(Layer, "scale.x", scaleX, Anim),
      FIELD_FLOAT(Layer, "scale.y", scaleY, Anim),
      FIELD_FLOAT(Layer, "scale.z", scaleZ, Anim),
      FIELD_SKEW(Layer, "skew.x", skewX, Anim),
      FIELD_SKEW(Layer, "skew.y", skewY, Anim),
      FIELD_PERSPECTIVE(Layer, "perspective", perspective, Anim),
      FIELD_MATRIX(Layer, "matrix", matrix, Anim),
      FIELD_MATRIX3D(Layer, "matrix3D", matrix3D, Anim),
      FIELD_POINT_X(Layer, "anchor.x", anchor, Anim),
      FIELD_POINT_Y(Layer, "anchor.y", anchor, Anim),
      FIELD_FLOAT(Layer, "anchor.z", anchorZ, Anim),
      FIELD_BOOL(Layer, "preserve3D", preserve3D, NoFlags),
      FIELD_BOOL(Layer, "antiAlias", antiAlias, NoFlags),
      FIELD_BOOL(Layer, "groupOpacity", groupOpacity, NoFlags),
      FIELD_BOOL(Layer, "passThroughBackground", passThroughBackground, NoFlags),
      FIELD_BOOL(Layer, "clipToBounds", clipToBounds, Layout),
      FIELD_ENUM(Layer, "maskType", maskType, NoFlags, MaskType),
      FIELD_ENUM(Layer, "layout", layout, Layout, LayoutMode),
      FIELD_FLOAT(Layer, "gap", gap, Layout),
      FIELD_FLOAT(Layer, "flex", flex, Layout),
      FIELD_ENUM(Layer, "alignment", alignment, Layout, Alignment),
      FIELD_ENUM(Layer, "arrangement", arrangement, Layout, Arrangement),
      FIELD_BOOL(Layer, "includeInLayout", includeInLayout, Layout),
      FIELD_PADDING_L(Layer, "padding.left", padding, Layout),
      FIELD_PADDING_T(Layer, "padding.top", padding, Layout),
      FIELD_PADDING_R(Layer, "padding.right", padding, Layout),
      FIELD_PADDING_B(Layer, "padding.bottom", padding, Layout),
  };
  AppendLayoutNodeFields<Layer>(table);
  return table;
}

static std::vector<ChannelDef> BuildRectangleFields() {
  std::vector<ChannelDef> table = {
      FIELD_POINT_X(Rectangle, "position.x", position, AnimLayout),
      FIELD_POINT_Y(Rectangle, "position.y", position, AnimLayout),
      FIELD_SIZE_W(Rectangle, "size.width", size, AnimLayout),
      FIELD_SIZE_H(Rectangle, "size.height", size, AnimLayout),
      FIELD_FLOAT(Rectangle, "roundness", roundness, Anim),
      FIELD_BOOL(Rectangle, "reversed", reversed, NoFlags),
  };
  AppendLayoutNodeFields<Rectangle>(table);
  return table;
}

static std::vector<ChannelDef> BuildEllipseFields() {
  std::vector<ChannelDef> table = {
      FIELD_POINT_X(Ellipse, "position.x", position, AnimLayout),
      FIELD_POINT_Y(Ellipse, "position.y", position, AnimLayout),
      FIELD_SIZE_W(Ellipse, "size.width", size, AnimLayout),
      FIELD_SIZE_H(Ellipse, "size.height", size, AnimLayout),
      FIELD_BOOL(Ellipse, "reversed", reversed, NoFlags),
  };
  AppendLayoutNodeFields<Ellipse>(table);
  return table;
}

static std::vector<ChannelDef> BuildPolystarFields() {
  std::vector<ChannelDef> table = {
      FIELD_POINT_X(Polystar, "position.x", position, AnimLayout),
      FIELD_POINT_Y(Polystar, "position.y", position, AnimLayout),
      FIELD_ENUM(Polystar, "type", type, Layout, PolystarType),
      FIELD_FLOAT(Polystar, "pointCount", pointCount, AnimLayout),
      FIELD_FLOAT(Polystar, "outerRadius", outerRadius, AnimLayout),
      FIELD_FLOAT(Polystar, "innerRadius", innerRadius, AnimLayout),
      FIELD_FLOAT(Polystar, "rotation", rotation, AnimLayout),
      FIELD_FLOAT(Polystar, "outerRoundness", outerRoundness, Anim),
      FIELD_FLOAT(Polystar, "innerRoundness", innerRoundness, Anim),
      FIELD_BOOL(Polystar, "reversed", reversed, NoFlags),
  };
  AppendLayoutNodeFields<Polystar>(table);
  return table;
}

static std::vector<ChannelDef> BuildPathFields() {
  std::vector<ChannelDef> table = {
      FIELD_POINT_X(Path, "position.x", position, Layout),
      FIELD_POINT_Y(Path, "position.y", position, Layout),
      FIELD_BOOL(Path, "reversed", reversed, NoFlags),
  };
  AppendLayoutNodeFields<Path>(table);
  return table;
}

static std::vector<ChannelDef> BuildTextFields() {
  std::vector<ChannelDef> table = {
      // text-shaping channels carry a runtime writer (TextHolder) so animation/viewmodel can drive
      // them in place; they also require a reshape (layout-equivalent) to take effect, hence
      // AnimLayout. textAnchor / baseline have no writer (container-level params, not per-Text
      // overrides) and stay Layout.
      FIELD_STRING(Text, "text", text, AnimLayout),
      FIELD_POINT_X(Text, "x", position, AnimLayout),
      FIELD_POINT_Y(Text, "y", position, AnimLayout),
      FIELD_STRING(Text, "fontFamily", fontFamily, AnimLayout),
      FIELD_STRING(Text, "fontStyle", fontStyle, AnimLayout),
      FIELD_FLOAT(Text, "fontSize", fontSize, AnimLayout),
      FIELD_FLOAT(Text, "letterSpacing", letterSpacing, AnimLayout),
      FIELD_BOOL(Text, "fauxBold", fauxBold, AnimLayout),
      FIELD_BOOL(Text, "fauxItalic", fauxItalic, AnimLayout),
      FIELD_ENUM(Text, "textAnchor", textAnchor, Layout, TextAnchor),
      FIELD_ENUM(Text, "baseline", baseline, Layout, TextBaseline),
  };
  AppendLayoutNodeFields<Text>(table);
  return table;
}

static std::vector<ChannelDef> BuildFillFields() {
  return {
      FIELD_TYPED("color", Anim, &AccessFillStrokeColor, Color),
      FIELD_FLOAT(Fill, "alpha", alpha, Anim),
      FIELD_ENUM(Fill, "blendMode", blendMode, NoFlags, BlendMode),
      FIELD_ENUM(Fill, "fillRule", fillRule, NoFlags, FillRule),
      FIELD_ENUM(Fill, "placement", placement, NoFlags, LayerPlacement),
  };
}

static std::vector<ChannelDef> BuildStrokeFields() {
  return {
      FIELD_TYPED("color", Anim, &AccessFillStrokeColor, Color),
      FIELD_FLOAT(Stroke, "width", width, Anim),
      FIELD_FLOAT(Stroke, "alpha", alpha, Anim),
      FIELD_ENUM(Stroke, "blendMode", blendMode, NoFlags, BlendMode),
      FIELD_ENUM(Stroke, "cap", cap, NoFlags, LineCap),
      FIELD_ENUM(Stroke, "join", join, NoFlags, LineJoin),
      FIELD_FLOAT(Stroke, "miterLimit", miterLimit, Anim),
      FIELD_FLOAT(Stroke, "dashOffset", dashOffset, Anim),
      FIELD_BOOL(Stroke, "dashAdaptive", dashAdaptive, NoFlags),
      FIELD_ENUM(Stroke, "align", align, NoFlags, StrokeAlign),
      FIELD_ENUM(Stroke, "placement", placement, NoFlags, LayerPlacement),
  };
}

static std::vector<ChannelDef> BuildTrimPathFields() {
  return {
      FIELD_FLOAT(TrimPath, "start", start, Anim),
      FIELD_FLOAT(TrimPath, "end", end, Anim),
      FIELD_FLOAT(TrimPath, "offset", offset, Anim),
      FIELD_ENUM(TrimPath, "type", type, NoFlags, TrimType),
  };
}

static std::vector<ChannelDef> BuildRoundCornerFields() {
  return {
      FIELD_FLOAT(RoundCorner, "radius", radius, Anim),
  };
}

static std::vector<ChannelDef> BuildMergePathFields() {
  return {
      FIELD_ENUM(MergePath, "mode", mode, NoFlags, MergePathMode),
  };
}

static std::vector<ChannelDef> BuildTextModifierFields() {
  return {
      FIELD_POINT_X(TextModifier, "anchor.x", anchor, Anim),
      FIELD_POINT_Y(TextModifier, "anchor.y", anchor, Anim),
      FIELD_POINT_X(TextModifier, "position.x", position, Anim),
      FIELD_POINT_Y(TextModifier, "position.y", position, Anim),
      FIELD_FLOAT(TextModifier, "rotation", rotation, Anim),
      FIELD_POINT_X(TextModifier, "scale.x", scale, Anim),
      FIELD_POINT_Y(TextModifier, "scale.y", scale, Anim),
      FIELD_FLOAT(TextModifier, "skew", skew, Anim),
      FIELD_FLOAT(TextModifier, "skewAxis", skewAxis, Anim),
      FIELD_FLOAT(TextModifier, "alpha", alpha, Anim),
      FIELD_OPT_COLOR(TextModifier, "fillColor", fillColor, Anim),
      FIELD_OPT_COLOR(TextModifier, "strokeColor", strokeColor, Anim),
      FIELD_OPT_FLOAT(TextModifier, "strokeWidth", strokeWidth, Anim),
  };
}

static std::vector<ChannelDef> BuildTextPathFields() {
  std::vector<ChannelDef> table = {
      FIELD_POINT_X(TextPath, "baselineOrigin.x", baselineOrigin, Layout),
      FIELD_POINT_Y(TextPath, "baselineOrigin.y", baselineOrigin, Layout),
      FIELD_FLOAT(TextPath, "baselineAngle", baselineAngle, Layout),
      FIELD_FLOAT(TextPath, "firstMargin", firstMargin, Layout),
      FIELD_FLOAT(TextPath, "lastMargin", lastMargin, Layout),
      FIELD_BOOL(TextPath, "perpendicular", perpendicular, Layout),
      FIELD_BOOL(TextPath, "reversed", reversed, NoFlags),
      FIELD_BOOL(TextPath, "forceAlignment", forceAlignment, Layout),
  };
  AppendLayoutNodeFields<TextPath>(table);
  return table;
}

// Shared Group transform/layout fields, also used by TextBox which derives from Group.
template <typename T>
static void AppendGroupCommonFields(std::vector<ChannelDef>& table) {
  std::vector<ChannelDef> shared = {
      FIELD_POINT_X(T, "anchor.x", anchor, Anim),
      FIELD_POINT_Y(T, "anchor.y", anchor, Anim),
      FIELD_POINT_X(T, "position.x", position, AnimLayout),
      FIELD_POINT_Y(T, "position.y", position, AnimLayout),
      FIELD_FLOAT(T, "rotation", rotation, Anim),
      FIELD_POINT_X(T, "scale.x", scale, Anim),
      FIELD_POINT_Y(T, "scale.y", scale, Anim),
      FIELD_FLOAT(T, "skew", skew, Anim),
      FIELD_FLOAT(T, "skewAxis", skewAxis, Anim),
      FIELD_FLOAT(T, "alpha", alpha, Anim),
      FIELD_PADDING_L(T, "padding.left", padding, Layout),
      FIELD_PADDING_T(T, "padding.top", padding, Layout),
      FIELD_PADDING_R(T, "padding.right", padding, Layout),
      FIELD_PADDING_B(T, "padding.bottom", padding, Layout),
  };
  table.insert(table.end(), shared.begin(), shared.end());
  AppendLayoutNodeFields<T>(table);
}

static std::vector<ChannelDef> BuildGroupFields() {
  std::vector<ChannelDef> table = {};
  AppendGroupCommonFields<Group>(table);
  return table;
}

static std::vector<ChannelDef> BuildTextBoxFields() {
  std::vector<ChannelDef> table = {
      FIELD_ENUM(TextBox, "textAlign", textAlign, Layout, TextAlign),
      FIELD_ENUM(TextBox, "paragraphAlign", paragraphAlign, Layout, ParagraphAlign),
      FIELD_ENUM(TextBox, "writingMode", writingMode, Layout, WritingMode),
      FIELD_FLOAT(TextBox, "lineHeight", lineHeight, Layout),
      FIELD_BOOL(TextBox, "wordWrap", wordWrap, Layout),
      FIELD_ENUM(TextBox, "overflow", overflow, Layout, Overflow),
  };
  AppendGroupCommonFields<TextBox>(table);
  return table;
}

static std::vector<ChannelDef> BuildRepeaterFields() {
  return {
      FIELD_FLOAT(Repeater, "copies", copies, Anim),
      FIELD_FLOAT(Repeater, "offset", offset, Anim),
      FIELD_ENUM(Repeater, "order", order, NoFlags, RepeaterOrder),
      FIELD_POINT_X(Repeater, "anchor.x", anchor, Anim),
      FIELD_POINT_Y(Repeater, "anchor.y", anchor, Anim),
      FIELD_POINT_X(Repeater, "position.x", position, Anim),
      FIELD_POINT_Y(Repeater, "position.y", position, Anim),
      FIELD_FLOAT(Repeater, "rotation", rotation, Anim),
      FIELD_POINT_X(Repeater, "scale.x", scale, Anim),
      FIELD_POINT_Y(Repeater, "scale.y", scale, Anim),
      FIELD_FLOAT(Repeater, "startAlpha", startAlpha, Anim),
      FIELD_FLOAT(Repeater, "endAlpha", endAlpha, Anim),
  };
}

static std::vector<ChannelDef> BuildRangeSelectorFields() {
  return {
      FIELD_FLOAT(RangeSelector, "start", start, Anim),
      FIELD_FLOAT(RangeSelector, "end", end, Anim),
      FIELD_FLOAT(RangeSelector, "offset", offset, Anim),
      FIELD_ENUM(RangeSelector, "unit", unit, NoFlags, SelectorUnit),
      FIELD_ENUM(RangeSelector, "shape", shape, NoFlags, SelectorShape),
      FIELD_FLOAT(RangeSelector, "easeIn", easeIn, Anim),
      FIELD_FLOAT(RangeSelector, "easeOut", easeOut, Anim),
      FIELD_ENUM(RangeSelector, "mode", mode, NoFlags, SelectorMode),
      FIELD_FLOAT(RangeSelector, "weight", weight, Anim),
      FIELD_BOOL(RangeSelector, "randomOrder", randomOrder, NoFlags),
      FIELD_INT(RangeSelector, "randomSeed", randomSeed, NoFlags),
  };
}

static std::vector<ChannelDef> BuildSolidColorFields() {
  return {
      FIELD_COLOR(SolidColor, "color", color, Anim),
  };
}

static std::vector<ChannelDef> BuildLinearGradientFields() {
  return {
      FIELD_POINT_X(LinearGradient, "startPoint.x", startPoint, Anim),
      FIELD_POINT_Y(LinearGradient, "startPoint.y", startPoint, Anim),
      FIELD_POINT_X(LinearGradient, "endPoint.x", endPoint, Anim),
      FIELD_POINT_Y(LinearGradient, "endPoint.y", endPoint, Anim),
      FIELD_BOOL(LinearGradient, "fitsToGeometry", fitsToGeometry, NoFlags),
  };
}

static std::vector<ChannelDef> BuildRadialGradientFields() {
  return {
      FIELD_POINT_X(RadialGradient, "center.x", center, Anim),
      FIELD_POINT_Y(RadialGradient, "center.y", center, Anim),
      FIELD_FLOAT(RadialGradient, "radius", radius, Anim),
      FIELD_BOOL(RadialGradient, "fitsToGeometry", fitsToGeometry, NoFlags),
  };
}

static std::vector<ChannelDef> BuildConicGradientFields() {
  return {
      FIELD_POINT_X(ConicGradient, "center.x", center, Anim),
      FIELD_POINT_Y(ConicGradient, "center.y", center, Anim),
      FIELD_FLOAT(ConicGradient, "startAngle", startAngle, Anim),
      FIELD_FLOAT(ConicGradient, "endAngle", endAngle, Anim),
      FIELD_BOOL(ConicGradient, "fitsToGeometry", fitsToGeometry, NoFlags),
  };
}

static std::vector<ChannelDef> BuildDiamondGradientFields() {
  return {
      FIELD_POINT_X(DiamondGradient, "center.x", center, Anim),
      FIELD_POINT_Y(DiamondGradient, "center.y", center, Anim),
      FIELD_FLOAT(DiamondGradient, "radius", radius, Anim),
      FIELD_BOOL(DiamondGradient, "fitsToGeometry", fitsToGeometry, NoFlags),
  };
}

static std::vector<ChannelDef> BuildColorStopFields() {
  return {
      FIELD_FLOAT(ColorStop, "offset", offset, Anim),
      FIELD_COLOR(ColorStop, "color", color, Anim),
  };
}

static std::vector<ChannelDef> BuildImagePatternFields() {
  return {
      FIELD_ENUM(ImagePattern, "tileModeX", tileModeX, NoFlags, TileMode),
      FIELD_ENUM(ImagePattern, "tileModeY", tileModeY, NoFlags, TileMode),
      FIELD_ENUM(ImagePattern, "filterMode", filterMode, NoFlags, FilterMode),
      FIELD_ENUM(ImagePattern, "mipmapMode", mipmapMode, NoFlags, MipmapMode),
      FIELD_ENUM(ImagePattern, "scaleMode", scaleMode, NoFlags, ScaleMode),
  };
}

static std::vector<ChannelDef> BuildDropShadowStyleFields() {
  return {
      FIELD_ENUM(DropShadowStyle, "blendMode", blendMode, NoFlags, BlendMode),
      FIELD_BOOL(DropShadowStyle, "excludeChildEffects", excludeChildEffects, NoFlags),
      FIELD_FLOAT(DropShadowStyle, "offsetX", offsetX, Anim),
      FIELD_FLOAT(DropShadowStyle, "offsetY", offsetY, Anim),
      FIELD_FLOAT(DropShadowStyle, "blurX", blurX, Anim),
      FIELD_FLOAT(DropShadowStyle, "blurY", blurY, Anim),
      FIELD_FLOAT(DropShadowStyle, "spread", spread, Anim),
      FIELD_COLOR(DropShadowStyle, "color", color, Anim),
      FIELD_BOOL(DropShadowStyle, "showBehindLayer", showBehindLayer, Anim),
  };
}

static std::vector<ChannelDef> BuildInnerShadowStyleFields() {
  return {
      FIELD_ENUM(InnerShadowStyle, "blendMode", blendMode, NoFlags, BlendMode),
      FIELD_BOOL(InnerShadowStyle, "excludeChildEffects", excludeChildEffects, NoFlags),
      FIELD_FLOAT(InnerShadowStyle, "offsetX", offsetX, Anim),
      FIELD_FLOAT(InnerShadowStyle, "offsetY", offsetY, Anim),
      FIELD_FLOAT(InnerShadowStyle, "blurX", blurX, Anim),
      FIELD_FLOAT(InnerShadowStyle, "blurY", blurY, Anim),
      FIELD_FLOAT(InnerShadowStyle, "spread", spread, Anim),
      FIELD_COLOR(InnerShadowStyle, "color", color, Anim),
  };
}

static std::vector<ChannelDef> BuildBackgroundBlurStyleFields() {
  return {
      FIELD_ENUM(BackgroundBlurStyle, "blendMode", blendMode, NoFlags, BlendMode),
      FIELD_BOOL(BackgroundBlurStyle, "excludeChildEffects", excludeChildEffects, NoFlags),
      FIELD_FLOAT(BackgroundBlurStyle, "blurX", blurX, Anim),
      FIELD_FLOAT(BackgroundBlurStyle, "blurY", blurY, Anim),
      FIELD_ENUM(BackgroundBlurStyle, "tileMode", tileMode, NoFlags, TileMode),
  };
}

static std::vector<ChannelDef> BuildGlassStyleFields() {
  return {
      FIELD_ENUM(GlassStyle, "blendMode", blendMode, NoFlags, BlendMode),
      FIELD_BOOL(GlassStyle, "excludeChildEffects", excludeChildEffects, NoFlags),
      FIELD_FLOAT(GlassStyle, "refraction", refraction, Anim),
      FIELD_FLOAT(GlassStyle, "depth", depth, Anim),
      FIELD_FLOAT(GlassStyle, "frost", frost, Anim),
      FIELD_FLOAT(GlassStyle, "dispersion", dispersion, Anim),
      FIELD_FLOAT(GlassStyle, "splay", splay, Anim),
      FIELD_FLOAT(GlassStyle, "lightAngle", lightAngle, Anim),
      FIELD_FLOAT(GlassStyle, "lightIntensity", lightIntensity, Anim),
  };
}

// The animatable set mirrors LayerBuilder::bindNoiseStyleChannels: the grain parameters are always
// bound, while the colors and opacity are bound per mode. This table is mode-independent because it
// declares which fields can carry a channel; the renderer decides which ones resolve at runtime, so
// a field belonging to another mode has no runtime writer. That exemption is asserted explicitly
// (both halves) by PAGXTest.AnimatableChannelsHaveWriters.
static std::vector<ChannelDef> BuildNoiseStyleFields() {
  return {
      FIELD_ENUM(NoiseStyle, "blendMode", blendMode, NoFlags, BlendMode),
      FIELD_BOOL(NoiseStyle, "excludeChildEffects", excludeChildEffects, NoFlags),
      FIELD_ENUM(NoiseStyle, "mode", mode, NoFlags, NoiseMode),
      FIELD_FLOAT(NoiseStyle, "size", size, Anim),
      FIELD_FLOAT(NoiseStyle, "density", density, Anim),
      FIELD_FLOAT(NoiseStyle, "seed", seed, Anim),
      FIELD_COLOR(NoiseStyle, "color", color, Anim),
      FIELD_COLOR(NoiseStyle, "firstColor", firstColor, Anim),
      FIELD_COLOR(NoiseStyle, "secondColor", secondColor, Anim),
      FIELD_FLOAT(NoiseStyle, "opacity", opacity, Anim),
  };
}

static std::vector<ChannelDef> BuildBlurFilterFields() {
  return {
      FIELD_FLOAT(BlurFilter, "blurX", blurX, Anim),
      FIELD_FLOAT(BlurFilter, "blurY", blurY, Anim),
      FIELD_ENUM(BlurFilter, "tileMode", tileMode, NoFlags, TileMode),
  };
}

static std::vector<ChannelDef> BuildDropShadowFilterFields() {
  return {
      FIELD_FLOAT(DropShadowFilter, "offsetX", offsetX, Anim),
      FIELD_FLOAT(DropShadowFilter, "offsetY", offsetY, Anim),
      FIELD_FLOAT(DropShadowFilter, "blurX", blurX, Anim),
      FIELD_FLOAT(DropShadowFilter, "blurY", blurY, Anim),
      FIELD_COLOR(DropShadowFilter, "color", color, Anim),
      FIELD_BOOL(DropShadowFilter, "shadowOnly", shadowOnly, Anim),
  };
}

static std::vector<ChannelDef> BuildInnerShadowFilterFields() {
  return {
      FIELD_FLOAT(InnerShadowFilter, "offsetX", offsetX, Anim),
      FIELD_FLOAT(InnerShadowFilter, "offsetY", offsetY, Anim),
      FIELD_FLOAT(InnerShadowFilter, "blurX", blurX, Anim),
      FIELD_FLOAT(InnerShadowFilter, "blurY", blurY, Anim),
      FIELD_COLOR(InnerShadowFilter, "color", color, Anim),
      FIELD_BOOL(InnerShadowFilter, "shadowOnly", shadowOnly, Anim),
  };
}

static std::vector<ChannelDef> BuildBlendFilterFields() {
  return {
      FIELD_COLOR(BlendFilter, "color", color, Anim),
      FIELD_ENUM(BlendFilter, "blendMode", blendMode, NoFlags, BlendMode),
  };
}

// NoiseFilter carries the same noise parameters as NoiseStyle but declares its own blendMode and has
// no excludeChildEffects, so the two tables cannot be shared. The mode-dependent binding of the
// color and opacity channels matches NoiseStyle (see BuildNoiseStyleFields).
static std::vector<ChannelDef> BuildNoiseFilterFields() {
  return {
      FIELD_ENUM(NoiseFilter, "mode", mode, NoFlags, NoiseMode),
      FIELD_FLOAT(NoiseFilter, "size", size, Anim),
      FIELD_FLOAT(NoiseFilter, "density", density, Anim),
      FIELD_FLOAT(NoiseFilter, "seed", seed, Anim),
      FIELD_ENUM(NoiseFilter, "blendMode", blendMode, NoFlags, BlendMode),
      FIELD_COLOR(NoiseFilter, "color", color, Anim),
      FIELD_COLOR(NoiseFilter, "firstColor", firstColor, Anim),
      FIELD_COLOR(NoiseFilter, "secondColor", secondColor, Anim),
      FIELD_FLOAT(NoiseFilter, "opacity", opacity, Anim),
  };
}

static std::vector<ChannelDef> BuildTextureFilterFields() {
  return {
      FIELD_TEXTURE_FLOAT("sizeX", sizeX, 0, Anim),
      FIELD_TEXTURE_FLOAT("sizeY", sizeY, 1, Anim),
      FIELD_TEXTURE_FLOAT("radius", radius, 2, Anim),
  };
}

const std::vector<ChannelDef>& ChannelsFor(NodeType type) {
  static const std::vector<ChannelDef> empty = {};
  // Each table is built once on first use. Static locals keep the member-pointer-generated access
  // functions and channel rows alive for the process lifetime.
  switch (type) {
    case NodeType::Layer: {
      static const std::vector<ChannelDef> table = BuildLayerFields();
      return table;
    }
    case NodeType::Rectangle: {
      static const std::vector<ChannelDef> table = BuildRectangleFields();
      return table;
    }
    case NodeType::Ellipse: {
      static const std::vector<ChannelDef> table = BuildEllipseFields();
      return table;
    }
    case NodeType::Polystar: {
      static const std::vector<ChannelDef> table = BuildPolystarFields();
      return table;
    }
    case NodeType::Path: {
      static const std::vector<ChannelDef> table = BuildPathFields();
      return table;
    }
    case NodeType::Text: {
      static const std::vector<ChannelDef> table = BuildTextFields();
      return table;
    }
    case NodeType::Fill: {
      static const std::vector<ChannelDef> table = BuildFillFields();
      return table;
    }
    case NodeType::Stroke: {
      static const std::vector<ChannelDef> table = BuildStrokeFields();
      return table;
    }
    case NodeType::TrimPath: {
      static const std::vector<ChannelDef> table = BuildTrimPathFields();
      return table;
    }
    case NodeType::RoundCorner: {
      static const std::vector<ChannelDef> table = BuildRoundCornerFields();
      return table;
    }
    case NodeType::MergePath: {
      static const std::vector<ChannelDef> table = BuildMergePathFields();
      return table;
    }
    case NodeType::TextModifier: {
      static const std::vector<ChannelDef> table = BuildTextModifierFields();
      return table;
    }
    case NodeType::TextPath: {
      static const std::vector<ChannelDef> table = BuildTextPathFields();
      return table;
    }
    case NodeType::TextBox: {
      static const std::vector<ChannelDef> table = BuildTextBoxFields();
      return table;
    }
    case NodeType::Group: {
      static const std::vector<ChannelDef> table = BuildGroupFields();
      return table;
    }
    case NodeType::Repeater: {
      static const std::vector<ChannelDef> table = BuildRepeaterFields();
      return table;
    }
    case NodeType::RangeSelector: {
      static const std::vector<ChannelDef> table = BuildRangeSelectorFields();
      return table;
    }
    case NodeType::SolidColor: {
      static const std::vector<ChannelDef> table = BuildSolidColorFields();
      return table;
    }
    case NodeType::LinearGradient: {
      static const std::vector<ChannelDef> table = BuildLinearGradientFields();
      return table;
    }
    case NodeType::RadialGradient: {
      static const std::vector<ChannelDef> table = BuildRadialGradientFields();
      return table;
    }
    case NodeType::ConicGradient: {
      static const std::vector<ChannelDef> table = BuildConicGradientFields();
      return table;
    }
    case NodeType::DiamondGradient: {
      static const std::vector<ChannelDef> table = BuildDiamondGradientFields();
      return table;
    }
    case NodeType::ColorStop: {
      static const std::vector<ChannelDef> table = BuildColorStopFields();
      return table;
    }
    case NodeType::ImagePattern: {
      static const std::vector<ChannelDef> table = BuildImagePatternFields();
      return table;
    }
    case NodeType::DropShadowStyle: {
      static const std::vector<ChannelDef> table = BuildDropShadowStyleFields();
      return table;
    }
    case NodeType::InnerShadowStyle: {
      static const std::vector<ChannelDef> table = BuildInnerShadowStyleFields();
      return table;
    }
    case NodeType::BackgroundBlurStyle: {
      static const std::vector<ChannelDef> table = BuildBackgroundBlurStyleFields();
      return table;
    }
    case NodeType::GlassStyle: {
      static const std::vector<ChannelDef> table = BuildGlassStyleFields();
      return table;
    }
    case NodeType::NoiseStyle: {
      static const std::vector<ChannelDef> table = BuildNoiseStyleFields();
      return table;
    }
    case NodeType::BlurFilter: {
      static const std::vector<ChannelDef> table = BuildBlurFilterFields();
      return table;
    }
    case NodeType::DropShadowFilter: {
      static const std::vector<ChannelDef> table = BuildDropShadowFilterFields();
      return table;
    }
    case NodeType::InnerShadowFilter: {
      static const std::vector<ChannelDef> table = BuildInnerShadowFilterFields();
      return table;
    }
    case NodeType::BlendFilter: {
      static const std::vector<ChannelDef> table = BuildBlendFilterFields();
      return table;
    }
    case NodeType::NoiseFilter: {
      static const std::vector<ChannelDef> table = BuildNoiseFilterFields();
      return table;
    }
    case NodeType::TextureFilter: {
      static const std::vector<ChannelDef> table = BuildTextureFilterFields();
      return table;
    }
    default:
      return empty;
  }
}

// Builds the per-type channel lookup map from the vector, keyed by string_view referencing the
// ChannelDef's channel const char*. The literal strings have static storage duration so the
// string_view keys remain valid for the program lifetime.
static std::unordered_map<std::string_view, const ChannelDef*> BuildChannelIndex(
    const std::vector<ChannelDef>& table) {
  std::unordered_map<std::string_view, const ChannelDef*> index = {};
  index.reserve(table.size());
  for (const auto& field : table) {
    index.emplace(std::string_view(field.channel), &field);
  }
  return index;
}

// Returns the per-type O(1) lookup index over ChannelsFor(type). The index is a process-wide cache
// keyed by &table: each type's vector address maps to its built-once
// unordered_map<string_view, const ChannelDef*>. Parsing and per-frame playback both query the
// table from their own threads, so the first-call insert races with readers unless the cache is
// guarded; entries are never erased and inner maps keep a stable address, so a reference obtained
// under the lock stays valid afterwards. Underlying ChannelDef::channel pointers are static
// const char* literals, so string_view keys outlive any caller.
static const std::unordered_map<std::string_view, const ChannelDef*>& ChannelIndexFor(
    NodeType type) {
  using ChannelIndex = std::unordered_map<std::string_view, const ChannelDef*>;
  const auto& table = ChannelsFor(type);
  static std::unordered_map<const std::vector<ChannelDef>*, std::unique_ptr<ChannelIndex>> cache =
      {};
  static std::shared_mutex cacheMutex = {};
  {
    std::shared_lock<std::shared_mutex> lock(cacheMutex);
    auto found = cache.find(&table);
    if (found != cache.end()) {
      return *found->second;
    }
  }
  std::unique_lock<std::shared_mutex> lock(cacheMutex);
  auto it = cache.find(&table);
  if (it == cache.end()) {
    auto index = std::unique_ptr<ChannelIndex>(new ChannelIndex(BuildChannelIndex(table)));
    it = cache.emplace(&table, std::move(index)).first;
  }
  return *it->second;
}

const ChannelDef* FindChannelDef(NodeType type, const std::string& channel) {
  const auto& index = ChannelIndexFor(type);
  auto found = index.find(std::string_view(channel));
  return found != index.end() ? found->second : nullptr;
}

const ChannelDef* FindAnimationChannelDef(NodeType type, const std::string& channel) {
  const auto* field = FindChannelDef(type, channel);
  if (field != nullptr) {
    return field;
  }
  if (type == NodeType::ImagePattern && channel == "image") {
    static const ChannelDef image = {"image", Anim, nullptr, ChannelValueType::ImageRef,
                                     ChannelValueType::PAGImage};
    return &image;
  }
  return nullptr;
}

bool ParsePathPointChannel(const std::string& channel, size_t* index, bool* isX) {
  if (index == nullptr || isX == nullptr || channel.rfind("point", 0) != 0) {
    return false;
  }
  auto dot = channel.rfind('.');
  if (dot == std::string::npos || dot <= 5 || channel.size() - dot != 2) {
    return false;
  }
  char axis = channel[dot + 1];
  if (axis != 'x' && axis != 'y') {
    return false;
  }
  size_t value = 0;
  for (size_t i = 5; i < dot; ++i) {
    char c = channel[i];
    if (c < '0' || c > '9') {
      return false;
    }
    auto digit = static_cast<size_t>(c - '0');
    if (value > (std::numeric_limits<size_t>::max() - digit) / 10) {
      return false;
    }
    value = value * 10 + digit;
  }
  *index = value;
  *isX = axis == 'x';
  return true;
}

bool IsValidPathPointChannel(const Node* node, const std::string& channel) {
  size_t index = 0;
  bool isX = false;
  if (node == nullptr || node->nodeType() != NodeType::Path ||
      !ParsePathPointChannel(channel, &index, &isX)) {
    return false;
  }
  const auto* data = static_cast<const Path*>(node)->data;
  if (data == nullptr || index >= data->countPoints()) {
    return false;
  }
  size_t pointCount = 0;
  for (auto verb : data->verbs()) {
    switch (verb) {
      case PathVerb::Move:
      case PathVerb::Line:
      case PathVerb::Quad:
      case PathVerb::Cubic:
      case PathVerb::Close:
        break;
      default:
        return false;
    }
    auto count = static_cast<size_t>(PathData::PointsPerVerb(verb));
    if (count > data->countPoints() - pointCount) {
      return false;
    }
    pointCount += count;
  }
  return pointCount == data->countPoints();
}

static bool AnimationChannelFailure(std::string* reason, const std::string& message) {
  if (reason != nullptr) {
    *reason = message;
  }
  return false;
}

static bool IsValidNumericAnimationValue(const KeyValue& value) {
  if (const auto* number = std::get_if<float>(&value)) {
    return std::isfinite(*number);
  }
  if (const auto* color = std::get_if<Color>(&value)) {
    return std::isfinite(color->red) && std::isfinite(color->green) && std::isfinite(color->blue) &&
           std::isfinite(color->alpha);
  }
  if (const auto* matrix = std::get_if<Matrix>(&value)) {
    return IsFiniteMatrix(*matrix);
  }
  if (const auto* matrix = std::get_if<Matrix3D>(&value)) {
    return IsFiniteMatrix3D(*matrix);
  }
  return true;
}

static bool IsValidAnimationValue(const KeyValue& value, const ChannelDef* field) {
  if (!IsValidNumericAnimationValue(value)) {
    return false;
  }
  if (field == nullptr) {
    return true;
  }
  if (value.index() == static_cast<size_t>(field->runtimeType)) {
    return field->isRuntimeValueValid == nullptr || field->isRuntimeValueValid(value);
  }
  if (field->convertToRuntime == nullptr) {
    return true;
  }
  KeyValue runtimeValue = {};
  if (!field->convertToRuntime(value, &runtimeValue)) {
    return false;
  }
  return field->isRuntimeValueValid == nullptr || field->isRuntimeValueValid(runtimeValue);
}

static bool IsFiniteAnimationPoint(const Point& point) {
  return std::isfinite(point.x) && std::isfinite(point.y);
}

template <typename T>
static bool ValidateAnimationKeys(const Channel* channel, const ChannelDef* field,
                                  std::string* reason) {
  const auto* typed = static_cast<const TypedChannel<T>*>(channel);
  const auto& keys = typed->keyframes;
  for (size_t i = 0; i < keys.size(); ++i) {
    const auto& key = keys[i];
    auto prefix = "Key " + std::to_string(i) + ": ";
    if (i > 0 && key.time < keys[i - 1].time) {
      return AnimationChannelFailure(reason, prefix + "Key times must be nondecreasing.");
    }
    if (!IsValidAnimationValue(KeyValue{key.value}, field)) {
      return AnimationChannelFailure(reason,
                                     prefix + "Invalid typed value or non-finite numeric payload.");
    }
    if (!IsFiniteAnimationPoint(key.bezierOut) || !IsFiniteAnimationPoint(key.bezierIn)) {
      return AnimationChannelFailure(reason, prefix + "Bezier control points must be finite.");
    }
    switch (key.interpolation) {
      case KeyframeInterpolationType::None:
      case KeyframeInterpolationType::Linear:
      case KeyframeInterpolationType::Bezier:
      case KeyframeInterpolationType::Hold:
        break;
      default:
        return AnimationChannelFailure(reason, prefix + "Invalid interpolation type.");
    }
  }
  return true;
}

bool ValidateAnimationChannel(const Node* target, const Channel* channel, std::string* reason) {
  if (reason != nullptr) {
    reason->clear();
  }
  if (channel == nullptr || channel->name.empty()) {
    return AnimationChannelFailure(reason, "Animation channel requires a non-empty name.");
  }
  const auto* field =
      target == nullptr ? nullptr : FindAnimationChannelDef(target->nodeType(), channel->name);
  bool pointChannel = target != nullptr && target->nodeType() == NodeType::Path &&
                      channel->name.rfind("point", 0) == 0;
  if (pointChannel && !IsValidPathPointChannel(target, channel->name)) {
    return AnimationChannelFailure(reason,
                                   "Invalid path point coordinate or inconsistent path data.");
  }
  auto type = channel->valueType();
  if ((pointChannel && type != ChannelValueType::Float) ||
      (field != nullptr && type != field->authorType && type != field->runtimeType)) {
    return AnimationChannelFailure(reason, "Channel value type does not match its target schema.");
  }
  switch (type) {
    case ChannelValueType::Float:
      return ValidateAnimationKeys<float>(channel, field, reason);
    case ChannelValueType::Bool:
      return ValidateAnimationKeys<bool>(channel, field, reason);
    case ChannelValueType::Int:
      return ValidateAnimationKeys<int>(channel, field, reason);
    case ChannelValueType::String:
      return ValidateAnimationKeys<std::string>(channel, field, reason);
    case ChannelValueType::ImageRef:
      return ValidateAnimationKeys<ImageRef>(channel, field, reason);
    case ChannelValueType::Color:
      return ValidateAnimationKeys<Color>(channel, field, reason);
    case ChannelValueType::Matrix:
      return ValidateAnimationKeys<Matrix>(channel, field, reason);
    case ChannelValueType::Matrix3D:
      return ValidateAnimationKeys<Matrix3D>(channel, field, reason);
    case ChannelValueType::PAGImage:
      return AnimationChannelFailure(reason, "PAGImage is a runtime payload, not a keyframe type.");
  }
  return AnimationChannelFailure(reason, "Invalid channel value type.");
}

bool GetNodeChannel(const Node* node, const std::string& channel, KeyValue* out) {
  if (node == nullptr || out == nullptr) {
    return false;
  }
  const auto* field = FindChannelDef(node->nodeType(), channel);
  if (field == nullptr) {
    LOGE("GetNodeChannel: unhandled channel '%s' for node type %d.", channel.c_str(),
         static_cast<int>(node->nodeType()));
    return false;
  }
  // The read path never mutates the node; const_cast is safe because access only writes when setIn
  // is non-null, which it is not here.
  if (!field->access(const_cast<Node*>(node), out, nullptr)) {
    LOGE("GetNodeChannel: failed to read channel '%s' for node type %d.", channel.c_str(),
         static_cast<int>(node->nodeType()));
    return false;
  }
  return true;
}

bool SetNodeChannel(Node* node, const std::string& channel, const KeyValue& value) {
  if (node == nullptr) {
    return false;
  }
  const auto* field = FindChannelDef(node->nodeType(), channel);
  if (field == nullptr || !field->access(node, nullptr, &value)) {
    LOGE("SetNodeChannel: unhandled channel '%s' or value type mismatch for node type %d.",
         channel.c_str(), static_cast<int>(node->nodeType()));
    return false;
  }
  return true;
}

bool ResetNodeChannel(Node* node, const std::string& channel) {
  if (node == nullptr) {
    return false;
  }
  const auto* field = FindChannelDef(node->nodeType(), channel);
  if (field == nullptr || !field->access(node, nullptr, nullptr)) {
    LOGE("ResetNodeChannel: unhandled channel '%s' for node type %d.", channel.c_str(),
         static_cast<int>(node->nodeType()));
    return false;
  }
  return true;
}

bool IsAnimatableChannel(NodeType type, const std::string& channel) {
  const auto* field = FindChannelDef(type, channel);
  return field != nullptr && HasFlag(field->flags, ChannelFlags::Animatable);
}

bool RequiresLayout(NodeType type, const std::string& channel) {
  const auto* field = FindChannelDef(type, channel);
  return field != nullptr && HasFlag(field->flags, ChannelFlags::RequiresLayout);
}

bool ChannelExists(NodeType type, const std::string& channel) {
  return FindChannelDef(type, channel) != nullptr;
}

std::vector<std::string> ListChannels(NodeType type) {
  const auto& table = ChannelsFor(type);
  std::vector<std::string> names = {};
  names.reserve(table.size());
  for (const auto& field : table) {
    names.emplace_back(field.channel);
  }
  return names;
}

// Parses a raw attribute string into the KeyValue alternative the channel expects, matching the
// importer's per-type parsing exactly so an incremental edit yields the same value a full reparse
// would. Returns false when the string is not a valid value for that type.
static bool ParseChannelString(ChannelValueType type, const std::string& raw, KeyValue* out) {
  switch (type) {
    case ChannelValueType::Float: {
      float value = 0;
      if (!ParseStrictFloat(raw, &value)) {
        return false;
      }
      *out = value;
      return true;
    }
    case ChannelValueType::Int: {
      int value = 0;
      if (!ParseStrictInt(raw, &value)) {
        return false;
      }
      *out = value;
      return true;
    }
    case ChannelValueType::Bool: {
      bool value = false;
      if (!ParseStrictBool(raw, &value)) {
        return false;
      }
      *out = value;
      return true;
    }
    case ChannelValueType::Color: {
      bool valid = false;
      Color color = ParseColor(raw, &valid);
      if (!valid) {
        return false;
      }
      *out = color;
      return true;
    }
    case ChannelValueType::String:
      // Strings and enums are carried verbatim; enum validity is checked by the accessor.
      *out = raw;
      return true;
    case ChannelValueType::ImageRef:
    case ChannelValueType::Matrix:
    case ChannelValueType::PAGImage:
    case ChannelValueType::Matrix3D:
      // Not addressable through a raw attribute string: ImageRef/PAGImage need a resolved image
      // handle and the matrix types need a full transform structure.
      return false;
  }
  return false;
}

static const ChannelDef* PercentSibling(NodeType type, const ChannelDef* field) {
  if (field == nullptr) {
    return nullptr;
  }
  const std::string_view name(field->channel);
  if (name == "width") {
    return FindChannelDef(type, "percentWidth");
  }
  if (name == "height") {
    return FindChannelDef(type, "percentHeight");
  }
  return nullptr;
}

bool SetNodeChannelFromString(Node* node, const std::string& channel, const std::string& raw) {
  if (node == nullptr) {
    return false;
  }
  const auto* field = FindChannelDef(node->nodeType(), channel);
  if (field == nullptr) {
    LOGE("SetNodeChannelFromString: unhandled channel '%s' for node type %d.", channel.c_str(),
         static_cast<int>(node->nodeType()));
    return false;
  }
  KeyValue value = {};
  const std::string_view channelName(field->channel);
  if (channelName == "width" || channelName == "height") {
    // Dimension channels accept the XML syntax ("100" or "50%"). A percent value addresses the
    // declared sibling channel; both accessors cross-clear their counterpart member, so the
    // result matches a full reparse.
    float absolute = NAN;
    float percent = NAN;
    if (!ParseDimension(raw, &absolute, &percent)) {
      LOGE("SetNodeChannelFromString: cannot parse dimension value '%s' for channel '%s'.",
           raw.c_str(), channel.c_str());
      return false;
    }
    if (!std::isnan(percent)) {
      field = PercentSibling(node->nodeType(), field);
      if (field == nullptr) {
        LOGE("SetNodeChannelFromString: missing percent channel for '%s' on node type %d.",
             channel.c_str(), static_cast<int>(node->nodeType()));
        return false;
      }
      value = percent;
    } else {
      value = absolute;
    }
  } else if (channelName == "percentWidth" || channelName == "percentHeight") {
    std::string numeric = raw;
    if (!numeric.empty() && numeric.back() == '%') {
      numeric.pop_back();
    }
    float percent = 0;
    if (!ParseStrictFloat(numeric, &percent)) {
      LOGE("SetNodeChannelFromString: cannot parse percent value '%s' for channel '%s'.",
           raw.c_str(), channel.c_str());
      return false;
    }
    value = percent;
  } else if (!ParseChannelString(field->authorType, raw, &value)) {
    LOGE("SetNodeChannelFromString: cannot parse value '%s' for channel '%s' of type %d.",
         raw.c_str(), channel.c_str(), static_cast<int>(field->authorType));
    return false;
  }
  if (!field->access(node, nullptr, &value)) {
    LOGE("SetNodeChannelFromString: failed to set channel '%s' for node type %d.", channel.c_str(),
         static_cast<int>(node->nodeType()));
    return false;
  }
  return true;
}

}  // namespace pagx
