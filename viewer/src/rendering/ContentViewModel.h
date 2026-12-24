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

#include <QColor>
#include <QObject>
#include <QSizeF>
#include <QString>
#include <QVariantList>
#include <cstdint>
#include <memory>
#include <mutex>

namespace pag {

/**
 * Centered fit of a content rectangle inside a surface: the uniform scale applied to the content and
 * the top-left offset of the scaled content inside the surface.
 */
struct ContentFit {
  double scale = 1.0;
  double offsetX = 0.0;
  double offsetY = 0.0;
};

/**
 * Computes the centered fit of contentWidth x contentHeight into surfaceWidth x surfaceHeight.
 * Every renderer and every gesture inverse-mapping must share this mapping: if they disagree, zoom
 * anchors and pan distances silently drift apart. Returns a scale of 1 and zero offsets when either
 * size is not positive.
 */
ContentFit ComputeContentFit(double contentWidth, double contentHeight, double surfaceWidth,
                             double surfaceHeight);

/**
 * 将微秒周期换算为四舍五入后的帧数，非正周期或帧率返回零。
 */
int64_t ComputeFrameCount(int64_t periodUs, double frameRate);

/**
 * 将线性播放进度映射到有效帧索引，无有效帧时返回零。
 */
int64_t ComputeFrameIndex(double progress, int64_t totalFrames);

/**
 * Abstract ViewModel base class for content views. Holds all playback and file state, exposing
 * it to QML via Q_PROPERTY bindings. Subclasses implement format-specific logic.
 */
class ContentViewModel : public QObject {
  Q_OBJECT

 public:
  enum class ContentType {
    PAG,
    PAGX,
  };
  Q_ENUM(ContentType)

  Q_PROPERTY(int width READ getWidth NOTIFY widthChanged)
  Q_PROPERTY(int height READ getHeight NOTIFY heightChanged)
  Q_PROPERTY(bool hasAnimation READ hasAnimation NOTIFY hasAnimationChanged)
  /// True when the content has a time base that supports progress and frame seeking. PAG files do
  /// once a file is loaded; PAGX files only when their default timeline is an animation. Content
  /// driven by a PAGX state machine plays continuously but exposes no progress, duration or frames.
  Q_PROPERTY(bool isSeekable READ isSeekable NOTIFY isSeekableChanged)
  Q_PROPERTY(bool isPlaying READ isPlaying WRITE setIsPlaying NOTIFY isPlayingChanged)
  Q_PROPERTY(double progress READ getProgress WRITE setProgress NOTIFY progressChanged)
  Q_PROPERTY(QString totalFrame READ getTotalFrame NOTIFY totalFrameChanged)
  Q_PROPERTY(QString currentFrame READ getCurrentFrame NOTIFY progressChanged)
  Q_PROPERTY(QString duration READ getDuration NOTIFY totalFrameChanged)
  Q_PROPERTY(QString filePath READ getFilePath NOTIFY filePathChanged)
  Q_PROPERTY(QString displayedTime READ getDisplayedTime NOTIFY progressChanged)
  Q_PROPERTY(QColor backgroundColor READ getBackgroundColor NOTIFY filePathChanged)
  Q_PROPERTY(QSizeF preferredSize READ getPreferredSize NOTIFY preferredSizeChanged)
  Q_PROPERTY(int editableTextLayerCount READ getEditableTextLayerCount NOTIFY
                 editableTextLayerCountChanged)
  Q_PROPERTY(int editableImageLayerCount READ getEditableImageLayerCount NOTIFY
                 editableImageLayerCountChanged)
  Q_PROPERTY(bool showVideoFrames READ getShowVideoFrames WRITE setShowVideoFrames)
  Q_PROPERTY(ContentType contentType READ getContentType CONSTANT)
  Q_PROPERTY(double zoomScale READ zoomScale NOTIFY zoomScaleChanged)
  Q_PROPERTY(QVariantList markers READ getMarkers NOTIFY markersChanged)

  explicit ContentViewModel(QObject* parent = nullptr) : QObject(parent) {
  }

  virtual int getWidth() const = 0;
  virtual int getHeight() const = 0;
  virtual QSizeF getLogicalContentSize() const {
    return QSizeF(getWidth(), getHeight());
  }
  virtual bool hasAnimation() const = 0;
  virtual bool isSeekable() const = 0;
  virtual bool isPlaying() const = 0;
  virtual double getProgress() const = 0;
  virtual QString getTotalFrame() const = 0;
  virtual QString getCurrentFrame() const = 0;
  virtual QString getDuration() const = 0;
  virtual QString getFilePath() const = 0;
  virtual QString getDisplayedTime() const = 0;
  virtual QColor getBackgroundColor() const = 0;
  virtual QSizeF getPreferredSize() const = 0;
  virtual int getEditableTextLayerCount() const = 0;
  virtual int getEditableImageLayerCount() const = 0;
  virtual bool getShowVideoFrames() const = 0;
  virtual ContentType getContentType() const = 0;
  virtual QVariantList getMarkers() const {
    return {};
  }

  virtual void setIsPlaying(bool isPlaying) = 0;
  virtual void setProgress(double progress) = 0;
  virtual void setShowVideoFrames(bool isShow) = 0;

  Q_INVOKABLE virtual bool loadFile(const QString& filePath) = 0;
  Q_INVOKABLE virtual void firstFrame() = 0;
  Q_INVOKABLE virtual void lastFrame() = 0;
  Q_INVOKABLE virtual void nextFrame() = 0;
  Q_INVOKABLE virtual void previousFrame() = 0;

  struct ViewTransform {
    double zoomScale = 1.0;
    double offsetX = 0.0;
    double offsetY = 0.0;
  };

  /// Returns the current zoom scale factor.
  double zoomScale() const;

  /// Returns a snapshot of the current view transform (zoom + pan offset).
  ViewTransform getViewTransform() const;

  /// Inverse-maps the anchor from current physical viewport pixels to the transform's render surface,
  /// then applies the zoom factor. viewportSize is the current physical viewport size.
  void zoomAt(double factor, double anchorX, double anchorY, const QSizeF& viewportSize);

  /// Inverse-maps the delta from current physical viewport pixels to the transform's render surface,
  /// then pans the view. viewportSize is the current physical viewport size.
  void panBy(double deltaX, double deltaY, const QSizeF& viewportSize);

  /// Resets the view transform to the default (no zoom, no pan).
  void resetView();

  /// Records the size of the render surface the transform is applied to. Called whenever the
  /// drawable surface is created or resized; a non-positive size clears the record.
  void setSurfaceSize(const QSizeF& size);

  /// Adjusts the pan offset to preserve the content point at the viewport center while keeping the
  /// user zoom. Only the pan math lives here; the new surface size must be recorded separately with
  /// setSurfaceSize(). All parameters are in pixels.
  void adjustForSurfaceResize(double oldSurfaceWidth, double oldSurfaceHeight,
                              double newSurfaceWidth, double newSurfaceHeight, double contentWidth,
                              double contentHeight);

  Q_SIGNAL void isPlayingChanged(bool isPlaying);
  Q_SIGNAL void hasAnimationChanged(bool hasAnimation);
  Q_SIGNAL void isSeekableChanged();
  Q_SIGNAL void progressChanged(double progress);
  Q_SIGNAL void filePathChanged(const QString& filePath);
  Q_SIGNAL void editableTextLayerCountChanged(int count);
  Q_SIGNAL void editableImageLayerCountChanged(int count);
  Q_SIGNAL void widthChanged(int width);
  Q_SIGNAL void heightChanged(int height);
  Q_SIGNAL void totalFrameChanged();
  Q_SIGNAL void preferredSizeChanged();
  Q_SIGNAL void requestFlush();
  Q_SIGNAL void contentSizeChanged();
  Q_SIGNAL void zoomScaleChanged(double value);
  Q_SIGNAL void markersChanged();

 protected:
  virtual void onViewTransformChanged() {
  }

 private:
  void notifyViewTransformChanged(double newZoomScale);

  mutable std::mutex viewTransformMutex = {};
  ViewTransform viewTransform = {};
  // Protected by viewTransformMutex; tracks the transform's surface, not the last delivered texture.
  QSizeF surfaceSize = {};
};

}  // namespace pag
