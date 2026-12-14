/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2023 Tencent. All rights reserved.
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

#include "PAGAnimator.h"
#include "base/utils/Log.h"
#include "base/utils/TimeUtil.h"
#include "platform/Platform.h"
#include "rendering/utils/DisplayLinkWrapper.h"
#include "tgfx/core/Clock.h"
#include "tgfx/core/Task.h"

namespace pag {
static constexpr int AnimationTypeEnd = 1;
static constexpr int AnimationTypeRepeat = 2;
static constexpr int AnimationTypeUpdate = 3;

class AnimatorUpdateTask : public tgfx::Task {
 public:
  AnimatorUpdateTask(std::weak_ptr<PAGAnimator> animator, bool setStartTime)
      : animator(std::move(animator)), setStartTime(setStartTime) {
  }

 protected:
  void onExecute() override {
    auto strongAnimator = animator.lock();
    if (strongAnimator) {
      strongAnimator->onAsyncFlush(this, setStartTime);
    }
  }

 private:
  std::weak_ptr<PAGAnimator> animator = {};
  bool setStartTime = false;
};

static void SubmitAnimatorUpdateTask(std::shared_ptr<tgfx::Task> task) {
  tgfx::Task::Run(std::move(task));
}

class AnimationTicker {
 public:
  static AnimationTicker* GetInstance() {
    static auto& instance = *new AnimationTicker();
    return &instance;
  }

  AnimationTicker() {
    auto callback = [this] { onFrameAvailable(); };
    displayLink = DisplayLinkWrapper::Make(callback);
    if (displayLink == nullptr) {
      displayLink = Platform::Current()->createDisplayLink(callback);
    }
  }

  bool available() {
    return displayLink != nullptr;
  }

  void addAnimator(std::shared_ptr<PAGAnimator> animator) {
    {
      std::lock_guard<std::mutex> autoLock(locker);
      animators.push_back(std::move(animator));
    }
    updateDisplayLinkState();
  }

  void removeAnimator(std::shared_ptr<PAGAnimator> animator) {
    {
      std::lock_guard<std::mutex> autoLock(locker);
      auto index = std::find(animators.begin(), animators.end(), animator);
      if (index != animators.end()) {
        animators.erase(index);
      }
    }
    updateDisplayLinkState();
  }

 private:
  std::mutex locker = {};
  std::mutex displayLinkLocker = {};
  std::shared_ptr<DisplayLink> displayLink = nullptr;
  std::vector<std::shared_ptr<PAGAnimator>> animators = {};
  bool displayLinkRunning = false;

  void updateDisplayLinkState() {
    // Some headless platforms do not provide display link support. Cleanup and state transitions
    // must remain safe even when no display link was created.
    if (displayLink == nullptr) {
      return;
    }
    std::lock_guard<std::mutex> displayLinkLock(displayLinkLocker);
    bool shouldRun = false;
    {
      std::lock_guard<std::mutex> autoLock(locker);
      shouldRun = !animators.empty();
    }
    if (shouldRun == displayLinkRunning) {
      return;
    }
    displayLinkRunning = shouldRun;
    if (shouldRun) {
      displayLink->start();
    } else {
      displayLink->stop();
    }
  }

  void onFrameAvailable() {
    locker.lock();
    auto listCopy = animators;
    locker.unlock();
    for (auto& animator : listCopy) {
      if (animator.use_count() == 1) {
        animator->cancelAnimation();
        continue;
      }
      animator->advance();
    }
  }
};

std::shared_ptr<PAGAnimator> PAGAnimator::MakeFrom(std::weak_ptr<Listener> listener) {
  if (listener.expired() || !AnimationTicker::GetInstance()->available()) {
    return nullptr;
  }
  auto animator = std::shared_ptr<PAGAnimator>(new PAGAnimator(std::move(listener)));
  animator->weakThis = animator;
  return animator;
}

PAGAnimator::PAGAnimator(std::weak_ptr<Listener> listener) : weakListener(std::move(listener)) {
}

bool PAGAnimator::isSync() {
  std::lock_guard<std::mutex> autoLock(locker);
  return _isSync;
}

void PAGAnimator::setSync(bool value) {
  std::unique_lock<std::mutex> lock(locker);
  if (_isSync == value) {
    return;
  }
  _isSync = value;
  if (isEnding) {
    return;
  }
  if (task) {
    extractAndWaitTask(lock);
  }
}

int64_t PAGAnimator::duration() {
  std::lock_guard<std::mutex> autoLock(locker);
  return _duration;
}

void PAGAnimator::setDuration(int64_t duration) {
  std::unique_lock<std::mutex> lock(locker);
  if (_duration == duration) {
    return;
  }
  _duration = duration;
  if (!_isRunning) {
    if (isEnding && _duration <= 0) {
      isEnding = false;
      endingUpdatePending = false;
      endingFlushSynchronously = false;
      endingUpdateRequested = false;
      startAfterEnd = false;
      hasPendingProgress = false;
      asyncUpdateRequested = false;
      cancelAnimation();
      extractAndWaitTask(lock);
    }
    return;
  }
  if (_duration > 0) {
    startAnimation();
  } else {
    cancelAnimation();
    extractAndWaitTask(lock);
  }
}

int PAGAnimator::repeatCount() {
  std::lock_guard<std::mutex> autoLock(locker);
  return _repeatCount;
}

void PAGAnimator::setRepeatCount(int repeatCount) {
  std::lock_guard<std::mutex> autoLock(locker);
  if (repeatCount < 0) {
    repeatCount = 0;
  }
  _repeatCount = repeatCount;
  playedCount = 0;
}

double PAGAnimator::progress() {
  std::lock_guard<std::mutex> autoLock(locker);
  return _progress;
}

void PAGAnimator::setProgress(double value) {
  std::lock_guard<std::mutex> autoLock(locker);
  value = ClampProgress(value);
  if (isEnding) {
    pendingProgress = value;
    hasPendingProgress = true;
    return;
  }
  _progress = value;
  isEnded = false;
  resetStartTime();
}

bool PAGAnimator::isRunning() {
  std::lock_guard<std::mutex> autoLock(locker);
  return _isRunning;
}

void PAGAnimator::start() {
  {
    std::lock_guard<std::mutex> autoLock(locker);
    if (_isRunning) {
      return;
    }
    if (isEnding) {
      startAfterEnd = true;
      return;
    }
    _isRunning = true;
    if (isEnded) {
      isEnded = false;
      _progress = 0.0;
    }
    startAnimation();
  }
  auto listener = weakListener.lock();
  if (listener) {
    listener->onAnimationStart(this);
  }
  advance();
}

void PAGAnimator::cancel() {
  std::unique_lock<std::mutex> lock(locker);
  if (!_isRunning) {
    if (isEnding) {
      isEnding = false;
      endingUpdatePending = false;
      endingFlushSynchronously = false;
      endingUpdateRequested = false;
      startAfterEnd = false;
      hasPendingProgress = false;
      asyncUpdateRequested = false;
      cancelAnimation();
    }
    // cancel() on an already stopped animator preserves its historical non-blocking behavior.
    // An in-flight manual update remains serialized and observes any newer update request.
    return;
  }
  _isRunning = false;
  cancelAnimation();
  extractAndWaitTask(lock);
  auto listener = weakListener.lock();
  if (listener) {
    listener->onAnimationCancel(this);
  }
}

void PAGAnimator::update() {
  std::shared_ptr<AnimatorUpdateTask> updateTask = nullptr;
  {
    std::lock_guard<std::mutex> autoLock(locker);
    if (isEnding) {
      endingUpdateRequested = true;
      return;
    }
    if (_isSync) {
      updateTask = nullptr;
    } else if (isTaskRunning()) {
      if (asyncTaskRunning) {
        asyncUpdateRequested = true;
      }
      return;
    } else {
      updateTask = std::make_shared<AnimatorUpdateTask>(weakThis, false);
      task = updateTask;
      asyncTaskRunning = true;
      asyncUpdateRequested = false;
    }
  }
  if (updateTask == nullptr) {
    doUpdate(false, false);
    return;
  }
  SubmitAnimatorUpdateTask(std::move(updateTask));
}

bool PAGAnimator::isTaskRunning() const {
  if (task == nullptr) {
    return false;
  }
  auto status = task->status();
  return status != tgfx::TaskStatus::Finished && status != tgfx::TaskStatus::Canceled;
}

void PAGAnimator::extractAndWaitTask(std::unique_lock<std::mutex>& lock) {
  auto pendingTask = task;
  auto isExecutingTaskThread = asyncTaskRunning && asyncTaskThread == std::this_thread::get_id();
  asyncUpdateRequested = false;
  lock.unlock();
  if (pendingTask == nullptr) {
    return;
  }
  pendingTask->cancel();
  if (pendingTask->status() == tgfx::TaskStatus::Canceled) {
    lock.lock();
    if (task == pendingTask) {
      task = nullptr;
      asyncTaskThread = {};
      asyncTaskRunning = false;
    }
    lock.unlock();
    return;
  }
  if (isExecutingTaskThread) {
    return;
  }
  // Wait with a timeout to avoid blocking the caller thread indefinitely when the async flush task
  // is stuck (for example, when the hardware video decoder hangs inside the system layer). The task
  // remains active after a timeout so later updates cannot run concurrently with it.
  static constexpr uint64_t TASK_WAIT_TIMEOUT_US = 500 * 1000;
  if (!pendingTask->wait(TASK_WAIT_TIMEOUT_US)) {
    LOGE(
        "PAGAnimator::extractAndWaitTask(): timed out waiting for the flush task, the task will "
        "finish in the background.");
  }
}

void PAGAnimator::advance() {
  auto events = doAdvance();
  auto listener = weakListener.lock();
  if (listener == nullptr) {
    std::lock_guard<std::mutex> autoLock(locker);
    isEnding = false;
    endingUpdatePending = false;
    endingFlushSynchronously = false;
    endingUpdateRequested = false;
    startAfterEnd = false;
    hasPendingProgress = false;
    asyncUpdateRequested = false;
    cancelAnimation();
    return;
  }
  for (auto& type : events) {
    switch (type) {
      case AnimationTypeEnd: {
        listener->onAnimationEnd(this);
        bool updateAfterEnd = false;
        bool restartAfterEnd = false;
        {
          std::lock_guard<std::mutex> autoLock(locker);
          isEnding = false;
          endingUpdatePending = false;
          endingFlushSynchronously = false;
          if (hasPendingProgress) {
            _progress = pendingProgress;
            hasPendingProgress = false;
            isEnded = false;
            resetStartTime();
          }
          updateAfterEnd = endingUpdateRequested;
          endingUpdateRequested = false;
          restartAfterEnd = startAfterEnd;
          startAfterEnd = false;
        }
        if (restartAfterEnd) {
          start();
        } else if (updateAfterEnd) {
          update();
        }
        break;
      }
      case AnimationTypeRepeat:
        listener->onAnimationRepeat(this);
        break;
      case AnimationTypeUpdate:
        doUpdate(true, true);
      default:
        break;
    }
  }
}

std::vector<int> PAGAnimator::doAdvance() {
  std::unique_lock<std::mutex> lock(locker);
  if (isEnding) {
    if (endingUpdatePending || isTaskRunning()) {
      return {};
    }
    cancelAnimation();
    return {AnimationTypeEnd};
  }
  if (!_isRunning || _duration <= 0) {
    return {};
  }
  int64_t playTime;
  if (_startTime == INT64_MIN) {
    playTime =
        static_cast<int64_t>(_progress * static_cast<double>(_duration)) + playedCount * _duration;
  } else {
    playTime = tgfx::Clock::Now() - _startTime;
    auto fraction = static_cast<double>(playTime) / static_cast<double>(_duration);
    if (fraction < 0) {
      fraction = 0;
    }
    if (_repeatCount > 0 && fraction > _repeatCount) {
      fraction = _repeatCount;
    }
    _progress = ClampProgress(fraction);
  }
  auto count = static_cast<int>(playTime / _duration);
  if (!(_repeatCount > 0 && count >= _repeatCount)) {
    if (count > playedCount) {
      playedCount = count;
      return {AnimationTypeRepeat, AnimationTypeUpdate};
    }
    return {AnimationTypeUpdate};
  }
  // Set the playedCount to 0 to allow the animation to be played again.
  playedCount = 0;
  isEnded = true;
  _isRunning = false;
  isEnding = true;
  endingUpdatePending = true;
  endingFlushSynchronously = _isSync && !isTaskRunning();
  return {AnimationTypeUpdate};
}

void PAGAnimator::doUpdate(bool setStartTime, bool fromTicker) {
  std::shared_ptr<AnimatorUpdateTask> updateTask = nullptr;
  bool shouldFlushSynchronously = false;
  {
    std::lock_guard<std::mutex> autoLock(locker);
    if (isTaskRunning()) {
      if (asyncTaskRunning) {
        if (isEnding) {
          // The ending update is one-shot, so merging it into the running task is bounded and
          // keeps the end event from waiting for another vsync cycle.
          asyncUpdateRequested = true;
          endingUpdatePending = false;
        } else if (!fromTicker) {
          // A manual update() must still be merged into the running flush so the latest progress
          // is rendered once the current flush finishes, honoring the documented update() merge
          // contract even when a stuck async task kept the previous flush alive past its timeout.
          asyncUpdateRequested = true;
        }
        // Ticker-driven updates arriving while a flush is still running are dropped instead of
        // being merged into an immediate re-flush: merging made the task re-flush back-to-back
        // once a single flush took longer than one vsync period, keeping the renderer 100% busy
        // with no idle time (issue #3738). Dropping restores the throttled behavior, where the
        // next vsync tick re-drives the flush through this method.
      }
      return;
    }
    shouldFlushSynchronously = isEnding ? endingFlushSynchronously : _isSync;
    if (!shouldFlushSynchronously) {
      updateTask = std::make_shared<AnimatorUpdateTask>(weakThis, setStartTime);
      task = updateTask;
      asyncTaskRunning = true;
      asyncUpdateRequested = false;
      if (isEnding) {
        endingUpdatePending = false;
      }
    }
  }
  if (shouldFlushSynchronously) {
    auto listener = weakListener.lock();
    if (listener) {
      listener->onAnimationWillUpdate(this);
    }
    onFlush(setStartTime);
    std::lock_guard<std::mutex> autoLock(locker);
    if (isEnding) {
      endingUpdatePending = false;
    }
    return;
  }
  SubmitAnimatorUpdateTask(std::move(updateTask));
}

void PAGAnimator::onAsyncFlush(AnimatorUpdateTask* currentTask, bool setStartTime) {
  {
    std::lock_guard<std::mutex> autoLock(locker);
    if (task.get() != currentTask) {
      return;
    }
    asyncTaskThread = std::this_thread::get_id();
  }
  while (true) {
    auto listener = weakListener.lock();
    if (listener) {
      listener->onAnimationWillUpdate(this);
    }
    onFlush(setStartTime);
    setStartTime = false;
    std::lock_guard<std::mutex> autoLock(locker);
    if (task.get() != currentTask) {
      return;
    }
    if (asyncUpdateRequested) {
      asyncUpdateRequested = false;
      continue;
    }
    task = nullptr;
    asyncTaskThread = {};
    asyncTaskRunning = false;
    return;
  }
}

void PAGAnimator::onFlush(bool setStartTime) {
  auto listener = weakListener.lock();
  if (listener) {
    listener->onAnimationUpdate(this);
  }
  std::lock_guard<std::mutex> autoLock(locker);
  if (setStartTime && _startTime == INT64_MIN) {
    _startTime = tgfx::Clock::Now() -
                 static_cast<int64_t>(_progress * static_cast<double>(_duration)) -
                 playedCount * _duration;
  }
}

void PAGAnimator::startAnimation() {
  if (isAnimating || _duration <= 0) {
    return;
  }
  isAnimating = true;
  resetStartTime();
  AnimationTicker::GetInstance()->addAnimator(weakThis.lock());
}

void PAGAnimator::cancelAnimation() {
  if (!isAnimating) {
    return;
  }
  isAnimating = false;
  AnimationTicker::GetInstance()->removeAnimator(weakThis.lock());
}

void PAGAnimator::resetStartTime() {
  _startTime = INT64_MIN;
}

}  // namespace pag
