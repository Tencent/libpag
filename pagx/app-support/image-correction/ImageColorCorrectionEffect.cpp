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

#include "image-correction/ImageColorCorrectionEffect.h"
#include <cstring>
#include <string>
#include <utility>
#include <vector>
#include "base/utils/Log.h"
#include "tgfx/core/ImageFilter.h"
#include "tgfx/gpu/CommandEncoder.h"
#include "tgfx/gpu/GPU.h"
#include "tgfx/gpu/GPUBuffer.h"
#include "tgfx/gpu/RenderPass.h"
#include "tgfx/gpu/Sampler.h"
#include "tgfx/gpu/ShaderModule.h"
#include "tgfx/gpu/Texture.h"

namespace pagx {
namespace {

constexpr char VERTEX_SHADER[] = R"(
        in vec2 aPosition;
        in vec2 aTexCoord;
        out vec2 vTexCoord;
        void main() {
            gl_Position = vec4(aPosition, 0.0, 1.0);
            vTexCoord = aTexCoord;
        }
)";

// The filter does not change bounds, so the output texture matches the input one and texture
// coordinates can be used directly. Four steps, matching the editor implementation:
//   1. Highlights and shadows are turned into an exposure delta in linear space.
//   2. Contrast, temperature and tint are applied in CIE Lab.
//   3. Exposure plus the delta is compressed with Reinhard tone mapping.
//   4. Saturation is applied last, scaling towards the gamut limit.
constexpr char FRAGMENT_SHADER[] = R"(
        // highp is required: the Lab/XYZ stages below lose far too much precision in the fp16 that
        // mediump maps to on mobile GPUs, which shows up as dark speckles on low-alpha pixels.
        precision highp float;
        in vec2 vTexCoord;
        uniform sampler2D sTexture;
        layout(std140) uniform Params {
            float uExposure;
            float uContrast;
            float uSaturation;
            float uTemperature;
            float uTint;
            float uHighlights;
            float uShadows;
        };
        out vec4 tgfx_FragColor;

        void main() {
            vec4 srcPM = texture(sTexture, vTexCoord);
            float alpha = srcPM.a;
            vec3 color = vec3(0.0);
            if (alpha > 0.0) {
                color = srcPM.rgb / alpha;
            }

            const vec3 LUMA_W = vec3(0.2126, 0.7152, 0.0722);
            const float HS_THRESHOLD = 0.5;

            vec3 c = pow(max(color, vec3(0.0001)), vec3(2.2));

            float hsLuma = dot(c, LUMA_W);
            float hsThreshLin = pow(HS_THRESHOLD, 2.2);
            float h = hsLuma - hsThreshLin;
            float exposureBoost = 0.75 * h / sqrt(1.0 + 4.0 * h * h)
                * (h > 0.0 ? uHighlights : -uShadows * 0.999);

            vec3 xyz = mat3(
                0.4124564, 0.2126729, 0.0193339,
                0.3575761, 0.7151522, 0.1191920,
                0.1804375, 0.0721750, 0.9503041) * c;
            xyz.x /= 0.95047;
            xyz.z /= 1.08883;
            xyz = pow(max(xyz, vec3(0.0001)), vec3(1.0 / 3.0));
            vec3 lab;
            lab.x = 116.0 * xyz.y - 16.0;
            lab.y = 500.0 * (xyz.x - xyz.y);
            lab.z = 200.0 * (xyz.y - xyz.z);

            lab.y += 30.0 * uTint;
            lab.z += 30.0 * uTemperature;

            float labThreshold = HS_THRESHOLD * 100.0;
            float transWidth = 30.0;
            if (uContrast < 0.0) {
                float target = (lab.x - labThreshold) * 0.2 + 50.0;
                float amount = uContrast + 1.0;
                lab.x = mix(target, lab.x, amount);
            } else if (uContrast > 0.0) {
                float t = clamp((lab.x - (labThreshold - transWidth))
                    / (2.0 * transWidth), 0.0, 1.0);
                float stretched = t * t * t * (t * (t * 6.0 - 15.0) + 10.0) * 100.0;
                lab.x = mix(lab.x, stretched, uContrast);
            }

            xyz.y = (lab.x + 16.0) / 116.0;
            xyz.x = lab.y / 500.0 + xyz.y;
            xyz.z = xyz.y - lab.z / 200.0;
            xyz = xyz * xyz * xyz;
            xyz.x *= 0.95047;
            xyz.z *= 1.08883;

            c = mat3(
                3.2404542, -0.9692660, 0.0556434,
                -1.5371385, 1.8760108, -0.2040259,
                -0.4985314, 0.0415560, 1.0572252) * xyz;
            c = clamp(c, 0.0, 1.0);

            float e = uExposure + exposureBoost;
            float k = pow(10.0, 2.0 * e) - 1.0;

            const float DESAT = 0.75;
            float satRestore = 1.0 / (1.0 - DESAT) - 1.0;
            float luma = dot(c, LUMA_W);

            satRestore *= 1.0 + luma * luma * min(0.0, e) / (0.2 - min(0.0, e));

            c += (luma - c) * DESAT;

            if (e < 0.0) {
                c *= 1.0 + e / 16.0;
                luma *= 1.0 + e / 16.0;
            }

            c *= (k + 1.0) / (c * k + 1.0);
            luma *= (k + 1.0) / (luma * k + 1.0);

            c += (c - luma) * satRestore;
            c = clamp(c, 0.0, 1.0);

            float satLuma = dot(c, LUMA_W);
            if (uSaturation <= 0.0) {
                c -= (satLuma - c) * uSaturation;
            } else {
                float minRatio = satLuma / (satLuma - min(min(c.r, c.g), c.b) + 1e-6);
                float maxRatio = (1.0 - satLuma) / (max(max(c.r, c.g), c.b) - satLuma + 1e-6);
                float sk = mix(1.0, min(minRatio, maxRatio), uSaturation);
                sk = min(sk, 2.0);
                c += (satLuma - c) * (1.0 - sk);
            }
            c = clamp(c, 0.0, 1.0);

            vec3 result = pow(c, vec3(1.0 / 2.2));
            tgfx_FragColor = vec4(result * alpha, alpha);
        }
)";

// std140 aligns a uniform block to 16 bytes, so the seven floats are padded to 32 bytes.
struct ParamsUBO {
  float exposure = 0;
  float contrast = 0;
  float saturation = 0;
  float temperature = 0;
  float tint = 0;
  float highlights = 0;
  float shadows = 0;
  float padding = 0;
};

struct DrawResources {
  std::shared_ptr<tgfx::RenderPipeline> pipeline = nullptr;
  std::shared_ptr<tgfx::GPUBuffer> uniformBuffer = nullptr;
  std::shared_ptr<tgfx::GPUBuffer> vertexBuffer = nullptr;
  std::shared_ptr<tgfx::Sampler> sampler = nullptr;
};

bool CreateDrawResources(tgfx::GPU* gpu, const std::shared_ptr<tgfx::RenderPipeline>& pipeline,
                         const ColorCorrection& params, DrawResources* resources) {
  static constexpr float VERTICES[16] = {
      -1.0f, -1.0f, 0.0f, 0.0f,  // (-1, -1) -> uv (0, 0)
      1.0f,  -1.0f, 1.0f, 0.0f,  // ( 1, -1) -> uv (1, 0)
      -1.0f, 1.0f,  0.0f, 1.0f,  // (-1,  1) -> uv (0, 1)
      1.0f,  1.0f,  1.0f, 1.0f,  // ( 1,  1) -> uv (1, 1)
  };

  auto uniformBuffer = gpu->createBuffer(sizeof(ParamsUBO), tgfx::GPUBufferUsage::UNIFORM);
  if (uniformBuffer == nullptr) {
    LOGE("ImageColorCorrectionEffect: failed to create the uniform buffer.");
    return false;
  }
  auto* rawParams = static_cast<ParamsUBO*>(uniformBuffer->map());
  if (rawParams == nullptr) {
    LOGE("ImageColorCorrectionEffect: failed to map the uniform buffer.");
    return false;
  }
  rawParams->exposure = params.exposure;
  rawParams->contrast = params.contrast;
  rawParams->saturation = params.saturation;
  rawParams->temperature = params.temperature;
  rawParams->tint = params.tint;
  rawParams->highlights = params.highlights;
  rawParams->shadows = params.shadows;
  rawParams->padding = 0;
  uniformBuffer->unmap();

  auto vertexBuffer = gpu->createBuffer(sizeof(VERTICES), tgfx::GPUBufferUsage::VERTEX);
  if (vertexBuffer == nullptr) {
    LOGE("ImageColorCorrectionEffect: failed to create the vertex buffer.");
    return false;
  }
  auto* vertexData = vertexBuffer->map();
  if (vertexData == nullptr) {
    LOGE("ImageColorCorrectionEffect: failed to map the vertex buffer.");
    return false;
  }
  std::memcpy(vertexData, VERTICES, sizeof(VERTICES));
  vertexBuffer->unmap();

  tgfx::SamplerDescriptor samplerDesc(tgfx::AddressMode::ClampToEdge,
                                      tgfx::AddressMode::ClampToEdge, tgfx::FilterMode::Linear,
                                      tgfx::FilterMode::Linear, tgfx::MipmapMode::None);
  auto sampler = gpu->createSampler(samplerDesc);
  if (sampler == nullptr) {
    LOGE("ImageColorCorrectionEffect: failed to create the sampler.");
    return false;
  }

  resources->pipeline = pipeline;
  resources->uniformBuffer = std::move(uniformBuffer);
  resources->vertexBuffer = std::move(vertexBuffer);
  resources->sampler = std::move(sampler);
  return true;
}

std::string BuildShaderCode(const char* code, bool isDesktop) {
  return std::string(isDesktop ? "#version 150\n\n" : "#version 300 es\n\n") + code;
}

}  // namespace

std::shared_ptr<ImageColorCorrectionEffect> ImageColorCorrectionEffect::Make(
    const ColorCorrection& correction) {
  return std::shared_ptr<ImageColorCorrectionEffect>(new ImageColorCorrectionEffect(correction));
}

ImageColorCorrectionEffect::ImageColorCorrectionEffect(const ColorCorrection& correction)
    : params(correction) {
}

std::shared_ptr<tgfx::RenderPipeline> ImageColorCorrectionEffect::createPipeline(
    tgfx::GPU* gpu) const {
  if (gpu == nullptr) {
    return nullptr;
  }
  auto* info = gpu->info();
  if (info == nullptr) {
    return nullptr;
  }
  const bool isDesktop = info->version.find("OpenGL ES") == std::string::npos;

  tgfx::ShaderModuleDescriptor vertexModule = {};
  vertexModule.code = BuildShaderCode(VERTEX_SHADER, isDesktop);
  vertexModule.stage = tgfx::ShaderStage::Vertex;
  auto vertexShader = gpu->createShaderModule(vertexModule);
  if (vertexShader == nullptr) {
    LOGE("ImageColorCorrectionEffect: failed to create the vertex shader.");
    return nullptr;
  }

  tgfx::ShaderModuleDescriptor fragmentModule = {};
  fragmentModule.code = BuildShaderCode(FRAGMENT_SHADER, isDesktop);
  fragmentModule.stage = tgfx::ShaderStage::Fragment;
  auto fragmentShader = gpu->createShaderModule(fragmentModule);
  if (fragmentShader == nullptr) {
    LOGE("ImageColorCorrectionEffect: failed to create the fragment shader.");
    return nullptr;
  }

  tgfx::RenderPipelineDescriptor descriptor = {};
  tgfx::VertexBufferLayout vertexLayout(
      {{"aPosition", tgfx::VertexFormat::Float2}, {"aTexCoord", tgfx::VertexFormat::Float2}});
  descriptor.vertex.bufferLayouts = {vertexLayout};
  descriptor.vertex.module = vertexShader;
  descriptor.fragment.module = fragmentShader;
  descriptor.fragment.colorAttachments.push_back({});
  descriptor.layout.uniformBlocks = {{"Params", 0, tgfx::ShaderVisibility::Fragment}};
  descriptor.layout.textureSamplers.push_back({"sTexture", 0, tgfx::ShaderVisibility::Fragment});
  return gpu->createRenderPipeline(descriptor);
}

bool ImageColorCorrectionEffect::DrawOriginal(
    tgfx::CommandEncoder* encoder, const std::vector<std::shared_ptr<tgfx::Texture>>& inputTextures,
    std::shared_ptr<tgfx::Texture> outputTexture) {
  if (encoder == nullptr || inputTextures.empty() || outputTexture == nullptr) {
    return false;
  }
  const auto& inputTexture = inputTextures.front();
  if (inputTexture == nullptr || inputTexture->width() != outputTexture->width() ||
      inputTexture->height() != outputTexture->height()) {
    return false;
  }
  // The copy API records a command without reporting submission errors. A true result means the
  // original-image fallback was recorded, not that the GPU has completed it.
  encoder->copyTextureToTexture(inputTexture,
                                tgfx::Rect::MakeWH(inputTexture->width(), inputTexture->height()),
                                std::move(outputTexture), {0, 0});
  return true;
}

bool ImageColorCorrectionEffect::onDraw(
    tgfx::CommandEncoder* encoder, const std::vector<std::shared_ptr<tgfx::Texture>>& inputTextures,
    std::shared_ptr<tgfx::Texture> outputTexture, const tgfx::Point&) const {
  if (encoder == nullptr || outputTexture == nullptr || inputTextures.empty()) {
    LOGE("ImageColorCorrectionEffect: onDraw() called with invalid arguments.");
    return false;
  }
  const auto& inputTexture = inputTextures.front();
  if (inputTexture == nullptr) {
    LOGE("ImageColorCorrectionEffect: onDraw() called without an input texture.");
    return false;
  }
  auto* gpu = encoder->gpu();
  if (gpu == nullptr) {
    return false;
  }

  auto pipeline = createPipeline(gpu);
  if (pipeline == nullptr) {
    return DrawOriginal(encoder, inputTextures, std::move(outputTexture));
  }

  DrawResources resources = {};
  if (!CreateDrawResources(gpu, pipeline, params, &resources)) {
    return DrawOriginal(encoder, inputTextures, std::move(outputTexture));
  }

  if (inputTexture->width() != outputTexture->width() ||
      inputTexture->height() != outputTexture->height()) {
    LOGE("ImageColorCorrectionEffect: size mismatch between input (%dx%d) and output (%dx%d).",
         inputTexture->width(), inputTexture->height(), outputTexture->width(),
         outputTexture->height());
  }

  tgfx::RenderPassDescriptor renderPassDesc(outputTexture, tgfx::LoadAction::Clear,
                                            tgfx::StoreAction::Store, tgfx::PMColor::Transparent());
  auto renderPass = encoder->beginRenderPass(renderPassDesc);
  if (renderPass == nullptr) {
    LOGE("ImageColorCorrectionEffect: failed to begin the render pass.");
    return DrawOriginal(encoder, inputTextures, std::move(outputTexture));
  }
  renderPass->setPipeline(resources.pipeline);
  renderPass->setVertexBuffer(0, resources.vertexBuffer);
  renderPass->setUniformBuffer(0, resources.uniformBuffer, 0, resources.uniformBuffer->size());
  renderPass->setTexture(0, inputTexture, resources.sampler);
  renderPass->draw(tgfx::PrimitiveType::TriangleStrip, 4);
  renderPass->end();
  return true;
}

std::shared_ptr<tgfx::Image> ApplyColorCorrection(const std::shared_ptr<tgfx::Image>& image,
                                                  const ColorCorrection& correction) {
  if (image == nullptr) {
    return nullptr;
  }
  if (!correction.isActive()) {
    return image;
  }
  auto effect = ImageColorCorrectionEffect::Make(correction);
  auto filter = tgfx::ImageFilter::Runtime(effect);
  if (filter == nullptr) {
    LOGE("ApplyColorCorrection: failed to create the runtime filter.");
    return nullptr;
  }
  auto filtered = image->makeWithFilter(filter);
  if (filtered == nullptr) {
    LOGE("ApplyColorCorrection: failed to apply the filter.");
    return nullptr;
  }
  auto rasterized = filtered->makeRasterized();
  if (rasterized == nullptr) {
    LOGE("ApplyColorCorrection: failed to rasterize the corrected image.");
    return nullptr;
  }
  // The corrected image is usually drawn scaled down; the full mip chain keeps that sampling
  // cheap at the cost of a third more memory, which the caller accounts for.
  auto mipmapped = rasterized->makeMipmapped(true);
  return mipmapped != nullptr ? mipmapped : rasterized;
}

}  // namespace pagx
