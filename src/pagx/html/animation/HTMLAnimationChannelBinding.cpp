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

#include "pagx/html/animation/HTMLAnimationChannelBinding.h"
#include <cstdlib>
#include <string>
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/animation/HTMLAnimationChannelRoles.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/ColorSource.h"
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/LayerFilter.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/TrimPath.h"

namespace pagx {
namespace html_animation {

namespace {

bool ParsePointChannelName(const std::string& name, size_t& outIndex, bool& outIsX) {
  if (name.rfind("point", 0) != 0) {
    return false;
  }
  size_t dotPos = name.find('.', 5);
  if (dotPos == std::string::npos || dotPos == 5) {
    return false;
  }
  std::string idxStr = name.substr(5, dotPos - 5);
  for (char c : idxStr) {
    if (c < '0' || c > '9') {
      return false;
    }
  }
  std::string axis = name.substr(dotPos + 1);
  if (axis == "x") {
    outIsX = true;
  } else if (axis == "y") {
    outIsX = false;
  } else {
    return false;
  }
  outIndex = static_cast<size_t>(std::strtoul(idxStr.c_str(), nullptr, 10));
  return true;
}

bool BindPathPointChannel(const Node* objTarget, const Channel* ch, BundleChannelSet& out) {
  size_t ptIdx = 0;
  bool isX = false;
  if (!ParsePointChannelName(ch->name, ptIdx, isX)) {
    return false;
  }
  out.pointPath = static_cast<const Path*>(objTarget);
  if (isX) {
    out.pointX[ptIdx] = ch;
  } else {
    out.pointY[ptIdx] = ch;
  }
  return true;
}

bool BindTransformChannel(TargetChannelRole role, const Channel* ch, BundleChannelSet& out) {
  switch (role) {
    case TargetChannelRole::Opacity:
      out.alphaCh = ch;
      return true;
    case TargetChannelRole::LayerX:
      out.xCh = ch;
      return true;
    case TargetChannelRole::LayerY:
      out.yCh = ch;
      return true;
    case TargetChannelRole::LayerMatrix:
      out.matrixCh = ch;
      return true;
    case TargetChannelRole::LayerVisibility:
      if (ch->valueType() != ChannelValueType::Bool) {
        return false;
      }
      out.visibleCh = ch;
      return true;
    case TargetChannelRole::LayerBlendMode:
      out.blendModeCh = ch;
      return true;
    case TargetChannelRole::LayerSkewX:
      out.layerSkewXCh = ch;
      return true;
    case TargetChannelRole::LayerSkewY:
      out.layerSkewYCh = ch;
      return true;
    case TargetChannelRole::GroupPosX:
      out.posXCh = ch;
      return true;
    case TargetChannelRole::GroupPosY:
      out.posYCh = ch;
      return true;
    case TargetChannelRole::Rotation:
      out.rotCh = ch;
      return true;
    case TargetChannelRole::ScaleX:
      out.scaleXCh = ch;
      return true;
    case TargetChannelRole::ScaleY:
      out.scaleYCh = ch;
      return true;
    case TargetChannelRole::AnchorX:
      out.anchorXCh = ch;
      return true;
    case TargetChannelRole::AnchorY:
      out.anchorYCh = ch;
      return true;
    case TargetChannelRole::Skew:
      out.skewCh = ch;
      return true;
    case TargetChannelRole::SkewAxis:
      out.skewAxisCh = ch;
      return true;
    default:
      return false;
  }
}

// A 3D channel is emitted as one composed matrix3d. Anchored layers need the pivot folded into that
// matrix differently than the static path does, so they keep the previous behaviour (the channel is
// not exported) until anchor support lands.
bool BindTransform3DChannel(TargetChannelRole role, const Channel* ch, BundleChannelSet& out) {
  switch (role) {
    case TargetChannelRole::AnchorZ:
      out.anchorZCh = ch;
      return true;
    case TargetChannelRole::LayerRotationX:
      out.layerRotXCh = ch;
      return true;
    case TargetChannelRole::LayerRotationY:
      out.layerRotYCh = ch;
      return true;
    case TargetChannelRole::LayerZ:
      out.layerZCh = ch;
      return true;
    case TargetChannelRole::LayerPerspective:
      out.layerPerspectiveCh = ch;
      return true;
    case TargetChannelRole::LayerMatrix3D:
      out.layerMatrix3DCh = ch;
      return true;
    default:
      return false;
  }
}

bool BindGeometryChannel(TargetChannelRole role, const Node* objTarget, const Channel* ch,
                         BundleChannelSet& out) {
  switch (role) {
    case TargetChannelRole::GeometryWidth:
      out.geometryWidthCh = ch;
      return true;
    case TargetChannelRole::GeometryHeight:
      out.geometryHeightCh = ch;
      return true;
    case TargetChannelRole::GeometryPosX:
      out.geometryPosXCh = ch;
      return true;
    case TargetChannelRole::GeometryPosY:
      out.geometryPosYCh = ch;
      return true;
    case TargetChannelRole::RectangleRoundness:
      out.roundnessCh = ch;
      return true;
    case TargetChannelRole::RoundCornerRadius:
      out.roundCornerCh = ch;
      out.roundCornerTarget = static_cast<const RoundCorner*>(objTarget);
      return true;
    case TargetChannelRole::PolystarPointCount:
      out.starPointCountCh = ch;
      out.hasPolystarGeometry = true;
      return true;
    case TargetChannelRole::PolystarOuterRadius:
      out.starOuterRadiusCh = ch;
      out.hasPolystarGeometry = true;
      return true;
    case TargetChannelRole::PolystarInnerRadius:
      out.starInnerRadiusCh = ch;
      out.hasPolystarGeometry = true;
      return true;
    case TargetChannelRole::PolystarOuterRoundness:
      out.starOuterRoundnessCh = ch;
      out.hasPolystarGeometry = true;
      return true;
    case TargetChannelRole::PolystarInnerRoundness:
      out.starInnerRoundnessCh = ch;
      out.hasPolystarGeometry = true;
      return true;
    case TargetChannelRole::PolystarRotation:
      out.starRotationCh = ch;
      out.hasPolystarGeometry = true;
      return true;
    case TargetChannelRole::PolystarPositionX:
      out.starPosXCh = ch;
      out.hasPolystarGeometry = true;
      return true;
    case TargetChannelRole::PolystarPositionY:
      out.starPosYCh = ch;
      out.hasPolystarGeometry = true;
      return true;
    default:
      return false;
  }
}

bool BindTrimChannel(TargetChannelRole role, const Node* objTarget, const Channel* ch,
                     BundleChannelSet& out) {
  switch (role) {
    case TargetChannelRole::TrimOffset: {
      auto* trim = static_cast<const TrimPath*>(objTarget);
      if (trim->type != TrimType::Separate) {
        return false;
      }
      out.trimOffsetCh = ch;
      out.trimTarget = trim;
      return true;
    }
    case TargetChannelRole::TrimStart: {
      auto* trim = static_cast<const TrimPath*>(objTarget);
      if (trim->type != TrimType::Separate || trim->offset != 0.0f) {
        return false;
      }
      out.trimStartCh = ch;
      out.trimTarget = trim;
      return true;
    }
    case TargetChannelRole::TrimEnd: {
      auto* trim = static_cast<const TrimPath*>(objTarget);
      // A CSS dash animation models a separate trim on a single path. Multi-path continuous
      // trims redistribute length across paths and require different per-path stop values.
      if (trim->type != TrimType::Separate || trim->start != 0.0f || trim->offset != 0.0f) {
        return false;
      }
      out.trimEndCh = ch;
      out.trimTarget = trim;
      return true;
    }
    default:
      return false;
  }
}

bool BindPaintChannel(TargetChannelRole role, const Node* objTarget, const Channel* ch,
                      const std::unordered_map<const SolidColor*, const Node*>& solidToPainter,
                      BundleChannelSet& out) {
  switch (role) {
    case TargetChannelRole::FillColor:
      out.fillColorCh = ch;
      out.fillPainter = static_cast<const Fill*>(objTarget);
      return true;
    case TargetChannelRole::FillAlpha:
      out.fillAlphaCh = ch;
      out.fillPainter = static_cast<const Fill*>(objTarget);
      return true;
    case TargetChannelRole::StrokeColor:
      out.strokeColorCh = ch;
      out.strokePainter = static_cast<const Stroke*>(objTarget);
      return true;
    case TargetChannelRole::StrokeAlpha:
      out.strokeAlphaCh = ch;
      out.strokePainter = static_cast<const Stroke*>(objTarget);
      return true;
    case TargetChannelRole::StrokeWidth:
      out.strokeWidthCh = ch;
      return true;
    case TargetChannelRole::StrokeMiterLimit:
      out.miterLimitCh = ch;
      return true;
    case TargetChannelRole::StrokeDashOffset:
      out.dashOffsetCh = ch;
      return true;
    case TargetChannelRole::SolidColorValue: {
      auto sIt = solidToPainter.find(static_cast<const SolidColor*>(objTarget));
      if (sIt == solidToPainter.end() || sIt->second == nullptr) {
        return false;
      }
      if (sIt->second->nodeType() == NodeType::Fill) {
        out.fillPainter = static_cast<const Fill*>(sIt->second);
        out.fillColorCh = ch;
        return true;
      }
      if (sIt->second->nodeType() == NodeType::Stroke) {
        out.strokePainter = static_cast<const Stroke*>(sIt->second);
        if (role == TargetChannelRole::SolidColorValue) {
          out.strokeColorCh = ch;
        } else {
          out.strokeAlphaCh = ch;
        }
        return true;
      }
      return false;
    }
    default:
      return false;
  }
}

bool BindGradientChannel(TargetChannelRole role, const Node* objTarget, const Channel* ch,
                         BundleChannelSet& out) {
  switch (role) {
    case TargetChannelRole::StopColor:
      out.stopColorCh = ch;
      if (objTarget != nullptr && objTarget->nodeType() == NodeType::ColorStop) {
        out.stopBaseColor = static_cast<const ColorStop*>(objTarget)->color;
      }
      return true;
    case TargetChannelRole::GradientStartX:
      out.gradStartXCh = ch;
      out.gradientTarget = static_cast<const ColorSource*>(objTarget);
      return true;
    case TargetChannelRole::GradientStartY:
      out.gradStartYCh = ch;
      out.gradientTarget = static_cast<const ColorSource*>(objTarget);
      return true;
    case TargetChannelRole::GradientEndX:
      out.gradEndXCh = ch;
      out.gradientTarget = static_cast<const ColorSource*>(objTarget);
      return true;
    case TargetChannelRole::GradientEndY:
      out.gradEndYCh = ch;
      out.gradientTarget = static_cast<const ColorSource*>(objTarget);
      return true;
    case TargetChannelRole::GradientCenterX:
      out.gradCenterXCh = ch;
      out.gradientTarget = static_cast<const ColorSource*>(objTarget);
      return true;
    case TargetChannelRole::GradientCenterY:
      out.gradCenterYCh = ch;
      out.gradientTarget = static_cast<const ColorSource*>(objTarget);
      return true;
    case TargetChannelRole::GradientRadius:
      out.gradRadiusCh = ch;
      out.gradientTarget = static_cast<const ColorSource*>(objTarget);
      return true;
    case TargetChannelRole::GradientStartAngle:
      out.gradStartAngleCh = ch;
      out.gradientTarget = static_cast<const ColorSource*>(objTarget);
      return true;
    default:
      return false;
  }
}

bool BindFilterChannel(TargetChannelRole role, const Node* objTarget, const Channel* ch,
                       BundleChannelSet& out) {
  switch (role) {
    case TargetChannelRole::FilterFloodColor:
      // Colour of the <feFlood> inside a pipeline filter: the only filter property CSS can animate.
      out.floodColorCh = ch;
      if (objTarget != nullptr && objTarget->nodeType() == NodeType::InnerShadowFilter) {
        out.floodBaseColor = static_cast<const InnerShadowFilter*>(objTarget)->color;
      } else if (objTarget != nullptr && objTarget->nodeType() == NodeType::BlendFilter) {
        out.floodBaseColor = static_cast<const BlendFilter*>(objTarget)->color;
      } else if (objTarget != nullptr && objTarget->nodeType() == NodeType::InnerShadowStyle) {
        out.floodBaseColor = static_cast<const InnerShadowStyle*>(objTarget)->color;
      }
      return true;
    case TargetChannelRole::FilterBlurX:
    case TargetChannelRole::FilterBlurY:
    case TargetChannelRole::FilterOffsetX:
    case TargetChannelRole::FilterOffsetY:
    case TargetChannelRole::FilterColor: {
      auto* flt = static_cast<const LayerFilter*>(objTarget);
      if (!IsCssAnimatableFilter(flt)) {
        // No CSS function expresses this stage, so the frame cannot rewrite it: binding it would
        // count a channel that writes nothing, attach an animation with no declarations and, beside
        // a residual def, wrap the element for a filter that never moves.
        return false;
      }
      auto& fc = out.filterChMap[flt];
      fc.filter = flt;
      out.hasFilterAnim = true;
      if (role == TargetChannelRole::FilterBlurX) {
        fc.blurX = ch;
      } else if (role == TargetChannelRole::FilterBlurY) {
        fc.blurY = ch;
      } else if (role == TargetChannelRole::FilterOffsetX) {
        fc.offsetX = ch;
      } else if (role == TargetChannelRole::FilterOffsetY) {
        fc.offsetY = ch;
      } else {
        fc.color = ch;
      }
      return true;
    }
    case TargetChannelRole::ShadowOffsetX:
      out.shadowOffsetXCh = ch;
      out.shadowStyleTarget = objTarget;
      return true;
    case TargetChannelRole::ShadowOffsetY:
      out.shadowOffsetYCh = ch;
      out.shadowStyleTarget = objTarget;
      return true;
    case TargetChannelRole::ShadowColor:
      out.shadowColorCh = ch;
      out.shadowStyleTarget = objTarget;
      return true;
    case TargetChannelRole::ShadowSpread:
      out.shadowSpreadCh = ch;
      out.shadowStyleTarget = objTarget;
      return true;
    default:
      return false;
  }
}

bool BindTextChannel(TargetChannelRole role, const Channel* ch, BundleChannelSet& out) {
  switch (role) {
    case TargetChannelRole::TextAnchorX:
      out.textAnchorXCh = ch;
      return true;
    case TargetChannelRole::TextAnchorY:
      out.textAnchorYCh = ch;
      return true;
    case TargetChannelRole::TextFauxBold:
      out.fauxBoldCh = ch;
      return true;
    case TargetChannelRole::TextFauxItalic:
      out.fauxItalicCh = ch;
      return true;
    case TargetChannelRole::TextFontFamily:
      out.fontFamilyCh = ch;
      return true;
    case TargetChannelRole::TextFontStyle:
      out.fontStyleCh = ch;
      return true;
    case TargetChannelRole::FontSize:
      out.fontSizeCh = ch;
      return true;
    case TargetChannelRole::LetterSpacing:
      out.letterSpacingCh = ch;
      return true;
    default:
      return false;
  }
}

bool BindRepeaterChannel(TargetChannelRole role, const Node* objTarget, const Channel* ch,
                         BundleChannelSet& out) {
  switch (role) {
    case TargetChannelRole::RepeaterCopies:
      out.repeaterCopiesCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::RepeaterStartAlpha:
      out.repeaterStartAlphaCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::RepeaterPositionX:
      out.repeaterPositionXCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::RepeaterPositionY:
      out.repeaterPositionYCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::RepeaterScaleX:
      out.repeaterScaleXCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::RepeaterScaleY:
      out.repeaterScaleYCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::RepeaterAnchorX:
      out.repeaterAnchorXCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::RepeaterAnchorY:
      out.repeaterAnchorYCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::RepeaterEndAlpha:
      out.repeaterEndAlphaCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::RepeaterOffset:
      out.repeaterOffsetCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::RepeaterRotation:
      out.repeaterRotationCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    default:
      return false;
  }
}

bool BindRangeSelectorChannel(TargetChannelRole role, const Channel* ch, BundleChannelSet& out) {
  switch (role) {
    case TargetChannelRole::RangeSelectorStart:
      out.rangeStartCh = ch;
      return true;
    case TargetChannelRole::RangeSelectorEnd:
      out.rangeEndCh = ch;
      return true;
    case TargetChannelRole::RangeEaseIn:
      out.rangeEaseInCh = ch;
      return true;
    case TargetChannelRole::RangeEaseOut:
      out.rangeEaseOutCh = ch;
      return true;
    case TargetChannelRole::RangeWeight:
      out.rangeWeightCh = ch;
      return true;
    case TargetChannelRole::RangeSelectorOffset:
      out.rangeOffsetCh = ch;
      return true;
    default:
      return false;
  }
}

bool BindModifierChannel(TargetChannelRole role, const Node* objTarget, const Channel* ch,
                         BundleChannelSet& out) {
  switch (role) {
    case TargetChannelRole::ModifierPosX:
      out.modPosXCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierPosY:
      out.modPosYCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierRotation:
      out.modRotationCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierScaleX:
      out.modScaleXCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierScaleY:
      out.modScaleYCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierSkew:
      out.modSkewCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierSkewAxis:
      out.modSkewAxisCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierAnchorX:
      out.modAnchorXCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierAnchorY:
      out.modAnchorYCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierAlpha:
      out.modAlphaCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierFillColor:
      out.modFillColorCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierStrokeColor:
      out.modStrokeColorCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierStrokeWidth:
      out.modStrokeWidthCh = ch;
      out.modifierTarget = objTarget;
      return true;
    default:
      return false;
  }
}

}  // namespace

// Binds `ch` to the CSS-mapped slot it drives and returns true, or returns false when the exporter
// has no CSS mapping for it (an unknown channel, a SolidColor no painter uses, or a malformed Path
// point channel). Only bound channels may contribute keyframe stops and easing to the bundle.
//
// The switch below is the only dispatch: every case group returns one family binder, and a binder
// owns the conditions of its own family. A role added later joins an existing case group instead of
// becoming a branch of its own, and no support check is added here, so a channel is routed once.
bool BindChannelToBundleSet(
    const Node* targetNode, const Channel* ch,
    const std::unordered_map<const SolidColor*, const Node*>& solidToPainter,
    BundleChannelSet& out) {
  const NodeType tType = targetNode->nodeType();
  if (tType == NodeType::Path) {
    return BindPathPointChannel(targetNode, ch, out);
  }
  const TargetChannelRole role = LookupChannelRole(tType, ch->name);
  switch (role) {
    case TargetChannelRole::Opacity:
    case TargetChannelRole::LayerX:
    case TargetChannelRole::LayerY:
    case TargetChannelRole::LayerMatrix:
    case TargetChannelRole::LayerVisibility:
    case TargetChannelRole::LayerBlendMode:
    case TargetChannelRole::LayerSkewX:
    case TargetChannelRole::LayerSkewY:
    case TargetChannelRole::GroupPosX:
    case TargetChannelRole::GroupPosY:
    case TargetChannelRole::Rotation:
    case TargetChannelRole::ScaleX:
    case TargetChannelRole::ScaleY:
    case TargetChannelRole::AnchorX:
    case TargetChannelRole::AnchorY:
    case TargetChannelRole::Skew:
    case TargetChannelRole::SkewAxis:
      return BindTransformChannel(role, ch, out);
    case TargetChannelRole::AnchorZ:
    case TargetChannelRole::LayerRotationX:
    case TargetChannelRole::LayerRotationY:
    case TargetChannelRole::LayerZ:
    case TargetChannelRole::LayerPerspective:
    case TargetChannelRole::LayerMatrix3D:
      return BindTransform3DChannel(role, ch, out);
    case TargetChannelRole::GeometryWidth:
    case TargetChannelRole::GeometryHeight:
    case TargetChannelRole::GeometryPosX:
    case TargetChannelRole::GeometryPosY:
    case TargetChannelRole::RectangleRoundness:
    case TargetChannelRole::RoundCornerRadius:
    case TargetChannelRole::PolystarPointCount:
    case TargetChannelRole::PolystarOuterRadius:
    case TargetChannelRole::PolystarInnerRadius:
    case TargetChannelRole::PolystarOuterRoundness:
    case TargetChannelRole::PolystarInnerRoundness:
    case TargetChannelRole::PolystarRotation:
    case TargetChannelRole::PolystarPositionX:
    case TargetChannelRole::PolystarPositionY:
      return BindGeometryChannel(role, targetNode, ch, out);
    case TargetChannelRole::TrimOffset:
    case TargetChannelRole::TrimStart:
    case TargetChannelRole::TrimEnd:
      return BindTrimChannel(role, targetNode, ch, out);
    case TargetChannelRole::FillColor:
    case TargetChannelRole::FillAlpha:
    case TargetChannelRole::StrokeColor:
    case TargetChannelRole::StrokeAlpha:
    case TargetChannelRole::StrokeWidth:
    case TargetChannelRole::StrokeMiterLimit:
    case TargetChannelRole::StrokeDashOffset:
    case TargetChannelRole::SolidColorValue:
      return BindPaintChannel(role, targetNode, ch, solidToPainter, out);
    case TargetChannelRole::StopColor:
    case TargetChannelRole::GradientStartX:
    case TargetChannelRole::GradientStartY:
    case TargetChannelRole::GradientEndX:
    case TargetChannelRole::GradientEndY:
    case TargetChannelRole::GradientCenterX:
    case TargetChannelRole::GradientCenterY:
    case TargetChannelRole::GradientRadius:
    case TargetChannelRole::GradientStartAngle:
      return BindGradientChannel(role, targetNode, ch, out);
    case TargetChannelRole::FilterFloodColor:
    case TargetChannelRole::FilterBlurX:
    case TargetChannelRole::FilterBlurY:
    case TargetChannelRole::FilterOffsetX:
    case TargetChannelRole::FilterOffsetY:
    case TargetChannelRole::FilterColor:
    case TargetChannelRole::ShadowOffsetX:
    case TargetChannelRole::ShadowOffsetY:
    case TargetChannelRole::ShadowColor:
    case TargetChannelRole::ShadowSpread:
      return BindFilterChannel(role, targetNode, ch, out);
    case TargetChannelRole::TextAnchorX:
    case TargetChannelRole::TextAnchorY:
    case TargetChannelRole::TextFauxBold:
    case TargetChannelRole::TextFauxItalic:
    case TargetChannelRole::TextFontFamily:
    case TargetChannelRole::TextFontStyle:
    case TargetChannelRole::FontSize:
    case TargetChannelRole::LetterSpacing:
      return BindTextChannel(role, ch, out);
    case TargetChannelRole::RepeaterRotation:
    case TargetChannelRole::RepeaterCopies:
    case TargetChannelRole::RepeaterStartAlpha:
    case TargetChannelRole::RepeaterEndAlpha:
    case TargetChannelRole::RepeaterOffset:
    case TargetChannelRole::RepeaterPositionX:
    case TargetChannelRole::RepeaterPositionY:
    case TargetChannelRole::RepeaterScaleX:
    case TargetChannelRole::RepeaterScaleY:
    case TargetChannelRole::RepeaterAnchorX:
    case TargetChannelRole::RepeaterAnchorY:
      return BindRepeaterChannel(role, targetNode, ch, out);
    case TargetChannelRole::RangeSelectorStart:
    case TargetChannelRole::RangeSelectorEnd:
    case TargetChannelRole::RangeSelectorOffset:
    case TargetChannelRole::RangeEaseIn:
    case TargetChannelRole::RangeEaseOut:
    case TargetChannelRole::RangeWeight:
      return BindRangeSelectorChannel(role, ch, out);
    case TargetChannelRole::ModifierPosX:
    case TargetChannelRole::ModifierPosY:
    case TargetChannelRole::ModifierRotation:
    case TargetChannelRole::ModifierScaleX:
    case TargetChannelRole::ModifierScaleY:
    case TargetChannelRole::ModifierSkew:
    case TargetChannelRole::ModifierSkewAxis:
    case TargetChannelRole::ModifierAnchorX:
    case TargetChannelRole::ModifierAnchorY:
    case TargetChannelRole::ModifierAlpha:
    case TargetChannelRole::ModifierFillColor:
    case TargetChannelRole::ModifierStrokeColor:
    case TargetChannelRole::ModifierStrokeWidth:
      return BindModifierChannel(role, targetNode, ch, out);
    case TargetChannelRole::Unknown:
      return false;
  }
  return false;
}

}  // namespace html_animation
}  // namespace pagx
