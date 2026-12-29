/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2021 Tencent. All rights reserved.
//
//  Licensed under the Apache License, Version 2.0 (the "License"); you may not use this file
//  except in compliance with the License. You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
//  unless required by applicable law or agreed to in writing, software distributed under the
//  license is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.˙
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "base/utils/TGFXCast.h"
#include "pag/file.h"
#include "pag/pag.h"
#include "rendering/PAGSurfaceReadback.h"
#include "rendering/caches/RenderCache.h"
#include "rendering/drawables/Drawable.h"
#include "rendering/gpu/Devices.h"
#include "rendering/graphics/Recorder.h"
#include "rendering/utils/AsyncReadback.h"
#include "rendering/utils/LockGuard.h"
#include "rendering/utils/shaper/TextShaper.h"
#include "tgfx/core/Clock.h"
#include "tgfx/core/Pixmap.h"
#include "tgfx/core/SurfaceReadback.h"
#include "tgfx/gpu/CommandQueue.h"
#include "tgfx/gpu/Context.h"
#include "tgfx/gpu/GPU.h"

namespace pag {

static bool SubmitRecording(tgfx::Context* context, std::unique_ptr<tgfx::Recording> recording,
                            BackendSemaphore* signalSemaphore) {
  tgfx::BackendSemaphore semaphore = {};
  // PAG's public BackendSemaphore currently exposes only OpenGL sync objects. Request a native
  // signal only on OpenGL so backends that PAG cannot forward or release do not transfer ownership
  // of an unreachable native semaphore.
  bool canSignalNative = context->backend() == tgfx::Backend::OpenGL;
#ifdef PAG_BUILD_FOR_WEB
  // WebGL reports Backend::OpenGL but runs on Emscripten's single global GL context, where a native
  // GL sync object has no consumer.
  canSignalNative = false;
#endif
  auto* requestedSemaphore = signalSemaphore != nullptr && canSignalNative ? &semaphore : nullptr;
  const bool hadRecording = recording != nullptr;
  auto submitted = context->submit(std::move(recording), false, requestedSemaphore);
  if (hadRecording && !submitted) {
    return false;
  }
  if (requestedSemaphore == nullptr || !submitted) {
    return true;
  }
  // The context assigns a semaphore only when the target batch was submitted and its signal was
  // encoded. Every tgfx backend enum is listed explicitly so adding a new backend without handling
  // it here fails -Wswitch at compile time instead of silently dropping the semaphore.
  switch (semaphore.backend()) {
    case tgfx::Backend::OpenGL: {
      tgfx::GLSyncInfo glInfo = {};
      if (semaphore.getGLSync(&glInfo)) {
        signalSemaphore->initGL(glInfo.sync);
      }
      break;
    }
    case tgfx::Backend::Metal:
    case tgfx::Backend::WebGPU:
    case tgfx::Backend::Vulkan:
    case tgfx::Backend::D3D12:
      // These backends have no public PAG BackendSemaphore ABI.
      break;
    case tgfx::Backend::Unknown:
      // The context submitted the batch without producing a usable signal.
      break;
  }
  return true;
}

static ReadbackStatus ToPAGReadbackStatus(tgfx::ReadbackStatus status) {
  switch (status) {
    case tgfx::ReadbackStatus::Ready:
      return ReadbackStatus::Ready;
    case tgfx::ReadbackStatus::Pending:
      return ReadbackStatus::Pending;
    case tgfx::ReadbackStatus::Failed:
      return ReadbackStatus::Failed;
  }
  return ReadbackStatus::Failed;
}

PAGSurfaceReadback::PAGSurfaceReadback(std::shared_ptr<PAGSurface> pagSurface,
                                       std::shared_ptr<tgfx::SurfaceReadback> readback, bool flipY)
    : pagSurface(std::move(pagSurface)), readback(std::move(readback)), flipY(flipY) {
}

PAGSurfaceReadback::~PAGSurfaceReadback() = default;

int PAGSurfaceReadback::width() const {
  return readback->info().width();
}

int PAGSurfaceReadback::height() const {
  return readback->info().height();
}

bool PAGSurfaceReadback::isReady() {
  return status() == ReadbackStatus::Ready;
}

ReadbackStatus PAGSurfaceReadback::status() {
  LockGuard autoLock(pagSurface->rootLocker);
  auto context = pagSurface->lockContext();
  if (context == nullptr) {
    return ReadbackStatus::Failed;
  }
  auto result = ToPAGReadbackStatus(PollAsyncReadback(context, readback));
  pagSurface->unlockContext();
  return result;
}

bool PAGSurfaceReadback::readPixels(ColorType colorType, AlphaType alphaType, void* dstPixels,
                                    size_t dstRowBytes) {
  if (dstPixels == nullptr || dstRowBytes == 0) {
    return false;
  }
  LockGuard autoLock(pagSurface->rootLocker);
  auto context = pagSurface->lockContext();
  if (context == nullptr) {
    return false;
  }
  if (!readback->isReady(context)) {
    pagSurface->unlockContext();
    return false;
  }
  auto srcPixels = readback->lockPixels(context, flipY);
  if (srcPixels == nullptr) {
    pagSurface->unlockContext();
    return false;
  }
  tgfx::Pixmap srcPixmap(readback->info(), srcPixels);
  auto dstInfo = tgfx::ImageInfo::Make(srcPixmap.width(), srcPixmap.height(), ToTGFX(colorType),
                                       ToTGFX(alphaType), dstRowBytes);
  auto result = srcPixmap.readPixels(dstInfo, dstPixels);
  readback->unlockPixels(context);
  pagSurface->unlockContext();
  return result;
}

PAGSurface::PAGSurface(std::shared_ptr<Drawable> drawable, bool externalContext)
    : drawable(std::move(drawable)), externalContext(externalContext) {
  rootLocker = std::make_shared<std::mutex>();
  if (externalContext) {
    // Devices::MakeExternalStateGuard() returns nullptr on backends / platforms that do not need
    // host GPU state preservation (all non-GL backends, plus Web and Windows on GL for historical
    // reasons). The raw pointer is stored in a void* field so the public header does not have to
    // include the internal ExternalStateGuard definition.
    stateGuard = Devices::MakeExternalStateGuard().release();
  }
}

PAGSurface::~PAGSurface() {
  delete static_cast<ExternalStateGuard*>(stateGuard);
}

int PAGSurface::width() {
  LockGuard autoLock(rootLocker);
  return drawable->width();
}

int PAGSurface::height() {
  LockGuard autoLock(rootLocker);
  return drawable->height();
}

void PAGSurface::updateSize() {
  LockGuard autoLock(rootLocker);
  TextShaper::PurgeCaches();
  if (pagPlayer) {
    pagPlayer->renderCache->releaseAll();
  }
  drawable->freeSurface();
  drawable->updateSize();
}

void PAGSurface::freeCache() {
  LockGuard autoLock(rootLocker);
  onFreeCache();
}

void PAGSurface::onFreeCache() {
  TextShaper::PurgeCaches();
  if (pagPlayer) {
    pagPlayer->renderCache->releaseAll();
  }
  drawable->freeSurface();
  auto context = lockContext();
  if (context) {
    context->purgeResourcesUntilMemoryTo(0);
    unlockContext();
  }
}

bool PAGSurface::clearAll() {
  LockGuard autoLock(rootLocker);
  auto context = lockContext();
  if (!context) {
    return false;
  }
  auto surface = drawable->getSurface(context, false);
  if (surface == nullptr) {
    unlockContext();
    return false;
  }
  contentVersion = 0;  // 清空画布后 contentVersion 还原为初始值 0.
  auto canvas = surface->getCanvas();
  canvas->clear();
  context->flushAndSubmit();
  drawable->setTimeStamp(0);
  if (!drawable->preparePresent(context)) {
    unlockContext();
    return false;
  }
  if (drawable->needsPresentationCopy()) {
    context->flushAndSubmit();
  }
  drawable->present(context);
  unlockContext();
  return true;
}

HardwareBufferRef PAGSurface::getHardwareBuffer() {
  LockGuard autoLock(rootLocker);
  auto context = lockContext();
  if (context == nullptr) {
    return nullptr;
  }
  auto surface = drawable->getSurface(context, false);
  if (surface == nullptr) {
    unlockContext();
    return nullptr;
  }
  auto hardwareBuffer = surface->getHardwareBuffer();
  unlockContext();
  return hardwareBuffer;
}

BackendTexture PAGSurface::getFrontTexture() {
  LockGuard autoLock(rootLocker);
  auto context = lockContext();
  if (context == nullptr) {
    return {};
  }
  auto surface = drawable->getFrontSurface(context, false);
  if (surface == nullptr) {
    unlockContext();
    return {};
  }
  auto texture = surface->getBackendTexture();
  unlockContext();
  return ToPAG(texture);
}

BackendTexture PAGSurface::getBackTexture() {
  LockGuard autoLock(rootLocker);
  auto context = lockContext();
  if (context == nullptr) {
    return {};
  }
  auto surface = drawable->getSurface(context, false);
  if (surface == nullptr) {
    unlockContext();
    return {};
  }
  auto texture = surface->getBackendTexture();
  unlockContext();
  return ToPAG(texture);
}

HardwareBufferRef PAGSurface::getFrontHardwareBuffer() {
  LockGuard autoLock(rootLocker);
  auto context = lockContext();
  if (context == nullptr) {
    return nullptr;
  }
  auto surface = drawable->getFrontSurface(context, false);
  if (surface == nullptr) {
    unlockContext();
    return nullptr;
  }
  auto buffer = surface->getHardwareBuffer();
  unlockContext();
  return buffer;
}

HardwareBufferRef PAGSurface::getBackHardwareBuffer() {
  LockGuard autoLock(rootLocker);
  auto context = lockContext();
  if (context == nullptr) {
    return nullptr;
  }
  auto surface = drawable->getSurface(context, false);
  if (surface == nullptr) {
    unlockContext();
    return nullptr;
  }
  auto buffer = surface->getHardwareBuffer();
  unlockContext();
  return buffer;
}

bool PAGSurface::readPixels(ColorType colorType, AlphaType alphaType, void* dstPixels,
                            size_t dstRowBytes) {
  LockGuard autoLock(rootLocker);
  auto context = lockContext();
  if (context == nullptr) {
    return false;
  }
  auto surface = drawable->getSurface(context, true);
  if (surface == nullptr) {
    unlockContext();
    return false;
  }
  auto info = tgfx::ImageInfo::Make(surface->width(), surface->height(), ToTGFX(colorType),
                                    ToTGFX(alphaType), dstRowBytes);
  auto result = surface->readPixels(info, dstPixels);
  unlockContext();
  return result;
}

std::shared_ptr<PAGSurfaceReadback> AsyncReadPixels(std::shared_ptr<PAGSurface> surface) {
  LockGuard autoLock(surface->rootLocker);
  auto context = surface->lockContext();
  if (context == nullptr) {
    return nullptr;
  }
  auto tgfxSurface = surface->drawable->getSurface(context, true);
  if (tgfxSurface == nullptr) {
    surface->unlockContext();
    return nullptr;
  }
  bool flipY = false;
  auto readback = StartAsyncReadback(context, tgfxSurface, &flipY);
  if (readback == nullptr) {
    LOGE(
        "AsyncReadPixels() The surface does not support readback. Canvas-backed "
        "surfaces can only be read between drawing and presentation, which the PAGPlayer::flush() "
        "flow does not expose.");
    surface->unlockContext();
    return nullptr;
  }
  surface->unlockContext();
  return std::shared_ptr<PAGSurfaceReadback>(
      new PAGSurfaceReadback(std::move(surface), std::move(readback), flipY));
}

bool PAGSurface::draw(RenderCache* cache, std::shared_ptr<Graphic> graphic,
                      BackendSemaphore* signalSemaphore, bool autoClear) {
  auto context = lockContext();
  if (!context) {
    return false;
  }
  cache->prepareLayers();
  auto surface = drawable->getSurface(context, true);
  if (surface != nullptr && autoClear && contentVersion == cache->getContentVersion() &&
      !cache->sequenceCacheInvalidated()) {
    unlockContext();
    return false;
  }
  if (surface == nullptr) {
    surface = drawable->getSurface(context, false);
  }
  if (surface == nullptr) {
    unlockContext();
    return false;
  }
  cache->clearSequenceCacheInvalidation();
  cache->attachToContext(context);
  auto canvas = surface->getCanvas();
  if (autoClear) {
    canvas->clear();
  }
  onDraw(graphic, surface, cache);
  auto needsPresentationCopy = drawable->needsPresentationCopy();
  auto recording = context->flush();
  cache->detachFromContext();
  const bool submitted = SubmitRecording(context, std::move(recording),
                                         needsPresentationCopy ? nullptr : signalSemaphore);
  cache->checkSequenceDecodeFailure();
  if (!submitted) {
    contentVersion = 0;
    unlockContext();
    return false;
  }
  if (cache->hasSequenceFramePending() || cache->hasSequenceFrameUnavailable() ||
      (cache->requiresStrictSequencePublication() && cache->hasSequenceDecodeFailure())) {
    unlockContext();
    return false;
  }
  drawable->setTimeStamp(pagPlayer->getTimeStampInternal());
  if (!drawable->preparePresent(context)) {
    contentVersion = 0;
    unlockContext();
    return false;
  }
  if (needsPresentationCopy) {
    // Create the caller-owned semaphore only for an accepted window-copy submission.
    if (!SubmitRecording(context, context->flush(), signalSemaphore)) {
      contentVersion = 0;
      unlockContext();
      return false;
    }
  }
  contentVersion = cache->getContentVersion();
  drawable->present(context);
  cache->prepareNextFrame();
  unlockContext();
  return true;
}

bool PAGSurface::wait(const BackendSemaphore& waitSemaphore) {
  if (!waitSemaphore.isInitialized()) {
    return false;
  }
  auto context = lockContext();
  if (!context) {
    return false;
  }
  auto semaphore = ToTGFX(waitSemaphore);
  auto success = context->wait(semaphore);
  unlockContext();
  return success;
}

bool PAGSurface::prepare(RenderCache* cache, std::shared_ptr<Graphic> graphic) {
  auto context = lockContext();
  if (!context) {
    return false;
  }
  cache->attachToContext(context, false);
  cache->prepareLayers();
  if (graphic != nullptr) {
    graphic->prepare(cache);
  }
  cache->detachFromContext();
  unlockContext();
  return true;
}

bool PAGSurface::hitTest(RenderCache* cache, std::shared_ptr<Graphic> graphic, float x, float y) {
  if (cache == nullptr || graphic == nullptr) {
    return false;
  }
  auto context = lockContext();
  if (!context) {
    return false;
  }
  cache->attachToContext(context, false);
  auto result = graphic->hitTest(cache, x, y);
  cache->detachFromContext();
  unlockContext();
  return result;
}

bool PAGSurface::waitUntilCompleted() {
  LockGuard autoLock(rootLocker);
  auto context = lockContext();
  if (context == nullptr) {
    return false;
  }
  // On D3D12 the queue wait may mark the context as lost. Reacquire the lock afterward so that
  // loss is rejected; other backends only recheck the state supported by their device locks.
  auto healthy = Devices::WaitForQueue(context);
  unlockContext();
  if (!healthy) {
    return false;
  }
  auto relockedContext = lockContext();
  if (relockedContext == nullptr) {
    return false;
  }
  unlockContext();
  return true;
}

tgfx::Context* PAGSurface::lockContext() {
  auto device = drawable->getDevice();
  if (device == nullptr) {
    return nullptr;
  }
  auto context = pag::Devices::LockContext(device);
  if (context != nullptr && stateGuard != nullptr) {
    static_cast<ExternalStateGuard*>(stateGuard)->save(context);
  }
  return context;
}

void PAGSurface::unlockContext() {
  if (stateGuard != nullptr) {
    static_cast<ExternalStateGuard*>(stateGuard)->restore();
  }
  auto device = drawable->getDevice();
  if (device != nullptr) {
    device->unlock();
  }
}

void PAGSurface::onDraw(std::shared_ptr<Graphic> graphic, std::shared_ptr<tgfx::Surface> target,
                        RenderCache* cache) {
  Canvas canvas(target.get(), cache);
  if (graphic) {
    graphic->prepare(cache);
    graphic->draw(&canvas);
  }
}

}  // namespace pag
