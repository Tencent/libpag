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

#include "rendering/pagx/PAGXViewModel.h"
#include <QAbstractTextDocumentLayout>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDebug>
#include <QFile>
#include <QFontMetrics>
#include <QMetaObject>
#include <QQuickItem>
#include <QQuickTextDocument>
#include <QQuickWindow>
#include <QTextCursor>
#include <QTime>
#include <QTimer>
#include <QWheelEvent>
#include <QXmlStreamReader>
#include <algorithm>
#include <cmath>
#include <limits>
#include "pag/pag.h"
#include "pagx/PAGXImporter.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/Image.h"
#include "tgfx/core/Typeface.h"

namespace pag {

// Delay before the editor height table is rebuilt after an edit, so a burst of keystrokes
// triggers a single O(blocks) rebuild instead of one per character.
constexpr int EDITOR_GEOMETRY_DEBOUNCE_MS = 300;

// Axis lock for editor wheel scrolling: the minor-axis delta is treated as gesture noise and
// zeroed only when the dominant axis is at least this many times larger, so deliberate diagonal
// scrolling (comparable axes) still passes through.
constexpr int WHEEL_AXIS_LOCK_RATIO = 2;

static void EditorLog(const QString& message) {
  qDebug().noquote() << "[PAGXEditor]" << QTime::currentTime().toString("hh:mm:ss.zzz") << message;
}

// Long data lines (e.g. embedded base64 images) are folded into short placeholders in the
// editor: the text layout engine chokes on megabyte-long lines with multi-second synchronous
// layouts, and they are useless to read or edit by hand anyway. Thresholds and marker format
// live next to the folding implementation.
constexpr qsizetype FOLD_LINE_THRESHOLD = 4096;
constexpr qsizetype FOLD_VISIBLE_EDGE = 1024;
constexpr const char* FOLD_MARKER_PREFIX = "<!--FOLDED-";

static QString BuildFoldMarker(const QString& fullLine) {
  const auto hash = QCryptographicHash::hash(fullLine.toUtf8(), QCryptographicHash::Sha1);
  return QString(FOLD_MARKER_PREFIX) + QString::fromLatin1(hash.toHex().left(16)) + "-->";
}

// Scans for the first line longer than FOLD_LINE_THRESHOLD without copying anything, so callers
// can cheaply decide whether folding (or refolding) is needed at all.
static bool HasLongLine(const QString& text) {
  qsizetype start = 0;
  while (start < text.size()) {
    auto end = text.indexOf(u'\n', start);
    if (end < 0) {
      end = text.size();
    }
    if (end - start > FOLD_LINE_THRESHOLD) {
      return true;
    }
    if (end >= text.size()) {
      break;
    }
    start = end + 1;
  }
  return false;
}

static void BuildElidedText(const QString& text, QString* elidedText,
                            QList<ElidedLine>* elidedLines) {
  elidedLines->clear();
  // Fast path: with no over-long line there is nothing to fold, so share the original text
  // (QString is copy-on-write) instead of allocating and rebuilding a byte-identical copy,
  // which would transiently double memory on large documents.
  if (!HasLongLine(text)) {
    *elidedText = text;
    return;
  }
  elidedText->clear();
  elidedText->reserve(text.size());
  qsizetype start = 0;
  while (start < text.size()) {
    auto end = text.indexOf(u'\n', start);
    if (end < 0) {
      end = text.size();
    }
    const auto lineLength = end - start;
    if (lineLength > FOLD_LINE_THRESHOLD) {
      const auto fullLine = text.mid(start, lineLength);
      const auto marker = BuildFoldMarker(fullLine);
      const auto placeholder = text.mid(start, FOLD_VISIBLE_EDGE) + marker +
                               text.mid(end - FOLD_VISIBLE_EDGE, FOLD_VISIBLE_EDGE);
      elidedLines->append({placeholder, fullLine, marker});
      elidedText->append(placeholder);
    } else {
      elidedText->append(QStringView(text).mid(start, lineLength));
    }
    if (end >= text.size()) {
      break;
    }
    elidedText->append(u'\n');
    start = end + 1;
  }
}

// Measures the widest line with the document's font so the QML editor can size its content
// without ever asking QTextDocumentLayout for the ideal width, which would force a full
// layout pass over every block and freeze the UI on large files.
static double MeasureMaxLineWidth(const QTextDocument* document, const QString& text) {
  const QFontMetrics metrics(document->defaultFont());
  double maxWidth = 0;
  qsizetype start = 0;
  while (start < text.size()) {
    auto end = text.indexOf(u'\n', start);
    if (end < 0) {
      end = text.size();
    }
    const auto width =
        metrics.horizontalAdvance(QStringView(text).mid(start, end - start).toString());
    maxWidth = qMax(maxWidth, static_cast<double>(width));
    if (end >= text.size()) {
      break;
    }
    start = end + 1;
  }
  return maxWidth;
}

PAGXViewModel::PAGXViewModel(QObject* parent) : ContentViewModel(parent) {
}

int PAGXViewModel::getWidth() const {
  return pagxWidth;
}

int PAGXViewModel::getHeight() const {
  return pagxHeight;
}

QSizeF PAGXViewModel::getLogicalContentSize() const {
  std::lock_guard<std::mutex> lock(renderMutex);
  return logicalContentSize;
}

bool PAGXViewModel::hasAnimation() const {
  return (isSeekable() && totalFrames > 1) ||
         (defaultTimeline != nullptr &&
          defaultTimeline->type() == pagx::TimelineType::StateMachine);
}

bool PAGXViewModel::isSeekable() const {
  return defaultAnimation != nullptr && defaultAnimation->playbackPeriod() > 0;
}

bool PAGXViewModel::isPlaying() const {
  return isPlaying_;
}

double PAGXViewModel::getProgress() const {
  return progress;
}

QString PAGXViewModel::getTotalFrame() const {
  return QString::number(totalFrames);
}

QString PAGXViewModel::getCurrentFrame() const {
  return QString::number(ComputeFrameIndex(progress, totalFrames));
}

QString PAGXViewModel::getDuration() const {
  if (frameRate <= 0 || totalFrames <= 1) {
    return "0";
  }
  auto durationMs = static_cast<int64_t>(static_cast<double>(totalFrames) / frameRate * 1000.0);
  return QString::number(durationMs);
}

QString PAGXViewModel::getFilePath() const {
  return QString::fromLocal8Bit(currentFilePath.data());
}

QString PAGXViewModel::getDisplayedTime() const {
  auto durationMs = getDuration().toLongLong();
  if (durationMs <= 0) {
    return "0:00";
  }
  auto displayedTimeSeconds =
      static_cast<int64_t>(std::round(progress * static_cast<double>(durationMs) / 1000.0));
  int64_t displayedSeconds = displayedTimeSeconds % 60;
  int64_t displayedMinutes = (displayedTimeSeconds / 60) % 60;
  return QString("%1:%2")
      .arg(displayedMinutes, 2, 10, QChar('0'))
      .arg(displayedSeconds, 2, 10, QChar('0'));
}

QColor PAGXViewModel::getBackgroundColor() const {
  return QColorConstants::White;
}

QSizeF PAGXViewModel::getPreferredSize() const {
  if (window == nullptr || logicalContentSize.isEmpty()) {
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

  if (logicalContentSize.height() < minHeight) {
    height = minHeight;
    width = logicalContentSize.width() * height / logicalContentSize.height();
  } else {
    height = logicalContentSize.height();
    width = logicalContentSize.width();
  }

  if (height > maxHeight) {
    width = width * maxHeight / height;
    height = maxHeight;
  }

  return {width, height};
}

int PAGXViewModel::getEditableTextLayerCount() const {
  return 0;
}

int PAGXViewModel::getEditableImageLayerCount() const {
  return 0;
}

bool PAGXViewModel::getShowVideoFrames() const {
  return false;
}

ContentViewModel::ContentType PAGXViewModel::getContentType() const {
  return ContentType::PAGX;
}

void PAGXViewModel::setWindow(QQuickWindow* win) {
  window = win;
}

bool PAGXViewModel::takeNeedsRender() {
  return needsRender.exchange(false);
}

void PAGXViewModel::markNeedsRender() {
  needsRender = true;
}

void PAGXViewModel::onViewTransformChanged() {
  markNeedsRender();
}

void PAGXViewModel::updateProgressFromRender(double newProgress, uint64_t generation) {
  QMetaObject::invokeMethod(this, "applyProgressFromRender", Qt::QueuedConnection,
                            Q_ARG(double, newProgress),
                            Q_ARG(quint64, static_cast<quint64>(generation)));
}

void PAGXViewModel::applyProgressFromRender(double newProgress, quint64 generation) {
  // Ignore a progress update from an earlier playback session; content may have been reloaded.
  if (generation != playbackGeneration.load()) {
    return;
  }
  if (std::abs(progress - newProgress) < 1e-9) {
    return;
  }
  progress = newProgress;
  Q_EMIT progressChanged(progress);
}

void PAGXViewModel::notifyPlaybackFinished(uint64_t generation) {
  QMetaObject::invokeMethod(this, "handlePlaybackFinished", Qt::QueuedConnection,
                            Q_ARG(quint64, static_cast<quint64>(generation)));
}

void PAGXViewModel::handlePlaybackFinished(quint64 generation) {
  // Ignore a finish event from an earlier playback: if the user restarted playback after the
  // event was queued, playbackGeneration has advanced and this notification is stale.
  if (generation != playbackGeneration.load()) {
    return;
  }
  setIsPlaying(false);
}

PAGXViewModel::RenderState PAGXViewModel::getRenderState() {
  std::lock_guard<std::mutex> lock(renderMutex);
  return {scene,
          defaultTimeline,
          defaultAnimation,
          defaultLoopMode,
          logicalContentSize.width(),
          logicalContentSize.height(),
          isPlaying_.load(),
          progress,
          pendingSeek.exchange(false),
          playbackGeneration.load(),
          getViewTransform(),
          totalFrames};
}

bool PAGXViewModel::hasContent() {
  std::lock_guard<std::mutex> lock(renderMutex);
  return scene != nullptr;
}

void PAGXViewModel::setIsPlaying(bool isPlaying) {
  if (!hasAnimation()) {
    isPlaying = false;
  }
  if (isPlaying_ == isPlaying) {
    return;
  }
  if (isPlaying) {
    playbackGeneration++;
  }
  isPlaying_ = isPlaying;
  Q_EMIT isPlayingChanged(isPlaying);
  // Request a render on every transition, not just on play: the render thread needs one flush to
  // observe the state change (re-arm or seek the timeline and update its transition tracker).
  needsRender = true;
  Q_EMIT requestFlush();
}

void PAGXViewModel::setProgress(double newProgress) {
  if (!isSeekable()) {
    return;
  }
  if (std::abs(progress - newProgress) < 1e-9) {
    return;
  }
  progress = newProgress;
  pendingSeek = true;
  Q_EMIT progressChanged(progress);
  needsRender = true;
  Q_EMIT requestFlush();
}

void PAGXViewModel::setShowVideoFrames(bool) {
}

// True for paths that must not be prefixed with the pagx directory: absolute POSIX paths,
// absolute Windows paths (drive letter or UNC), and URL schemes.
static bool IsAbsolutePathOrUrl(const std::string& path) {
  if (path.empty() || path[0] == '/' || path[0] == '\\') {
    return true;
  }
  if (path.find("://") != std::string::npos) {
    return true;
  }
  return path.size() >= 2 &&
         ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) &&
         path[1] == ':';
}

// Resolves relative Image/Font resource paths against the pagx file's directory, mirroring
// PAGXImporter::FromFile(). The viewer imports through FromXML() because it also needs the raw
// XML text for the source editor, and FromXML() leaves resource paths untouched: relative
// path resolution requires the file origin, which only FromFile() knows. Absolute paths and
// URLs are passed through unchanged.
static void ResolveResourcePaths(pagx::PAGXDocument* document, const std::string& pagxFilePath) {
  auto lastSlash = pagxFilePath.find_last_of("/\\");
  if (lastSlash == std::string::npos) {
    return;
  }
  auto basePath = pagxFilePath.substr(0, lastSlash + 1);
  // basePath comes from the local-encoded pagxFilePath, while the relative path is UTF-8 from the
  // XML. Join them in the QString layer and convert the result back to the local encoding tgfx's
  // narrow-char file APIs expect, so a non-ASCII pagx directory or resource name resolves on
  // Windows instead of producing a mixed-encoding path.
  const auto baseDir = QString::fromLocal8Bit(basePath.c_str());
  for (auto& node : document->nodes) {
    std::string* path = nullptr;
    if (node->nodeType() == pagx::NodeType::Image) {
      path = &static_cast<pagx::Image*>(node.get())->filePath;
    } else if (node->nodeType() == pagx::NodeType::Font) {
      path = &static_cast<pagx::Font*>(node.get())->file;
    }
    if (path != nullptr && !IsAbsolutePathOrUrl(*path)) {
      const auto relative = QString::fromUtf8(path->data(), static_cast<qsizetype>(path->size()));
      *path = std::string((baseDir + relative).toLocal8Bit());
    }
  }
}

// Registers the document's file-backed Font resources into its fontConfig, following the host
// contract documented on PAGXDocument::fontConfig(). Without this, applyLayout() resolves
// document font families (e.g. icon fonts) through the system fallback chain, and private-use
// codepoints render as arbitrary glyphs from unrelated system fonts. The file also joins the
// fallback chain because a (family, style) key holds one primary registration: unicode-range
// subset files sharing a key would otherwise overwrite each other.
static void RegisterDocumentFonts(pagx::PAGXDocument* document) {
  auto& fontConfig = document->fontConfig();
  for (auto& node : document->nodes) {
    if (node->nodeType() != pagx::NodeType::Font) {
      continue;
    }
    auto* font = static_cast<pagx::Font*>(node.get());
    if (font->file.empty()) {
      continue;
    }
    auto typeface = tgfx::Typeface::MakeFromPath(font->file);
    if (typeface == nullptr) {
      EditorLog("failed to load document font: " + QString::fromStdString(font->file));
      continue;
    }
    fontConfig.registerFont(font->file, 0, typeface->fontFamily(), typeface->fontStyle());
    fontConfig.addFallbackFont(font->file, 0);
  }
}

static bool GetContentSize(const std::shared_ptr<pagx::PAGScene>& scene, QSizeF* logicalSize,
                           QSize* displaySize) {
  if (scene == nullptr) {
    return false;
  }
  auto bounds = scene->getOutputBounds();
  if (!bounds.has_value()) {
    *displaySize = {static_cast<int>(scene->width()), static_cast<int>(scene->height())};
    *logicalSize = *displaySize;
    return true;
  }
  double width = std::ceil(static_cast<double>(bounds->width));
  double height = std::ceil(static_cast<double>(bounds->height));
  if (!std::isfinite(width) || !std::isfinite(height) || width <= 0 || height <= 0 ||
      width > std::numeric_limits<int>::max() || height > std::numeric_limits<int>::max()) {
    return false;
  }
  *logicalSize = {bounds->width, bounds->height};
  *displaySize = {static_cast<int>(width), static_cast<int>(height)};
  return true;
}

bool PAGXViewModel::loadFile(const QString& filePath) {
  // Keep the file-system path in the local 8-bit encoding: tgfx's ByteData::FromPath ultimately
  // opens the file through narrow-char fopen(), which interprets the path in the system ANSI code
  // page on Windows, so a non-ASCII pagx path must stay local-encoded here (UTF-8 would fail to
  // open the file). The UTF-8 XML resource paths are reconciled with this encoding in
  // ResolveResourcePaths(), which converts each relative path before joining it to basePath.
  auto strPath = std::string(filePath.toLocal8Bit());
  if (filePath.startsWith("file://")) {
    strPath = std::string(QUrl(filePath).toLocalFile().toLocal8Bit());
  }
  auto byteData = pag::ByteData::FromPath(strPath);
  if (byteData == nullptr) {
    clearContentOnLoadFailure();
    return false;
  }

  auto document = pagx::PAGXImporter::FromXML(byteData->data(), byteData->length());
  if (document == nullptr) {
    clearContentOnLoadFailure();
    return false;
  }
  ResolveResourcePaths(document.get(), strPath);
  RegisterDocumentFonts(document.get());
  document->applyLayout();

  auto newScene = pagx::PAGScene::Make(document);
  bool installed = false;
  {
    std::lock_guard<std::mutex> lock(renderMutex);
    installed = installDocument(document, newScene);
    if (installed) {
      currentFilePath = strPath;
    }
  }
  if (!installed) {
    clearContentOnLoadFailure();
    return false;
  }

  auto xmlString = QString::fromUtf8(reinterpret_cast<const char*>(byteData->data()),
                                     static_cast<qsizetype>(byteData->length()));
  Q_EMIT filePathChanged(QString::fromLocal8Bit(strPath.data()));
  notifyDocumentReplaced();
  Q_EMIT editableTextLayerCountChanged(0);
  Q_EMIT editableImageLayerCountChanged(0);

  // Save XML content for deferred update. The actual documentXmlText assignment happens in
  // onRenderCompleted() after the first render finishes, avoiding races between editor updates
  // and texture presentation.
  pendingXmlContent = xmlString;

  resetView();

  return true;
}

void PAGXViewModel::firstFrame() {
  if (!isSeekable()) {
    return;
  }
  setIsPlaying(false);
  setProgress(0);
}

void PAGXViewModel::lastFrame() {
  if (!isSeekable()) {
    return;
  }
  setIsPlaying(false);
  setProgress(1.0);
}

void PAGXViewModel::nextFrame() {
  if (!isSeekable()) {
    return;
  }
  setIsPlaying(false);
  auto newProgress = progress + progressPerFrame;
  if (newProgress > 1.0) {
    newProgress = 0.0;
  }
  setProgress(newProgress);
}

void PAGXViewModel::previousFrame() {
  if (!isSeekable()) {
    return;
  }
  setIsPlaying(false);
  auto newProgress = progress - progressPerFrame;
  if (newProgress < 0.0) {
    newProgress = 1.0;
  }
  setProgress(newProgress);
}

void PAGXViewModel::clearContent() {
  pagxDocument = nullptr;
  scene = nullptr;
  defaultTimeline = nullptr;
  defaultAnimation = nullptr;
  defaultLoopMode = pagx::LoopMode::Once;
  pagxWidth = 0;
  pagxHeight = 0;
  logicalContentSize = {};
}

void PAGXViewModel::clearContentOnLoadFailure() {
  {
    std::lock_guard<std::mutex> lock(renderMutex);
    clearContent();
    currentFilePath.clear();
    // Reset playback state so a prior playing session does not leave the controls stuck.
    updateAnimationState();
  }
  clearDocumentXml();
  Q_EMIT filePathChanged("");
  notifyDocumentReplaced();
}

bool PAGXViewModel::installDocument(const std::shared_ptr<pagx::PAGXDocument>& document,
                                    const std::shared_ptr<pagx::PAGScene>& newScene) {
  QSizeF logicalSize;
  QSize displaySize;
  if (!GetContentSize(newScene, &logicalSize, &displaySize)) {
    return false;
  }
  clearContent();
  pagxDocument = document;
  scene = newScene;
  resolveDefaultTimeline(document);
  logicalContentSize = logicalSize;
  pagxWidth = displaySize.width();
  pagxHeight = displaySize.height();
  updateAnimationState();
  needsRender = true;
  return true;
}

void PAGXViewModel::notifyDocumentReplaced() {
  Q_EMIT widthChanged(pagxWidth);
  Q_EMIT heightChanged(pagxHeight);
  emitContentStateReset();
  // The size change must reach the view before the flush request so the window is fitted to the new
  // preferred size before the first frame of the new content is rendered. pagxDocumentChanged is
  // connected with Qt::QueuedConnection, so tree building happens asynchronously and never blocks
  // the render.
  Q_EMIT preferredSizeChanged();
  Q_EMIT contentSizeChanged();
  Q_EMIT pagxDocumentChanged(pagxDocument, pagxDocument == nullptr ? 0 : totalFrames, isSeekable());
}

void PAGXViewModel::resolveDefaultTimeline(const std::shared_ptr<pagx::PAGXDocument>& document) {
  defaultTimeline = scene == nullptr ? nullptr : scene->getDefaultTimeline();
  defaultAnimation = nullptr;
  defaultLoopMode = pagx::LoopMode::Once;
  if (defaultTimeline == nullptr || defaultTimeline->type() != pagx::TimelineType::Animation) {
    return;
  }
  defaultAnimation = std::static_pointer_cast<pagx::PAGAnimation>(defaultTimeline);
  // The loop mode lives on the Animation node, not on the runtime timeline.
  for (auto* node : document->animations) {
    if (node == nullptr || node->nodeType() != pagx::NodeType::Animation) {
      continue;
    }
    auto* animation = static_cast<pagx::Animation*>(node);
    if (animation->id == defaultAnimation->getId()) {
      defaultLoopMode = animation->loop;
      break;
    }
  }
}

void PAGXViewModel::emitContentStateReset() {
  Q_EMIT progressChanged(0.0);
  Q_EMIT isPlayingChanged(hasAnimation());
  Q_EMIT totalFrameChanged();
  Q_EMIT hasAnimationChanged(hasAnimation());
  Q_EMIT isSeekableChanged();
}

void PAGXViewModel::updateAnimationState() {
  // The frame count follows the full playback period, not the cycle duration: a PingPong animation
  // spans a forward and a backward pass, matching the linear progress range the renderer reports.
  auto periodUs = defaultAnimation == nullptr ? 0 : defaultAnimation->playbackPeriod();
  if (periodUs > 0) {
    auto rate = defaultAnimation->frameRate();
    totalFrames = ComputeFrameCount(periodUs, rate);
    if (totalFrames < 1) {
      totalFrames = 1;
    }
    frameRate = rate;
    progressPerFrame = 1.0 / static_cast<double>(totalFrames);
  } else {
    totalFrames = 1;
    frameRate = 0.0f;
    progressPerFrame = 1.0;
  }
  progress = 0.0;
  // Bump the generation on every content rebuild so any progress or finish notification still
  // queued from the previously loaded content is treated as stale and dropped on the main thread,
  // even when the new content does not animate.
  playbackGeneration++;
  isPlaying_ = hasAnimation();
}

QString PAGXViewModel::documentXml() const {
  return documentXmlText;
}

QString PAGXViewModel::applyXmlChanges(const QString& newXml) {
  auto xmlBytes = newXml.toUtf8();
  auto document = pagx::PAGXImporter::FromXML(reinterpret_cast<const uint8_t*>(xmlBytes.data()),
                                              static_cast<size_t>(xmlBytes.length()));
  if (document == nullptr) {
    return tr("Failed to parse XML: invalid syntax or structure");
  }
  // The editor text carries the original relative resource paths, so an Apply rebuild needs the
  // same resolution and font registration as the initial load.
  ResolveResourcePaths(document.get(), currentFilePath);
  RegisterDocumentFonts(document.get());
  document->applyLayout();

  auto newScene = pagx::PAGScene::Make(document);
  {
    std::lock_guard<std::mutex> lock(renderMutex);
    if (!installDocument(document, newScene)) {
      return tr("Failed to build PAGScene from XML document");
    }
  }

  notifyDocumentReplaced();
  // loadFile relies on resetView() for this; Apply keeps the current view transform.
  Q_EMIT requestFlush();

  // A successful Apply establishes a new discard baseline: clear the editor document's undo
  // history so discardToBaseline reverts to the applied content, not to an earlier state.
  if (highlighter != nullptr) {
    highlighter->document()->clearUndoRedoStacks();
  }

  return {};  // Empty string means success
}

QString PAGXViewModel::saveXmlToFile(const QString& xml) {
  if (currentFilePath.empty()) {
    return tr("No file path specified");
  }
  QFile file(QString::fromLocal8Bit(currentFilePath.data()));
  if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
    return tr("Failed to open file for writing: %1").arg(file.errorString());
  }
  auto xmlBytes = xml.toUtf8();
  qint64 bytesWritten = file.write(xmlBytes);
  if (bytesWritten != xmlBytes.length()) {
    return tr("Failed to write all data to file");
  }
  file.close();

  return {};  // Empty string means success
}

QString PAGXViewModel::validateXml(const QString& xml) const {
  QXmlStreamReader reader(xml);
  while (!reader.atEnd()) {
    reader.readNext();
    if (reader.hasError()) {
      return tr("Line %1, column %2: %3")
          .arg(reader.lineNumber())
          .arg(reader.columnNumber())
          .arg(reader.errorString());
    }
  }
  return {};  // Empty string means the XML is well-formed
}

void PAGXViewModel::attachHighlighter(QObject* quickTextDocument) {
  auto* quickDocument = qobject_cast<QQuickTextDocument*>(quickTextDocument);
  if (quickDocument == nullptr) {
    return;
  }
  auto* document = quickDocument->textDocument();
  // QQuickTextEdit only builds text nodes for blocks inside the viewport when this flag is
  // set, and Qt sets it in setText() only for documents over 10000 characters. The chunked
  // loader bypasses setText, so enable it explicitly: without the flag every scroll frame
  // rebuilds text nodes for the ENTIRE document, which stalls the UI for seconds.
  if (auto* editorItem = qobject_cast<QQuickItem*>(quickDocument->parent())) {
    editorItem->setFlag(QQuickItem::ItemObservesViewport, true);
  }
  // The highlighter is owned by this ViewModel (not by the persistent editor document), so it
  // is destroyed together with the ViewModel when the view type switches away from PAGX. This
  // avoids leaking a highlighter onto the long-lived document and, on repeated pagx->pag->pagx
  // switches, accumulating many highlighters that each run a full rehighlight on every edit.
  if (highlighter == nullptr) {
    highlighter = new XmlDocumentHighlighter(this);
  }
  if (highlighter->document() != document) {
    highlighter->setDocument(document);
  }
  if (editorDocument != document) {
    if (editorDocument != nullptr) {
      disconnect(editorDocument, &QTextDocument::contentsChange, this,
                 &PAGXViewModel::onEditorContentsChange);
    }
    editorDocument = document;
    if (document != nullptr) {
      connect(document, &QTextDocument::contentsChange, this,
              &PAGXViewModel::onEditorContentsChange);
    }
    rebuildEditorGeometry();
  }
}

void PAGXViewModel::onEditorContentsChange() {
  // The chunked loader refreshes the table itself at load completion; contents arriving while
  // a load is running belong to that load, not to user edits.
  if (loaderTimer != nullptr && loaderTimer->isActive()) {
    return;
  }
  if (editorGeometryTimer == nullptr) {
    editorGeometryTimer = new QTimer(this);
    editorGeometryTimer->setSingleShot(true);
    editorGeometryTimer->setInterval(EDITOR_GEOMETRY_DEBOUNCE_MS);
    connect(editorGeometryTimer, &QTimer::timeout, this, &PAGXViewModel::rebuildEditorGeometry);
  }
  editorGeometryTimer->start();
}

void PAGXViewModel::rebuildEditorGeometry() {
  if (editorGeometryTimer != nullptr) {
    editorGeometryTimer->stop();
  }
  QVector<qreal> tops = {};
  qreal minLineHeight = 0;
  if (editorDocument != nullptr) {
    auto* layout = editorDocument->documentLayout();
    tops.reserve(editorDocument->blockCount() + 1);
    qreal y = 0;
    for (auto block = editorDocument->begin(); block.isValid(); block = block.next()) {
      tops.append(y);
      const auto blockHeight = layout->blockBoundingRect(block).height();
      if (blockHeight > 0 && (minLineHeight == 0 || blockHeight < minLineHeight)) {
        minLineHeight = blockHeight;
      }
      y += blockHeight;
    }
    tops.append(y);
  }
  if (tops == editorBlockTops) {
    return;
  }
  editorBlockTops = std::move(tops);
  editorBaseLineHeight = minLineHeight;
  Q_EMIT editorGeometryChanged();
}

qreal PAGXViewModel::editorContentHeight() const {
  return editorBlockTops.isEmpty() ? 0 : editorBlockTops.last();
}

qreal PAGXViewModel::editorLineHeight() const {
  return editorBaseLineHeight;
}

int PAGXViewModel::editorLineCount() const {
  return editorBlockTops.isEmpty() ? 0 : static_cast<int>(editorBlockTops.size()) - 1;
}

qreal PAGXViewModel::editorLineTopY(int line) const {
  if (line <= 0 || editorBlockTops.isEmpty()) {
    return 0;
  }
  if (line >= editorLineCount()) {
    return editorBlockTops.last();
  }
  return editorBlockTops[line];
}

int PAGXViewModel::editorLineAtY(qreal y) const {
  if (editorBlockTops.size() < 2) {
    return 0;
  }
  if (y <= 0) {
    return 0;
  }
  if (y >= editorBlockTops.last()) {
    return static_cast<int>(editorBlockTops.size()) - 2;
  }
  const auto upper = std::upper_bound(editorBlockTops.cbegin(), editorBlockTops.cend(), y);
  return static_cast<int>(upper - editorBlockTops.cbegin()) - 1;
}

bool PAGXViewModel::refreshEditorRendering(QObject* textEditItem) {
  auto* item = qobject_cast<QQuickItem*>(textEditItem);
  if (item == nullptr) {
    return false;
  }
  // QQuickTextEdit::updateWholeDocument() is a private slot reachable through the meta object by
  // name but not through public Qt API; it marks all cached text nodes dirty and rebuilds only
  // the ones intersecting the viewport. Probe the slot once and remember the result: a Qt upgrade
  // that removes it would otherwise make invokeMethod log "No such method" on every scroll frame.
  static int methodProbe = -1;  // -1 unprobed, 0 missing, 1 present
  if (methodProbe < 0) {
    methodProbe = item->metaObject()->indexOfMethod("updateWholeDocument()") >= 0 ? 1 : 0;
    if (methodProbe == 0) {
      EditorLog("updateWholeDocument is unavailable; editor blank-band recovery is disabled");
    }
  }
  if (methodProbe == 0) {
    return false;
  }
  return QMetaObject::invokeMethod(item, "updateWholeDocument");
}

void PAGXViewModel::lockWheelAxis(QObject* flickable) {
  if (flickable != nullptr) {
    flickable->installEventFilter(this);
  }
}

bool PAGXViewModel::eventFilter(QObject* watched, QEvent* event) {
  if (event->type() != QEvent::Wheel || forwardingLockedWheelEvent) {
    return ContentViewModel::eventFilter(watched, event);
  }
  auto* wheel = static_cast<QWheelEvent*>(event);
  auto pixelDelta = wheel->pixelDelta();
  auto angleDelta = wheel->angleDelta();
  // Pick the dominant axis from whichever delta the device fills (trackpads use pixelDelta, mouse
  // wheels use angleDelta). Only lock when the gesture is near-axis-aligned, so a deliberate
  // diagonal scroll (comparable axes) keeps both components.
  const QPoint reference = !pixelDelta.isNull() ? pixelDelta : angleDelta;
  if (reference.x() == 0 || reference.y() == 0) {
    return ContentViewModel::eventFilter(watched, event);
  }
  const bool verticalDominant = qAbs(reference.y()) >= qAbs(reference.x());
  const int major = verticalDominant ? qAbs(reference.y()) : qAbs(reference.x());
  const int minor = verticalDominant ? qAbs(reference.x()) : qAbs(reference.y());
  if (minor * WHEEL_AXIS_LOCK_RATIO > major) {
    return ContentViewModel::eventFilter(watched, event);
  }
  if (verticalDominant) {
    pixelDelta.setX(0);
    angleDelta.setX(0);
  } else {
    pixelDelta.setY(0);
    angleDelta.setY(0);
  }
  // Preserve the pointing device so the trackpad gesture is not misread as a mouse wheel, and
  // copy the original timestamp: QQuickFlickable derives scroll velocity from inter-event time,
  // and a zero timestamp makes it fall back to its own clock on a different time base, which
  // either drops a frame's displacement or produces wrong flick inertia when locked and
  // untouched events interleave within one gesture.
  QWheelEvent locked(wheel->position(), wheel->globalPosition(), pixelDelta, angleDelta,
                     wheel->buttons(), wheel->modifiers(), wheel->phase(), wheel->isInverted(),
                     wheel->source(), wheel->pointingDevice());
  locked.setTimestamp(wheel->timestamp());
  forwardingLockedWheelEvent = true;
  QCoreApplication::sendEvent(watched, &locked);
  forwardingLockedWheelEvent = false;
  // Mirror the replacement event's accepted state onto the original so Flickable can still
  // decline it at a content edge and let an outer handler take over, instead of the lock
  // swallowing it unconditionally. Still return true: the original must not fall through to
  // Flickable a second time, or the minor-axis delta would be reprocessed.
  wheel->setAccepted(locked.isAccepted());
  return true;
}

void PAGXViewModel::loadEditorText(QObject* quickTextDocument, const QString& text) {
  // A new load must abort any in-progress chunked load; otherwise a pending timer tick would
  // append the previous file's remaining chunk onto the new content (loaderDocument is the same
  // persistent document). Reset the loader state so appendEditorChunk cannot resume with it.
  if (loaderTimer != nullptr) {
    loaderTimer->stop();
  }
  loaderText.clear();
  loaderOffset = 0;
  loaderChunkCount = 0;
  loaderMaxLineWidth = 0;
  loaderChunkSize = 64 * 1024;
  loaderDocument = nullptr;
  warmupDocument = nullptr;
  warmupBlockNumber = 0;
  auto* quickDocument = qobject_cast<QQuickTextDocument*>(quickTextDocument);
  if (quickDocument == nullptr) {
    Q_EMIT editorLoadFinished(0);
    return;
  }
  auto* document = quickDocument->textDocument();
  QString textToLoad = text;
  BuildElidedText(text, &textToLoad, &elidedLines);
  constexpr qsizetype SMALL_DOCUMENT_THRESHOLD = 256 * 1024;
  if (textToLoad.size() <= SMALL_DOCUMENT_THRESHOLD) {
    QElapsedTimer timer;
    timer.start();
    document->setPlainText(textToLoad);
    const auto setMs = timer.restart();
    document->clearUndoRedoStacks();
    const auto maxLineWidth = MeasureMaxLineWidth(document, textToLoad);
    EditorLog(QString("loadEditorText: small path done, setPlainText=%1ms measure=%2ms "
                      "maxLineWidth=%3")
                  .arg(setMs)
                  .arg(timer.elapsed())
                  .arg(maxLineWidth));
    rebuildEditorGeometry();
    Q_EMIT editorLoadFinished(maxLineWidth);
    return;
  }
  // Replacing the whole text at once would make the attached highlighter rehighlight every
  // block synchronously and freeze the UI for seconds on large files, so large documents are
  // appended in chunks instead: each insert only rehighlights its own range.
  loaderElapsed.start();
  loaderDocument = document;
  warmupDocument = document;
  warmupBlockNumber = 0;
  loaderText = textToLoad;
  loaderOffset = 0;
  loaderChunkCount = 0;
  loaderMaxLineWidth = 0;
  document->clear();
  if (loaderTimer == nullptr) {
    loaderTimer = new QTimer(this);
    // A 16ms gap between chunks keeps the UI (loading overlay animation, canvas) at ~60fps
    // while the load is running on the main thread; QTextDocument is not thread-safe so the
    // inserts cannot move to a worker thread.
    loaderTimer->setInterval(16);
    connect(loaderTimer, &QTimer::timeout, this, &PAGXViewModel::appendEditorChunk);
  }
  loaderTimer->start();
}

void PAGXViewModel::appendEditorChunk() {
  if (loaderDocument == nullptr) {
    loaderTimer->stop();
    loaderText.clear();
    Q_EMIT editorLoadFinished(loaderMaxLineWidth);
    return;
  }
  QElapsedTimer tickTimer;
  tickTimer.start();
  auto end = qMin(loaderText.size(), loaderOffset + loaderChunkSize);
  if (end < loaderText.size()) {
    // Cut on a line boundary so every chunk holds complete lines and the highlighter's
    // cross-line states stay consistent.
    const auto newLine = loaderText.lastIndexOf(u'\n', end);
    if (newLine > loaderOffset) {
      end = newLine + 1;
    } else {
      // No line boundary within the window: a single line longer than ChunkSize (e.g. an
      // embedded base64 payload). Extend the chunk to the end of that line so the line is
      // inserted in ONE piece; growing it across chunks would relayout the whole line after
      // every insert, which is quadratic in the line length (multi-second stalls per chunk
      // for megabyte-long lines, as seen in the [PAGXEditor] logs).
      const auto nextNewLine = loaderText.indexOf(u'\n', end);
      end = nextNewLine < 0 ? loaderText.size() : nextNewLine + 1;
    }
  }
  const auto chunk = QStringView(loaderText).mid(loaderOffset, end - loaderOffset).toString();
  loaderMaxLineWidth = qMax(loaderMaxLineWidth, MeasureMaxLineWidth(loaderDocument, chunk));
  QTextCursor cursor(loaderDocument);
  cursor.movePosition(QTextCursor::End);
  cursor.beginEditBlock();
  cursor.insertText(chunk);
  cursor.endEditBlock();
  ++loaderChunkCount;
  Q_EMIT editorLoadProgress(static_cast<double>(end) / static_cast<double>(loaderText.size()));
  loaderOffset = end;
  // Viewport-observing rendering only lays out blocks that enter the viewport, but
  // QTextDocumentLayout::hitTest walks blocks sequentially and lays out every one it passes,
  // so the first click on a far-away line would stall for about a second. Warm layouts up
  // while loading instead.
  warmupLayouts(512);
  // Pace the load against the frame budget: shrink the chunk when a tick overruns so the
  // UI (overlay animation, canvas) stays responsive, and grow it when there is headroom.
  const auto tickMs = tickTimer.elapsed();
  if (tickMs > 33) {
    loaderChunkSize = qMax<qsizetype>(24 * 1024, loaderChunkSize / 2);
  } else if (tickMs < 12) {
    loaderChunkSize = qMin<qsizetype>(256 * 1024, loaderChunkSize * 2);
  }
  if (loaderOffset >= loaderText.size()) {
    loaderTimer->stop();
    loaderText.clear();
    loaderDocument->clearUndoRedoStacks();
    // Finish the remaining blocks now, while the loading overlay still covers the editor:
    // the user never sees a partially warmed document.
    warmupLayouts(std::numeric_limits<int>::max());
    // Refresh the geometry table while the overlay still hides the editor, so the restored
    // scroll position and the gutter line up with the real block heights from the first frame.
    rebuildEditorGeometry();
    EditorLog(QString("appendEditorChunk: chunked load finished, chunks=%1 totalMs=%2 "
                      "maxLineWidth=%3 warmupBlocks=%4")
                  .arg(loaderChunkCount)
                  .arg(loaderElapsed.elapsed())
                  .arg(loaderMaxLineWidth)
                  .arg(warmupBlockNumber));
    Q_EMIT editorLoadFinished(loaderMaxLineWidth);
  }
}

void PAGXViewModel::warmupLayouts(int maxBlocks) {
  if (warmupDocument == nullptr) {
    return;
  }
  auto* layout = warmupDocument->documentLayout();
  for (auto i = 0; i < maxBlocks; ++i) {
    const auto block = warmupDocument->findBlockByNumber(warmupBlockNumber);
    if (!block.isValid()) {
      // Not inserted yet (during loading) or all blocks are warmed up.
      return;
    }
    layout->blockBoundingRect(block);
    ++warmupBlockNumber;
  }
}

bool PAGXViewModel::elideBroken(const QString& editorText) const {
  if (elidedLines.isEmpty()) {
    return false;
  }
  qsizetype start = 0;
  while (start < editorText.size()) {
    auto end = editorText.indexOf(u'\n', start);
    if (end < 0) {
      end = editorText.size();
    }
    const auto line = QStringView(editorText).mid(start, end - start);
    auto intact = false;
    for (const auto& elided : elidedLines) {
      if (line == QStringView(elided.placeholder)) {
        intact = true;
        break;
      }
    }
    // A folded line is restorable only when it still matches its placeholder verbatim. Deleting
    // the whole line, or replacing it with entirely new content, is a legitimate edit and leaves
    // no trace of the placeholder. But an edit that keeps a recognizable fragment of a placeholder
    // (its unique marker, or its head/tail edge) while no longer matching it exactly means the
    // folded payload can no longer be mapped back: restoreElidedLines would keep the mangled line
    // and silently corrupt the data. Checking against the real per-line marker (a content hash),
    // rather than the bare marker prefix, also avoids misreading a hand-written comment that merely
    // begins with the prefix as a broken fold.
    if (!intact) {
      for (const auto& elided : elidedLines) {
        const auto placeholder = QStringView(elided.placeholder);
        const auto edge = qMin<qsizetype>(FOLD_VISIBLE_EDGE, placeholder.size());
        if (line.contains(QStringView(elided.marker)) ||
            (line.size() >= edge &&
             (line.startsWith(placeholder.left(edge)) || line.endsWith(placeholder.right(edge))))) {
          return true;
        }
      }
    }
    if (end >= editorText.size()) {
      break;
    }
    start = end + 1;
  }
  return false;
}

bool PAGXViewModel::hasUnfoldedLongLine(const QString& editorText) const {
  // Folded placeholders are always shorter than FOLD_LINE_THRESHOLD (two FOLD_VISIBLE_EDGE
  // fragments plus a short marker), so any editor line still over the threshold is a genuinely
  // long line the loader never folded (e.g. pasted mid-edit) and warrants a refold.
  return HasLongLine(editorText);
}

QString PAGXViewModel::restoreElidedLines(const QString& editorText) const {
  if (elidedLines.isEmpty()) {
    return editorText;
  }
  QString result;
  result.reserve(editorText.size() * 2);
  qsizetype start = 0;
  while (start < editorText.size()) {
    auto end = editorText.indexOf(u'\n', start);
    if (end < 0) {
      end = editorText.size();
    }
    const auto line = QStringView(editorText).mid(start, end - start);
    const ElidedLine* match = nullptr;
    for (const auto& elided : elidedLines) {
      if (line == QStringView(elided.placeholder)) {
        match = &elided;
        break;
      }
    }
    if (match != nullptr) {
      result.append(match->fullLine);
    } else {
      result.append(line);
    }
    if (end >= editorText.size()) {
      break;
    }
    result.append(u'\n');
    start = end + 1;
  }
  return result;
}

bool PAGXViewModel::discardToBaseline(QObject* quickTextDocument) {
  auto* quickDocument = qobject_cast<QQuickTextDocument*>(quickTextDocument);
  if (quickDocument == nullptr) {
    return false;
  }
  auto* document = quickDocument->textDocument();
  if (!document->isUndoAvailable()) {
    return false;
  }
  while (document->isUndoAvailable()) {
    document->undo();
  }
  return true;
}

void PAGXViewModel::clearDocumentXml() {
  documentXmlText.clear();
  pendingXmlContent.clear();
  Q_EMIT documentXmlChanged();
}

void PAGXViewModel::onRenderCompleted() {
  if (pendingXmlContent.isEmpty()) {
    return;
  }
  documentXmlText = std::move(pendingXmlContent);
  pendingXmlContent.clear();
  Q_EMIT documentXmlChanged();
}

}  // namespace pag
