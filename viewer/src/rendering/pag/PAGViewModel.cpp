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

#include "rendering/pag/PAGViewModel.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QQuickWindow>
#include "pag/file.h"
#include "tgfx/core/Clock.h"
#include "version.h"

namespace pag {

static QString formatMarkerTime(double seconds) {
  if (seconds < 0) {
    seconds = 0;
  }
  auto totalMilliseconds = static_cast<int64_t>(std::llround(seconds * 1000.0));
  auto minutes = totalMilliseconds / 60000;
  auto remainingMs = totalMilliseconds % 60000;
  auto secs = remainingMs / 1000;
  auto millis = remainingMs % 1000;
  return QString("%1:%2.%3")
      .arg(minutes, 2, 10, QChar('0'))
      .arg(secs, 2, 10, QChar('0'))
      .arg(millis, 3, 10, QChar('0'));
}

static bool isInternalMarker(const std::string& comment) {
  auto text = QString::fromStdString(comment).trimmed();
  if (text.startsWith("#editable")) {
    return true;
  }
  if (text.startsWith("{")) {
    QJsonParseError error;
    auto document = QJsonDocument::fromJson(text.toUtf8(), &error);
    if (error.error == QJsonParseError::NoError && document.isObject()) {
      auto object = document.object();
      if (object.contains("videoTrack") || object.contains("CachePolicy")) {
        return true;
      }
    }
  }
  return false;
}

static void appendMarker(QVariantList* markers, const Marker* marker, double frameRate,
                         double totalFrames, const QString& source, const QString& layerName,
                         bool useLocalToGlobal, PAGLayer* layer) {
  if (marker == nullptr || frameRate <= 0 || totalFrames <= 0 ||
      isInternalMarker(marker->comment)) {
    return;
  }
  auto startTimeUs = static_cast<int64_t>(std::llround(marker->startTime * 1000000.0 / frameRate));
  if (useLocalToGlobal && layer != nullptr) {
    startTimeUs = layer->localTimeToGlobal(startTimeUs);
  }
  auto durationUs = static_cast<int64_t>(std::llround(marker->duration * 1000000.0 / frameRate));
  auto startSeconds = static_cast<double>(startTimeUs) / 1000000.0;
  auto durationSeconds = static_cast<double>(durationUs) / 1000000.0;
  auto progress = startSeconds / (totalFrames / frameRate);
  if (progress < 0.0 || progress > 1.0) {
    return;
  }
  QVariantMap item;
  item["source"] = source;
  item["layerName"] = layerName;
  item["startTime"] = startSeconds;
  item["duration"] = durationSeconds;
  item["startTimeText"] = formatMarkerTime(startSeconds);
  item["progress"] = progress;
  item["comment"] = QString::fromStdString(marker->comment);
  markers->append(item);
}

static void collectLayerMarkers(PAGLayer* layer, double frameRate, double totalFrames,
                                QVariantList* result) {
  if (layer == nullptr) {
    return;
  }
  if (!layer->markers().empty()) {
    auto layerName = QString::fromStdString(layer->layerName());
    for (const auto* marker : layer->markers()) {
      appendMarker(result, marker, frameRate, totalFrames, "layer", layerName, true, layer);
    }
  }
  if (layer->layerType() == LayerType::PreCompose) {
    auto composition = static_cast<PAGComposition*>(layer);
    for (int index = 0; index < composition->numChildren(); ++index) {
      collectLayerMarkers(composition->getLayerAt(index).get(), frameRate, totalFrames, result);
    }
  }
}

static QVariantList collectMarkers(const std::shared_ptr<PAGFile>& pagFile) {
  QVariantList result;
  if (pagFile == nullptr) {
    return result;
  }
  auto frameRate = static_cast<double>(pagFile->frameRate());
  auto totalFrames = static_cast<double>(pagFile->getFile()->duration());
  for (const auto* marker : pagFile->markers()) {
    appendMarker(&result, marker, frameRate, totalFrames, "root", "", false, nullptr);
  }
  for (const auto* marker : pagFile->audioMarkers()) {
    appendMarker(&result, marker, frameRate, totalFrames, "audio", "", false, nullptr);
  }
  for (int index = 0; index < pagFile->numChildren(); ++index) {
    collectLayerMarkers(pagFile->getLayerAt(index).get(), frameRate, totalFrames, &result);
  }
  return result;
}

static void reportPAGFileInfo(const std::shared_ptr<PAGFile>& pagFile, size_t length) {
  QVariantMap map;
  map["Event"] = "OPEN_PAG";
  map["FileSize"] = QString::number(length);
  map["PAGLayerCount"] = QString::number(pagFile->numChildren());
  map["VideoCompositionCount"] = QString::number(pagFile->numVideos());
  map["PAGTextLayerCount"] = QString::number(pagFile->numTexts());
  map["PAGImageLayerCount"] = QString::number(pagFile->numImages());
  qDebug() << map;
}

PAGViewModel::PAGViewModel(QObject* parent) : ContentViewModel(parent) {
  pagPlayer = std::make_unique<PAGPlayer>();
  audioPlayer = std::make_unique<PAGAudioPlayer>();
  connect(audioPlayer.get(), &PAGAudioPlayer::audioTimeChanged, this,
          &PAGViewModel::audioTimeChanged, Qt::QueuedConnection);
}

int PAGViewModel::getWidth() const {
  if (pagFile == nullptr) {
    return 0;
  }
  return pagFile->width();
}

int PAGViewModel::getHeight() const {
  if (pagFile == nullptr) {
    return 0;
  }
  return pagFile->height();
}

bool PAGViewModel::hasAnimation() const {
  return true;
}

bool PAGViewModel::isSeekable() const {
  return pagFile != nullptr;
}

int PAGViewModel::getEditableTextLayerCount() const {
  return editableTextLayerCount;
}

int PAGViewModel::getEditableImageLayerCount() const {
  return editableImageLayerCount;
}

QString PAGViewModel::getTotalFrame() const {
  if (pagFile == nullptr) {
    return "0";
  }
  auto totalFrames = ComputeFrameCount(pagPlayer->duration(), pagFile->frameRate());
  return QString::number(totalFrames);
}

QString PAGViewModel::getCurrentFrame() const {
  return QString::number(ComputeFrameIndex(getProgress(), getTotalFrame().toLongLong()));
}

bool PAGViewModel::isPlaying() const {
  return isPlaying_;
}

bool PAGViewModel::getShowVideoFrames() const {
  if (pagPlayer == nullptr) {
    return false;
  }
  return pagPlayer->videoEnabled();
}

ContentViewModel::ContentType PAGViewModel::getContentType() const {
  return ContentType::PAG;
}

QVariantList PAGViewModel::getMarkers() const {
  return markers;
}

QString PAGViewModel::getDuration() const {
  if (pagPlayer == nullptr) {
    return "0";
  }
  return QString::number(pagPlayer->duration() / 1000);
}

double PAGViewModel::getProgress() const {
  std::lock_guard<std::mutex> lock(progressMutex);
  return progress;
}

QString PAGViewModel::getFilePath() const {
  if (pagFile == nullptr) {
    return "";
  }
  return QString::fromLocal8Bit(pagFile->path().data());
}

QString PAGViewModel::getDisplayedTime() const {
  int64_t displayedTime =
      static_cast<int64_t>(std::round(getProgress() * getDuration().toLongLong() / 1000.0));
  int64_t displayedSeconds = displayedTime % 60;
  int64_t displayedMinutes = (displayedTime / 60) % 60;
  return QString("%1:%2")
      .arg(displayedMinutes, 2, 10, QChar('0'))
      .arg(displayedSeconds, 2, 10, QChar('0'));
}

QColor PAGViewModel::getBackgroundColor() const {
  if (pagFile == nullptr) {
    return QColorConstants::Black;
  }
  auto color = pagFile->getFile()->getRootLayer()->composition->backgroundColor;
  return QColor::fromRgb((int32_t)color.red, (int32_t)color.green, (int32_t)color.blue);
}

QSizeF PAGViewModel::getPreferredSize() const {
  int pagWidth = getWidth();
  int pagHeight = getHeight();
  if (window == nullptr || pagWidth == 0 || pagHeight == 0) {
    return {0, 0};
  }
  auto screen = window->screen();
  if (screen == nullptr) {
    return {0, 0};
  }
  QSize screenSize = screen->availableVirtualSize();
  qreal maxHeight = screenSize.height() * 0.8;
  qreal minHeight = window->minimumHeight();
  qreal width = 0;
  qreal height = 0;

  if (pagHeight < minHeight) {
    height = minHeight;
    width = pagWidth * height / pagHeight;
  } else {
    height = pagHeight;
    width = pagWidth;
  }

  if (height > maxHeight) {
    width = width * maxHeight / height;
    height = maxHeight;
  }

  return {width, height};
}

void PAGViewModel::setWindow(QQuickWindow* win) {
  window = win;
}

PAGPlayer* PAGViewModel::getPAGPlayer() const {
  return pagPlayer.get();
}

PAGFile* PAGViewModel::getPAGFile() const {
  return pagFile.get();
}

void PAGViewModel::setIsPlaying(bool isPlaying) {
  if (this->isPlaying_ == isPlaying) {
    return;
  }
  audioPlayer->setIsPlaying(isPlaying);
  this->isPlaying_ = isPlaying;
  Q_EMIT isPlayingChanged(isPlaying);
  if (isPlaying) {
    Q_EMIT requestFlush();
  }
}

void PAGViewModel::setShowVideoFrames(bool isShow) {
  if (pagPlayer == nullptr) {
    return;
  }
  pagPlayer->setVideoEnabled(isShow);
}

void PAGViewModel::setProgress(double progress) {
  progress = std::clamp(progress, 0.0, 1.0);
  double currentProgress = 0.0;
  {
    std::lock_guard<std::mutex> lock(progressMutex);
    currentProgress = this->progress;
  }
  if (std::abs(currentProgress - progress) < 1e-9) {
    return;
  }
  // Pause around the seek so the audio reader flushes its buffer and the playback clock restarts
  // from the new position. This matches slider-drag behavior and avoids stale audio samples
  // pulling playback back to the old position (or to 0).
  auto wasPlaying = isPlaying_.load();
  if (wasPlaying) {
    setIsPlaying(false);
  }
  setProgressInternal(progress, true);
  if (wasPlaying) {
    setIsPlaying(true);
  }
}

bool PAGViewModel::loadFile(const QString& filePath) {
  auto strPath = std::string(filePath.toLocal8Bit());
  if (filePath.startsWith("file://")) {
    strPath = std::string(QUrl(filePath).toLocalFile().toLocal8Bit());
  }
  auto byteData = pag::ByteData::FromPath(strPath);
  if (byteData == nullptr) {
    Q_EMIT filePathChanged("");
    return false;
  }

  auto newPagFile = pag::PAGFile::Load(byteData->data(), byteData->length());
  if (newPagFile == nullptr) {
    Q_EMIT filePathChanged("");
    return false;
  }

  setIsPlaying(false);
  pagFile = newPagFile;
  pagFile->getFile()->path = strPath;
  pagPlayer->setComposition(pagFile);
  audioPlayer->setComposition(pagFile);
  auto denominator = pagFile->frameRate() * pagFile->duration() / 1000000;
  progressPerFrame = denominator > 0 ? 1.0 / denominator : 0.0;
  markers = collectMarkers(pagFile);
  Q_EMIT markersChanged();
  Q_EMIT fileChanged(pagFile->getFile());
  Q_EMIT filePathChanged(QString::fromLocal8Bit(strPath.data()));
  Q_EMIT pagFileChanged(pagFile);
  Q_EMIT widthChanged(getWidth());
  Q_EMIT heightChanged(getHeight());
  Q_EMIT totalFrameChanged();
  Q_EMIT hasAnimationChanged(hasAnimation());
  Q_EMIT isSeekableChanged();
  Q_EMIT preferredSizeChanged();
  Q_EMIT contentSizeChanged();
  audioPlayer->setVolume(1.0f);
  setProgressInternal(0, true);
  setIsPlaying(true);

  editableTextLayerCount = static_cast<int>(pagFile->getEditableIndices(LayerType::Text).size());
  editableImageLayerCount = static_cast<int>(pagFile->getEditableIndices(LayerType::Image).size());
  Q_EMIT editableTextLayerCountChanged(editableTextLayerCount);
  Q_EMIT editableImageLayerCountChanged(editableImageLayerCount);

  reportPAGFileInfo(pagFile, byteData->length());

  resetView();

  return true;
}

void PAGViewModel::firstFrame() {
  setIsPlaying(false);
  setProgress(0);
}

void PAGViewModel::lastFrame() {
  setIsPlaying(false);
  setProgress(1);
}

void PAGViewModel::nextFrame() {
  setIsPlaying(false);
  double currentProgress = 0.0;
  {
    std::lock_guard<std::mutex> lock(progressMutex);
    currentProgress = progress;
  }
  auto newProgress = currentProgress + progressPerFrame;
  if (newProgress > 1) {
    newProgress = 0.0;
  }
  setProgress(newProgress);
}

void PAGViewModel::previousFrame() {
  setIsPlaying(false);
  double currentProgress = 0.0;
  {
    std::lock_guard<std::mutex> lock(progressMutex);
    currentProgress = progress;
  }
  auto newProgress = currentProgress - progressPerFrame;
  if (newProgress < 0) {
    newProgress = 1.0;
  }
  setProgress(newProgress);
}

bool PAGViewModel::hasAudio() const {
  return audioPlayer != nullptr && !audioPlayer->isEmpty();
}

void PAGViewModel::setProgressInternal(double progress, bool isAudioSeek) {
  if (isAudioSeek) {
    audioPlayer->setProgress(progress);
  }
  pagPlayer->setProgress(progress);
  {
    std::lock_guard<std::mutex> lock(progressMutex);
    this->progress = progress;
  }
  Q_EMIT progressChanged(progress);
  Q_EMIT requestFlush();
}

}  // namespace pag
