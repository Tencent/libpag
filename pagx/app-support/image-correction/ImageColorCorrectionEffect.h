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
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <memory>
#include "image-correction/ImageColorCorrectionParser.h"
#include "tgfx/core/Image.h"
#include "tgfx/gpu/RuntimeEffect.h"

namespace pagx {

/**
 * Seven parameter image color correction implemented as a runtime effect: sRGB to linear, contrast,
 * temperature and tint in CIE Lab, exposure with highlights and shadows through Reinhard tone
 * mapping, then saturation. Per pixel only, no neighborhood operations. The shader mirrors the
 * editor's implementation and the two must be kept in sync.
 *
 * Inputs must be sRGB encoded using the sRGB primaries and transfer function. The effect does not
 * read or apply image ICC profiles, and it does not convert Display P3, Adobe RGB, or other color
 * spaces. Callers holding a non-sRGB image must convert it to sRGB before applying the correction.
 * The corrected image keeps the source image's color space tag.
 */
class ImageColorCorrectionEffect : public tgfx::RuntimeEffect {
 public:
  /**
   * Creates a runtime effect for the given parameters.
   */
  static std::shared_ptr<ImageColorCorrectionEffect> Make(const ColorCorrection& correction);

  bool onDraw(tgfx::CommandEncoder* encoder,
              const std::vector<std::shared_ptr<tgfx::Texture>>& inputTextures,
              std::shared_ptr<tgfx::Texture> outputTexture,
              const tgfx::Point& offset) const override;

 private:
  explicit ImageColorCorrectionEffect(const ColorCorrection& correction);

  std::shared_ptr<tgfx::RenderPipeline> createPipeline(tgfx::GPU* gpu) const;

  static bool DrawOriginal(tgfx::CommandEncoder* encoder,
                           const std::vector<std::shared_ptr<tgfx::Texture>>& inputTextures,
                           std::shared_ptr<tgfx::Texture> outputTexture);

  ColorCorrection params = {};
};

/**
 * Wraps the image in a lazily evaluated filter: nothing is rendered until the corrected image is
 * actually drawn, at which point the shader runs once and the texture it produces is cached, so
 * later draws reuse that texture instead of running the shader again. The returned image keeps a
 * strong reference to the source, which must therefore stay alive for as long as the corrected
 * image can be drawn. If GPU correction resources cannot be created during drawing, the original
 * input is copied to the output whenever its dimensions match.
 *
 * A null result means the correction could not be constructed and the caller must fall back to the
 * unmodified image; the image itself is never modified.
 * @param image the decoded source image; it must be sRGB encoded because ICC and non-sRGB color
 * spaces are not converted.
 * @param correction the parameters to apply; an inactive set returns the source unchanged.
 * @return the corrected image with the source color space tag, or null when correction setup fails.
 */
std::shared_ptr<tgfx::Image> ApplyColorCorrection(const std::shared_ptr<tgfx::Image>& image,
                                                  const ColorCorrection& correction);

}  // namespace pagx
