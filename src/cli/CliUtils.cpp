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

#include "cli/CliUtils.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include "pagx/PAGImporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/nodes/Font.h"
#include "renderer/FontEmbedder.h"

namespace pagx::cli {

std::shared_ptr<PAGXDocument> LoadDocument(const std::string& filePath,
                                           const std::string& command) {
  std::shared_ptr<PAGXDocument> document = nullptr;
  if (PAGImporter::DetectFormat(filePath) == PAGFormat::PAGv4) {
    document = PAGImporter::LoadFromPAG(filePath);
  } else {
    document = PAGXImporter::FromFile(filePath);
  }
  if (document == nullptr) {
    std::cerr << command << ": failed to load '" << filePath << "'\n";
    return nullptr;
  }
  for (auto& error : document->errors) {
    std::cerr << command << ": warning: " << error << "\n";
  }
  return document;
}

int FontOptions::ParseArgument(int argc, char* argv[], int* index, const std::string& command) {
  std::string arg = argv[*index];
  if (arg != "--font" && arg != "--font-key" && arg != "--fallback") {
    return 0;
  }
  if (*index + 1 >= argc) {
    std::cerr << command << ": " << arg << " requires an argument\n";
    return -1;
  }
  auto value = std::string(argv[++*index]);
  if (arg == "--font") {
    FontSpec spec = {};
    if (!ParseFontPath(value, &spec.path, &spec.ttcIndex)) {
      std::cerr << command << ": invalid font '" << value
                << "', expected <path> or <path>#<ttcIndex>\n";
      return -1;
    }
    fonts.push_back(spec);
    return 1;
  }
  if (arg == "--font-key") {
    if (fonts.empty()) {
      std::cerr << command << ": --font-key requires a preceding --font\n";
      return -1;
    }
    auto separator = value.find('|');
    if (separator == std::string::npos || separator == 0) {
      std::cerr << command << ": invalid font key '" << value << "', expected <family>|<style>\n";
      return -1;
    }
    fonts.back().family = value.substr(0, separator);
    fonts.back().style = value.substr(separator + 1);
    return 1;
  }
  fallbacks.push_back(value);
  return 1;
}

std::vector<std::string> FontOptions::ToArguments() const {
  std::vector<std::string> args = {};
  for (auto& font : fonts) {
    args.push_back("--font");
    auto specifier = font.path;
    if (font.ttcIndex != 0) {
      specifier += "#" + std::to_string(font.ttcIndex);
    }
    args.push_back(std::move(specifier));
    if (!font.family.empty()) {
      args.push_back("--font-key");
      args.push_back(font.family + "|" + font.style);
    }
  }
  for (auto& fallback : fallbacks) {
    args.push_back("--fallback");
    args.push_back(fallback);
  }
  return args;
}

bool LoadFontConfig(FontConfig* fontConfig, const std::vector<FontSpec>& fonts,
                    const std::vector<std::string>& fallbacks, const std::string& command) {
  for (const auto& font : fonts) {
    auto typeface = tgfx::Typeface::MakeFromPath(font.path, font.ttcIndex);
    if (typeface == nullptr) {
      std::cerr << command << ": failed to load font '" << font.path;
      if (font.ttcIndex != 0) {
        std::cerr << "#" << font.ttcIndex;
      }
      std::cerr << "'\n";
      return false;
    }
    if (font.family.empty()) {
      fontConfig->registerFont(font.path, font.ttcIndex, typeface->fontFamily(),
                               typeface->fontStyle());
    } else {
      fontConfig->registerFont(font.path, font.ttcIndex, font.family, font.style);
    }
  }
  auto failedFallbacks = RegisterFallbackFonts(fontConfig, fallbacks);
  for (const auto& fallbackStr : failedFallbacks) {
    std::cerr << command << ": fallback font '" << fallbackStr << "' not found\n";
  }
  return true;
}

bool EmbedFonts(PAGXDocument* document, const std::vector<std::string>& fallbacks,
                const std::string& command) {
  // Start from the document's own fallback chain: the HTML importer records the CSS font-family
  // stacks there, and applyLayout below replaces the whole config with the one passed in.
  FontConfig fontConfig = document->fontConfig();
  if (!LoadFontConfig(&fontConfig, {}, fallbacks, command)) {
    return false;
  }
  // A source file is the only record of the family/style it provides, so a missing one cannot be
  // proven unused while any Text still asks for a font: shaping would silently fall back to a
  // substituted font with different outlines. Only a document that needs no font at all can skip
  // such a source.
  // A source file is the only record of the family/style it provides, so a missing one cannot
  // be proven unused while any Text still asks for a font: shaping would silently fall back to
  // a substituted font with different outlines. Only a document that needs no font at all can
  // skip such a source.
  bool requiresFonts = !document->getRequiredFonts().empty();
  auto failedFiles = RegisterDocumentFontFiles(document, &fontConfig);
  for (const auto& fontFile : failedFiles) {
    if (requiresFonts) {
      std::cerr << command << ": failed to load font '" << fontFile << "'\n";
      return false;
    }
    std::cerr << command << ": failed to load font '" << fontFile
              << "', skipped because the document needs no font\n";
  }
  FontEmbedder::ClearEmbeddedGlyphRuns(document);
  document->applyLayout(&fontConfig);
  FontEmbedder embedder = {};
  if (!embedder.embed(document)) {
    std::cerr << command << ": font embedding failed\n";
    return false;
  }
  return true;
}

bool WriteStringToFile(const std::string& content, const std::string& filePath,
                       const std::string& command) {
  auto tempPath = filePath + ".tmp";
  {
    std::ofstream out(tempPath);
    if (!out.is_open()) {
      std::cerr << command << ": failed to write '" << filePath
                << "' (creating temp file failed)\n";
      return false;
    }
    out << content;
    out.close();
    if (out.fail()) {
      std::cerr << command << ": failed to write '" << filePath << "' (writing temp file failed)\n";
      std::remove(tempPath.c_str());
      return false;
    }
  }
  std::error_code ec;
  std::filesystem::rename(tempPath, filePath, ec);
  if (ec) {
    std::cerr << command << ": failed to write '" << filePath
              << "' (replacing output file failed)\n";
    std::remove(tempPath.c_str());
    return false;
  }
  std::cout << command << ": wrote " << filePath << "\n";
  return true;
}

}  // namespace pagx::cli
