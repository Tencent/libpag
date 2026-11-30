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

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <ostream>
#include <string>
#include <vector>
#include "pagx/FontConfig.h"
#include "pagx/PAGXDocument.h"
#include "pagx/SystemFonts.h"
#include "pagx/VideoExporter.h"
#include "pagx/nodes/Layer.h"
#include "pagx/utils/VerifyUtils.h"
#include "tgfx/core/Typeface.h"

namespace pagx::cli {

/** Returns an error stream prefixed with "<command>: error: " for one diagnostic message. */
std::ostream& CommandError(const std::string& command);

/** Parses an integer or numerator/denominator frame rate within VideoExporter's supported limits. */
bool ParseVideoFrameRate(const char* text, VideoFrameRate* frameRate);

/** Returns the equivalent frame rate reduced by its greatest common divisor. */
VideoFrameRate NormalizeVideoFrameRate(const VideoFrameRate& frameRate);

/** Returns an integer or numerator/denominator frame rate for encoder arguments and diagnostics. */
std::string FormatVideoFrameRate(const VideoFrameRate& frameRate);

inline size_t FindLastPathSeparator(const std::string& path) {
  auto slash = path.rfind('/');
  auto backslash = path.rfind('\\');
  if (slash == std::string::npos) return backslash;
  if (backslash == std::string::npos) return slash;
  return std::max(slash, backslash);
}

/**
 * Resolves a fallback font specifier to a Typeface. Accepts either a font file path (containing
 * a path separator or ending with a known font extension) or a font name in "family[,style]" format.
 */
inline std::shared_ptr<tgfx::Typeface> ResolveFallbackTypeface(const std::string& specifier) {
  bool isFilePath =
      specifier.find('/') != std::string::npos || specifier.find('\\') != std::string::npos;
  if (!isFilePath) {
    auto dot = specifier.rfind('.');
    if (dot != std::string::npos) {
      auto ext = specifier.substr(dot);
      for (auto& ch : ext) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
      }
      isFilePath =
          ext == ".ttf" || ext == ".otf" || ext == ".ttc" || ext == ".woff" || ext == ".woff2";
    }
  }
  if (isFilePath) {
    return tgfx::Typeface::MakeFromPath(specifier);
  }
  auto commaPos = specifier.find(',');
  auto family = commaPos != std::string::npos ? specifier.substr(0, commaPos) : specifier;
  auto style = commaPos != std::string::npos ? specifier.substr(commaPos + 1) : std::string();
  return SystemFonts::ResolveTypeface(family, style);
}

/**
 * Parses an integer option within the inclusive range, rejecting overflow and trailing characters.
 * Returns false without modifying value when the input is invalid.
 */
inline bool ParseIntOption(const char* text, long minValue, long maxValue, long* value) {
  char* endPtr = nullptr;
  errno = 0;
  auto parsed = strtol(text, &endPtr, 10);
  if (errno != 0 || endPtr == text || *endPtr != '\0' || parsed < minValue || parsed > maxValue) {
    return false;
  }
  *value = parsed;
  return true;
}

/**
 * Parses a finite floating-point option with an inclusive or exclusive lower bound. Returns false
 * without modifying value when the input is invalid or overflows.
 */
inline bool ParseFloatOption(const char* text, float minValue, bool includeMin, float* value) {
  char* endPtr = nullptr;
  errno = 0;
  auto parsed = strtof(text, &endPtr);
  if (errno != 0 || endPtr == text || *endPtr != '\0' || !std::isfinite(parsed) ||
      (includeMin ? parsed < minValue : parsed <= minValue)) {
    return false;
  }
  *value = parsed;
  return true;
}

/**
 * Parses a "#RRGGBB" or "#RRGGBBAA" color into normalized float components. The leading '#' is
 * optional. Returns false when the string is not a valid color, leaving the outputs untouched.
 */
inline bool ParseHexColor(const std::string& hex, float* red, float* green, float* blue,
                          float* alpha) {
  std::string color = hex;
  if (!color.empty() && color[0] == '#') {
    color = color.substr(1);
  }
  if (color.size() != 6 && color.size() != 8) {
    return false;
  }
  char* endPtr = nullptr;
  unsigned long value = strtoul(color.c_str(), &endPtr, 16);
  if (endPtr != color.c_str() + color.size()) {
    return false;
  }
  if (color.size() == 8) {
    *red = static_cast<float>((value >> 24) & 0xFF) / 255.0f;
    *green = static_cast<float>((value >> 16) & 0xFF) / 255.0f;
    *blue = static_cast<float>((value >> 8) & 0xFF) / 255.0f;
    *alpha = static_cast<float>(value & 0xFF) / 255.0f;
  } else {
    *red = static_cast<float>((value >> 16) & 0xFF) / 255.0f;
    *green = static_cast<float>((value >> 8) & 0xFF) / 255.0f;
    *blue = static_cast<float>(value & 0xFF) / 255.0f;
    *alpha = 1.0f;
  }
  return true;
}

/**
 * Extracts the file extension from a path (without the dot) in lowercase, or returns an empty
 * string if none.
 */
inline std::string GetFileExtension(const std::string& path) {
  auto dot = path.rfind('.');
  if (dot != std::string::npos) {
    auto ext = path.substr(dot + 1);
    for (auto& ch : ext) {
      ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return ext;
  }
  return {};
}

/**
 * Replaces the file extension in a path with a new extension. If the path has no extension, appends
 * the new extension.
 */
inline std::string ReplaceExtension(const std::string& path, const std::string& newExt) {
  auto slash = FindLastPathSeparator(path);
  auto dot = path.rfind('.');
  // Only a dot inside the file name separates the extension; the dots of "./" or "../" belong to
  // the directory component, and a dot right after the separator starts a dot file, not an
  // extension.
  if (dot != std::string::npos && (slash == std::string::npos || dot > slash + 1)) {
    return path.substr(0, dot + 1) + newExt;
  }
  return path + "." + newExt;
}

/**
 * Extracts the directory part of a path (including trailing slash), or returns "./" if none.
 */
inline std::string GetDirectory(const std::string& path) {
  auto slash = FindLastPathSeparator(path);
  if (slash != std::string::npos) {
    return path.substr(0, slash + 1);
  }
  return "./";
}

/**
 * True when `path` is already absolute (POSIX `/...`) or a Windows drive path
 * (`C:/...` / `C:\...`), or carries an explicit scheme (`data:` / `http(s):`).
 * Such paths must not be re-rooted against a base directory.
 */
inline bool IsAbsoluteOrSchemePath(const std::string& path) {
  if (path.empty()) {
    return false;
  }
  if (path[0] == '/' || path[0] == '\\') {
    return true;  // POSIX absolute (or UNC).
  }
  if (path.size() >= 2 && path[1] == ':' &&
      ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'))) {
    return true;  // Windows drive-absolute, e.g. C:/dir.
  }
  // Explicit scheme such as data: or http(s):, which is self-contained.
  if (path.rfind("data:", 0) == 0 || path.rfind("http://", 0) == 0 ||
      path.rfind("https://", 0) == 0) {
    return true;
  }
  return false;
}

/**
 * Joins a base directory (expected to end with a slash) and a referenced path.
 * Absolute / scheme-qualified references are returned unchanged so they are not
 * incorrectly re-rooted against the base directory (e.g. `./` + `/Users/x.svg`
 * → `.//Users/x.svg`).
 */
inline std::string JoinPath(const std::string& baseDir, const std::string& path) {
  if (IsAbsoluteOrSchemePath(path)) {
    return path;
  }
  return baseDir + path;
}

/**
 * Extracts the base name from a path (filename without directory and extension).
 */
inline std::string GetBaseName(const std::string& path) {
  auto slash = FindLastPathSeparator(path);
  auto base = (slash != std::string::npos) ? path.substr(slash + 1) : path;
  auto dot = base.rfind('.');
  if (dot != std::string::npos) {
    return base.substr(0, dot);
  }
  return base;
}

inline std::string EscapeJson(const std::string& input) {
  std::string result = {};
  result.reserve(input.size() + 16);
  for (char ch : input) {
    switch (ch) {
      case '"':
        result += "\\\"";
        break;
      case '\\':
        result += "\\\\";
        break;
      case '\n':
        result += "\\n";
        break;
      case '\r':
        result += "\\r";
        break;
      case '\t':
        result += "\\t";
        break;
      case '\b':
        result += "\\b";
        break;
      case '\f':
        result += "\\f";
        break;
      default:
        if (static_cast<unsigned char>(ch) < 0x20) {
          char buf[8] = {};
          snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned char>(ch));
          result += buf;
        } else {
          result += ch;
        }
        break;
    }
  }
  return result;
}

#ifdef _WIN32
/** Converts a UTF-8 string to UTF-16; returns an empty string when the input is not valid UTF-8. */
std::wstring UTF8ToWide(const std::string& value);

/**
 * Quotes one argv item using the CommandLineToArgvW / Microsoft C runtime rules. CreateProcessW
 * receives the command line directly, so cmd.exe metacharacters never get a chance to execute.
 */
std::wstring QuoteWindowsArg(const std::wstring& value);
#endif

/**
 * Loads a PAGX document from a file. Prints load errors and warnings to stderr using the given
 * command name as prefix. Returns nullptr on failure.
 */
std::shared_ptr<PAGXDocument> LoadDocument(const std::string& filePath, const std::string& command);

/**
 * Applies layout to mount lazy imports, reports newly collected errors, and checks that the document
 * is ready for rendering. Returns false if layout failed or active imports remain unresolved.
 */
bool PrepareDocumentForRendering(PAGXDocument* document, const FontConfig* fontConfig,
                                 const std::string& command);

/**
 * Loads font files and fallback typefaces into a FontConfig. Prints errors to stderr using the
 * given command name as prefix. Returns false on failure.
 */
bool LoadFontConfig(FontConfig* fontConfig, const std::vector<std::string>& fontFiles,
                    const std::vector<std::string>& fallbacks, const std::string& command);

/**
 * Converts the document's text into pre-shaped glyph runs so that it renders without the original
 * fonts. Registers the document's own <Font> resources plus the given fallback specifiers for
 * shaping, runs layout, and writes the resulting glyph outlines back into the document.
 *
 * Prints messages to stderr using the given command name as prefix. Returns false when a font
 * source cannot be loaded and the document still requires a font; a source that cannot be loaded
 * while the document requires no font at all is reported and skipped, and the call continues.
 */
bool EmbedFonts(PAGXDocument* document, const std::vector<std::string>& fallbacks,
                const std::string& command);

/**
 * Writes a string to a file. Prints errors to stderr using the given command name as prefix.
 * On success, prints a "wrote <path>" message to stdout and returns true.
 */
bool WriteStringToFile(const std::string& content, const std::string& filePath,
                       const std::string& command);

}  // namespace pagx::cli
