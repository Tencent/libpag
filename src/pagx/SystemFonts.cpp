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

#include "SystemFonts.h"

#if defined(__APPLE__)

#include <CoreFoundation/CoreFoundation.h>
#include <CoreText/CoreText.h>
#include <set>

namespace pagx {

static std::string StringFromCFString(CFStringRef cfString) {
  if (cfString == nullptr) {
    return {};
  }
  CFIndex length = CFStringGetLength(cfString);
  CFIndex maxSize = CFStringGetMaximumSizeForEncoding(length, kCFStringEncodingUTF8) + 1;
  std::string result(static_cast<size_t>(maxSize), '\0');
  if (!CFStringGetCString(cfString, result.data(), maxSize, kCFStringEncodingUTF8)) {
    return {};
  }
  result.resize(strlen(result.c_str()));
  return result;
}

static std::string StringFromCFURL(CFURLRef cfURL) {
  if (cfURL == nullptr) {
    return {};
  }
  CFStringRef cfPath = CFURLCopyFileSystemPath(cfURL, kCFURLPOSIXPathStyle);
  if (cfPath == nullptr) {
    return {};
  }
  auto path = StringFromCFString(cfPath);
  CFRelease(cfPath);
  return path;
}

static FontLocation GetFontLocationFromDescriptor(CTFontDescriptorRef descriptor) {
  // Get the PostScript name and family name from the descriptor to identify the exact face.
  CTFontRef ctFont = CTFontCreateWithFontDescriptor(descriptor, 0.0, nullptr);
  if (ctFont == nullptr) {
    return {};
  }
  CFStringRef psName = CTFontCopyPostScriptName(ctFont);
  auto cfURL = static_cast<CFURLRef>(CTFontCopyAttribute(ctFont, kCTFontURLAttribute));
  CFRelease(ctFont);

  if (cfURL == nullptr) {
    cfURL = static_cast<CFURLRef>(CTFontDescriptorCopyAttribute(descriptor, kCTFontURLAttribute));
  }
  if (cfURL == nullptr) {
    if (psName != nullptr) {
      CFRelease(psName);
    }
    return {};
  }

  FontLocation location = {};
  location.path = StringFromCFURL(cfURL);

  // Read fontFamily from the descriptor (no Typeface creation needed).
  auto cfFamily = static_cast<CFStringRef>(
      CTFontDescriptorCopyAttribute(descriptor, kCTFontFamilyNameAttribute));
  if (cfFamily != nullptr) {
    location.fontFamily = StringFromCFString(cfFamily);
    CFRelease(cfFamily);
  }
  auto cfStyle = static_cast<CFStringRef>(
      CTFontDescriptorCopyAttribute(descriptor, kCTFontStyleNameAttribute));
  if (cfStyle != nullptr) {
    location.fontStyle = StringFromCFString(cfStyle);
    CFRelease(cfStyle);
  }

  // Determine the face index within a TTC file by enumerating all descriptors for the same URL
  // and matching by PostScript name.
  if (psName != nullptr) {
    CFArrayRef allDescriptors = CTFontManagerCreateFontDescriptorsFromURL(cfURL);
    if (allDescriptors != nullptr) {
      CFIndex total = CFArrayGetCount(allDescriptors);
      for (CFIndex j = 0; j < total; j++) {
        auto desc = static_cast<CTFontDescriptorRef>(CFArrayGetValueAtIndex(allDescriptors, j));
        auto name =
            static_cast<CFStringRef>(CTFontDescriptorCopyAttribute(desc, kCTFontNameAttribute));
        if (name != nullptr) {
          if (CFStringCompare(name, psName, 0) == kCFCompareEqualTo) {
            location.ttcIndex = static_cast<int>(j);
            CFRelease(name);
            break;
          }
          CFRelease(name);
        }
      }
      CFRelease(allDescriptors);
    }
    CFRelease(psName);
  }
  CFRelease(cfURL);
  return location;
}

std::vector<FontLocation> SystemFonts::FallbackTypefaces() {
  CTFontRef defaultFont = CTFontCreateWithName(CFSTR("Helvetica"), 12.0, nullptr);
  if (defaultFont == nullptr) {
    defaultFont = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, 12.0, nullptr);
  }
  if (defaultFont == nullptr) {
    return {};
  }

  CFArrayRef languages = CFLocaleCopyPreferredLanguages();
  CFArrayRef cascadeList = CTFontCopyDefaultCascadeListForLanguages(defaultFont, languages);
  CFRelease(defaultFont);
  if (languages != nullptr) {
    CFRelease(languages);
  }
  if (cascadeList == nullptr) {
    return {};
  }

  CFIndex count = CFArrayGetCount(cascadeList);
  std::vector<FontLocation> fallbacks = {};
  fallbacks.reserve(static_cast<size_t>(count));
  std::set<std::string> loadedPaths = {};

  // The cascade list is ordered by the user's language preferences. For fonts sharing the same
  // file (e.g., PingFang SC/TC/HK in PingFang.ttc), only the first one matching the preferred
  // language is kept.
  for (CFIndex i = 0; i < count; i++) {
    auto descriptor = static_cast<CTFontDescriptorRef>(CFArrayGetValueAtIndex(cascadeList, i));
    if (descriptor == nullptr) {
      continue;
    }
    auto location = GetFontLocationFromDescriptor(descriptor);
    if (location.path.empty() || loadedPaths.count(location.path) > 0) {
      continue;
    }
    loadedPaths.insert(location.path);
    fallbacks.push_back(std::move(location));
  }
  CFRelease(cascadeList);
  return fallbacks;
}

std::vector<FontFamilyEntry> SystemFonts::AllFontFamilies() {
  CFArrayRef familyNames = CTFontManagerCopyAvailableFontFamilyNames();
  if (familyNames == nullptr) {
    return {};
  }

  std::vector<FontFamilyEntry> entries = {};
  CFIndex familyCount = CFArrayGetCount(familyNames);
  entries.reserve(static_cast<size_t>(familyCount));

  // Build a reusable mandatory-attributes set containing only kCTFontFamilyNameAttribute so that
  // CTFontDescriptorCreateMatchingFontDescriptors returns every descriptor whose family name
  // matches exactly — i.e. every member of the family.
  // Uses CTFontDescriptorCreateMatchingFontDescriptors instead of
  // CTFontManagerCopyAvailableMembersOfFontFamily for consistency with the descriptor-based
  // workflow; both produce equivalent family-member sets.
  const void* mandatoryKeys[] = {kCTFontFamilyNameAttribute};
  CFSetRef mandatoryAttributes =
      CFSetCreate(kCFAllocatorDefault, mandatoryKeys, 1, &kCFTypeSetCallBacks);
  if (mandatoryAttributes == nullptr) {
    CFRelease(familyNames);
    return {};
  }

  for (CFIndex i = 0; i < familyCount; i++) {
    auto cfFamilyName = static_cast<CFStringRef>(CFArrayGetValueAtIndex(familyNames, i));
    if (cfFamilyName == nullptr) {
      continue;
    }
    auto familyStr = StringFromCFString(cfFamilyName);
    if (familyStr.empty()) {
      continue;
    }

    FontFamilyEntry entry = {};
    entry.family = std::move(familyStr);

    const void* attrKeys[] = {kCTFontFamilyNameAttribute};
    const void* attrValues[] = {cfFamilyName};
    CFDictionaryRef attributes =
        CFDictionaryCreate(kCFAllocatorDefault, attrKeys, attrValues, 1,
                           &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (attributes != nullptr) {
      CTFontDescriptorRef familyDescriptor = CTFontDescriptorCreateWithAttributes(attributes);
      CFRelease(attributes);
      if (familyDescriptor != nullptr) {
        CFArrayRef members =
            CTFontDescriptorCreateMatchingFontDescriptors(familyDescriptor, mandatoryAttributes);
        CFRelease(familyDescriptor);
        if (members != nullptr) {
          CFIndex memberCount = CFArrayGetCount(members);
          std::set<std::string> seenStyles = {};
          entry.styles.reserve(static_cast<size_t>(memberCount));

          for (CFIndex j = 0; j < memberCount; j++) {
            auto descriptor = static_cast<CTFontDescriptorRef>(CFArrayGetValueAtIndex(members, j));
            if (descriptor == nullptr) {
              continue;
            }
            auto cfStyle = static_cast<CFStringRef>(
                CTFontDescriptorCopyAttribute(descriptor, kCTFontStyleNameAttribute));
            if (cfStyle == nullptr) {
              continue;
            }
            auto styleStr = StringFromCFString(cfStyle);
            CFRelease(cfStyle);
            if (styleStr.empty()) {
              continue;
            }
            if (seenStyles.insert(styleStr).second) {
              entry.styles.push_back(std::move(styleStr));
            }
          }
          CFRelease(members);
        }
      }
    }

    entries.push_back(std::move(entry));
  }

  if (mandatoryAttributes != nullptr) {
    CFRelease(mandatoryAttributes);
  }
  CFRelease(familyNames);
  return entries;
}

FontLocation SystemFonts::FindFont(const std::string& family, const std::string& style) {
  if (family.empty()) {
    return {};
  }
  auto cfFamily =
      CFStringCreateWithCString(kCFAllocatorDefault, family.c_str(), kCFStringEncodingUTF8);
  if (cfFamily == nullptr) {
    return {};
  }
  CFMutableDictionaryRef attributes = CFDictionaryCreateMutable(
      kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  if (attributes == nullptr) {
    CFRelease(cfFamily);
    return {};
  }
  CFDictionaryAddValue(attributes, kCTFontFamilyNameAttribute, cfFamily);
  CFRelease(cfFamily);
  if (!style.empty()) {
    auto cfStyle =
        CFStringCreateWithCString(kCFAllocatorDefault, style.c_str(), kCFStringEncodingUTF8);
    if (cfStyle != nullptr) {
      CFDictionaryAddValue(attributes, kCTFontStyleNameAttribute, cfStyle);
      CFRelease(cfStyle);
    }
  }
  const void* mandatoryKeys[] = {kCTFontFamilyNameAttribute, kCTFontStyleNameAttribute};
  int mandatoryCount = style.empty() ? 1 : 2;
  CFSetRef mandatoryAttributes =
      CFSetCreate(kCFAllocatorDefault, mandatoryKeys, mandatoryCount, &kCFTypeSetCallBacks);
  if (mandatoryAttributes == nullptr) {
    CFRelease(attributes);
    return {};
  }
  CTFontDescriptorRef descriptor = CTFontDescriptorCreateWithAttributes(attributes);
  CFRelease(attributes);
  if (descriptor == nullptr) {
    CFRelease(mandatoryAttributes);
    return {};
  }
  CFArrayRef matches =
      CTFontDescriptorCreateMatchingFontDescriptors(descriptor, mandatoryAttributes);
  CFRelease(descriptor);
  if (mandatoryAttributes != nullptr) {
    CFRelease(mandatoryAttributes);
  }
  if (matches == nullptr || CFArrayGetCount(matches) == 0) {
    if (matches != nullptr) {
      CFRelease(matches);
    }
    return {};
  }
  auto matched = static_cast<CTFontDescriptorRef>(CFArrayGetValueAtIndex(matches, 0));
  auto location = GetFontLocationFromDescriptor(matched);
  CFRelease(matches);
  return location;
}

}  // namespace pagx

#elif defined(_WIN32)

#include <dwrite.h>
#include <set>
#include <string>

#pragma comment(lib, "dwrite.lib")

namespace pagx {

template <class T>
static void SafeRelease(T** ppT) {
  if (*ppT) {
    (*ppT)->Release();
    *ppT = nullptr;
  }
}

static std::string WideToUTF8(const wchar_t* wide, int length) {
  if (length == 0) {
    return {};
  }
  int size = WideCharToMultiByte(CP_UTF8, 0, wide, length, nullptr, 0, nullptr, nullptr);
  std::string result(static_cast<size_t>(size), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide, length, result.data(), size, nullptr, nullptr);
  return result;
}

static std::string GetLocalizedName(IDWriteLocalizedStrings* names) {
  if (names == nullptr) {
    return {};
  }

  UINT32 index = 0;
  BOOL exists = FALSE;
  names->FindLocaleName(L"en-us", &index, &exists);
  if (!exists) {
    index = 0;
  }

  UINT32 length = 0;
  HRESULT hr = names->GetStringLength(index, &length);
  if (FAILED(hr) || length == 0) {
    return {};
  }

  std::wstring wide(static_cast<size_t>(length) + 1, L'\0');
  hr = names->GetString(index, wide.data(), length + 1);
  if (FAILED(hr)) {
    return {};
  }

  return WideToUTF8(wide.c_str(), static_cast<int>(length));
}

static std::string GetFamilyName(IDWriteFontFamily* fontFamily) {
  IDWriteLocalizedStrings* names = nullptr;
  HRESULT hr = fontFamily->GetFamilyNames(&names);
  if (FAILED(hr)) {
    return {};
  }
  auto result = GetLocalizedName(names);
  SafeRelease(&names);
  return result;
}

static std::string GetFaceName(IDWriteFont* font) {
  IDWriteLocalizedStrings* names = nullptr;
  HRESULT hr = font->GetFaceNames(&names);
  if (FAILED(hr)) {
    return {};
  }
  auto result = GetLocalizedName(names);
  SafeRelease(&names);
  return result;
}

static std::string GetFilePath(IDWriteFontFile* fontFile) {
  if (fontFile == nullptr) {
    return {};
  }

  IDWriteFontFileLoader* loader = nullptr;
  HRESULT hr = fontFile->GetLoader(&loader);
  if (FAILED(hr) || loader == nullptr) {
    return {};
  }

  IDWriteLocalFontFileLoader* localLoader = nullptr;
  hr = loader->QueryInterface(__uuidof(IDWriteLocalFontFileLoader),
                              reinterpret_cast<void**>(&localLoader));
  SafeRelease(&loader);
  if (FAILED(hr) || localLoader == nullptr) {
    return {};
  }

  const void* refKey = nullptr;
  UINT32 refKeySize = 0;
  hr = fontFile->GetReferenceKey(&refKey, &refKeySize);
  if (FAILED(hr) || refKey == nullptr) {
    SafeRelease(&localLoader);
    return {};
  }

  UINT32 length = 0;
  hr = localLoader->GetFilePathLengthFromKey(refKey, refKeySize, &length);
  if (FAILED(hr) || length == 0) {
    SafeRelease(&localLoader);
    return {};
  }

  std::wstring wide(static_cast<size_t>(length) + 1, L'\0');
  hr = localLoader->GetFilePathFromKey(refKey, refKeySize, wide.data(), length + 1);
  SafeRelease(&localLoader);
  if (FAILED(hr)) {
    return {};
  }
  return WideToUTF8(wide.c_str(), static_cast<int>(length));
}

std::vector<FontLocation> SystemFonts::FallbackTypefaces() {
  IDWriteFactory* factory = nullptr;
  HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(&factory));
  if (FAILED(hr) || factory == nullptr) {
    return {};
  }

  IDWriteFontCollection* fontCollection = nullptr;
  hr = factory->GetSystemFontCollection(&fontCollection);
  if (FAILED(hr) || fontCollection == nullptr) {
    SafeRelease(&factory);
    return {};
  }

  UINT32 familyCount = fontCollection->GetFontFamilyCount();
  std::vector<FontLocation> fallbacks = {};
  fallbacks.reserve(familyCount);

  for (UINT32 i = 0; i < familyCount; i++) {
    IDWriteFontFamily* fontFamily = nullptr;
    hr = fontCollection->GetFontFamily(i, &fontFamily);
    if (FAILED(hr) || fontFamily == nullptr) {
      continue;
    }

    auto familyName = GetFamilyName(fontFamily);
    SafeRelease(&fontFamily);
    if (familyName.empty()) {
      continue;
    }

    FontLocation location = {};
    location.fontFamily = std::move(familyName);
    fallbacks.push_back(std::move(location));
  }

  SafeRelease(&fontCollection);
  SafeRelease(&factory);
  return fallbacks;
}

std::vector<FontFamilyEntry> SystemFonts::AllFontFamilies() {
  IDWriteFactory* factory = nullptr;
  HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(&factory));
  if (FAILED(hr) || factory == nullptr) {
    return {};
  }

  IDWriteFontCollection* fontCollection = nullptr;
  hr = factory->GetSystemFontCollection(&fontCollection);
  if (FAILED(hr) || fontCollection == nullptr) {
    SafeRelease(&factory);
    return {};
  }

  UINT32 familyCount = fontCollection->GetFontFamilyCount();
  std::vector<FontFamilyEntry> entries = {};
  entries.reserve(familyCount);

  for (UINT32 i = 0; i < familyCount; i++) {
    IDWriteFontFamily* fontFamily = nullptr;
    hr = fontCollection->GetFontFamily(i, &fontFamily);
    if (FAILED(hr) || fontFamily == nullptr) {
      continue;
    }

    auto familyName = GetFamilyName(fontFamily);
    if (familyName.empty()) {
      SafeRelease(&fontFamily);
      continue;
    }

    FontFamilyEntry entry = {};
    entry.family = std::move(familyName);

    UINT32 fontCount = fontFamily->GetFontCount();
    std::set<std::string> seenStyles = {};
    entry.styles.reserve(fontCount);

    for (UINT32 j = 0; j < fontCount; j++) {
      IDWriteFont* font = nullptr;
      hr = fontFamily->GetFont(j, &font);
      if (FAILED(hr) || font == nullptr) {
        continue;
      }
      if (font->GetSimulations() != DWRITE_FONT_SIMULATIONS_NONE) {
        SafeRelease(&font);
        continue;
      }
      auto faceName = GetFaceName(font);
      SafeRelease(&font);
      if (faceName.empty()) {
        continue;
      }
      if (seenStyles.insert(faceName).second) {
        entry.styles.push_back(std::move(faceName));
      }
    }

    SafeRelease(&fontFamily);
    entries.push_back(std::move(entry));
  }

  SafeRelease(&fontCollection);
  SafeRelease(&factory);
  return entries;
}

FontLocation SystemFonts::FindFont(const std::string& family, const std::string& style) {
  if (family.empty()) {
    return {};
  }

  IDWriteFactory* factory = nullptr;
  HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(&factory));
  if (FAILED(hr) || factory == nullptr) {
    return {};
  }

  IDWriteFontCollection* fontCollection = nullptr;
  hr = factory->GetSystemFontCollection(&fontCollection);
  if (FAILED(hr) || fontCollection == nullptr) {
    SafeRelease(&factory);
    return {};
  }

  int familyLen = MultiByteToWideChar(CP_UTF8, 0, family.c_str(), -1, nullptr, 0);
  if (familyLen <= 0) {
    SafeRelease(&fontCollection);
    SafeRelease(&factory);
    return {};
  }
  std::wstring wideFamily;
  wideFamily.resize(static_cast<size_t>(familyLen));
  MultiByteToWideChar(CP_UTF8, 0, family.c_str(), -1, wideFamily.data(), familyLen);
  wideFamily.resize(static_cast<size_t>(familyLen) - 1);

  UINT32 familyIndex = 0;
  BOOL exists = FALSE;
  hr = fontCollection->FindFamilyName(wideFamily.c_str(), &familyIndex, &exists);
  if (FAILED(hr) || !exists) {
    SafeRelease(&fontCollection);
    SafeRelease(&factory);
    return {};
  }

  IDWriteFontFamily* fontFamily = nullptr;
  hr = fontCollection->GetFontFamily(familyIndex, &fontFamily);
  if (FAILED(hr) || fontFamily == nullptr) {
    SafeRelease(&fontCollection);
    SafeRelease(&factory);
    return {};
  }

  UINT32 fontCount = fontFamily->GetFontCount();
  IDWriteFont* matchedFont = nullptr;

  if (style.empty()) {
    for (UINT32 j = 0; j < fontCount; j++) {
      hr = fontFamily->GetFont(j, &matchedFont);
      if (FAILED(hr) || matchedFont == nullptr) {
        continue;
      }
      if (matchedFont->GetSimulations() == DWRITE_FONT_SIMULATIONS_NONE) {
        break;
      }
      SafeRelease(&matchedFont);
    }
    if (matchedFont == nullptr) {
      fontFamily->GetFont(0, &matchedFont);
    }
  } else {
    for (UINT32 j = 0; j < fontCount; j++) {
      IDWriteFont* font = nullptr;
      hr = fontFamily->GetFont(j, &font);
      if (FAILED(hr) || font == nullptr) {
        continue;
      }
      if (font->GetSimulations() != DWRITE_FONT_SIMULATIONS_NONE) {
        SafeRelease(&font);
        continue;
      }
      auto faceName = GetFaceName(font);
      if (_stricmp(faceName.c_str(), style.c_str()) == 0) {
        matchedFont = font;
        break;
      }
      SafeRelease(&font);
    }
  }

  if (matchedFont == nullptr) {
    SafeRelease(&fontFamily);
    SafeRelease(&fontCollection);
    SafeRelease(&factory);
    return {};
  }

  IDWriteFontFace* fontFace = nullptr;
  hr = matchedFont->CreateFontFace(&fontFace);
  SafeRelease(&matchedFont);
  if (FAILED(hr) || fontFace == nullptr) {
    SafeRelease(&fontFamily);
    SafeRelease(&fontCollection);
    SafeRelease(&factory);
    return {};
  }

  UINT32 fileCount = 1;
  IDWriteFontFile* fontFile = nullptr;
  hr = fontFace->GetFiles(&fileCount, &fontFile);
  if (FAILED(hr) || fontFile == nullptr) {
    SafeRelease(&fontFace);
    SafeRelease(&fontFamily);
    SafeRelease(&fontCollection);
    SafeRelease(&factory);
    return {};
  }

  FontLocation location = {};
  location.path = GetFilePath(fontFile);
  SafeRelease(&fontFile);
  if (location.path.empty()) {
    SafeRelease(&fontFace);
    SafeRelease(&fontFamily);
    SafeRelease(&fontCollection);
    SafeRelease(&factory);
    return {};
  }

  location.ttcIndex = static_cast<int>(fontFace->GetIndex());
  location.fontFamily = GetFamilyName(fontFamily);
  if (!style.empty()) {
    location.fontStyle = style;
  }

  SafeRelease(&fontFace);
  SafeRelease(&fontFamily);
  SafeRelease(&fontCollection);
  SafeRelease(&factory);
  return location;
}

}  // namespace pagx

#elif defined(__ANDROID__)

#include <unistd.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "pagx/xml/XMLParser.h"
#include "tgfx/core/Typeface.h"

namespace pagx {

namespace {

// Android exposes installed fonts through /system/etc/fonts.xml (and, since Android 12, through
// /system/etc/font_fallback.xml for the locale fallback chains). Both list every face with its
// weight and slant but not its style name, so the style is derived from the two attributes.
constexpr const char* FontsXmlPath = "/system/etc/fonts.xml";
constexpr const char* FontFallbackXmlPath = "/system/etc/font_fallback.xml";
constexpr const char* SystemFontsDir = "/system/fonts/";

struct AndroidFontFace {
  std::string path = {};
  std::string family = {};
  std::string style = {};
  std::string lang = {};
  int ttcIndex = 0;
};

std::string WeightToStyleName(int weight, bool italic) {
  const char* name = "Regular";
  if (weight < 150) {
    name = "Thin";
  } else if (weight < 250) {
    name = "ExtraLight";
  } else if (weight < 350) {
    name = "Light";
  } else if (weight < 450) {
    name = "Regular";
  } else if (weight < 550) {
    name = "Medium";
  } else if (weight < 650) {
    name = "SemiBold";
  } else if (weight < 750) {
    name = "Bold";
  } else if (weight < 850) {
    name = "ExtraBold";
  } else {
    name = "Black";
  }
  return italic ? std::string(name) + " Italic" : std::string(name);
}

std::string ResolveFontPath(const std::string& file) {
  if (file.empty() || file[0] == '/') {
    return file;
  }
  return std::string(SystemFontsDir) + file;
}

class FontsXmlParser : public XMLParser {
 public:
  std::vector<AndroidFontFace> faces = {};

 protected:
  bool onStartElement(const char* element) override {
    if (std::strcmp(element, "family") == 0) {
      familyName.clear();
      familyLang.clear();
    } else if (std::strcmp(element, "font") == 0) {
      inFont = true;
      fileName.clear();
      weight = 400;
      italic = false;
      ttcIndex = 0;
    }
    return false;
  }

  bool onAddAttribute(const char* name, const char* value) override {
    if (inFont) {
      if (std::strcmp(name, "weight") == 0) {
        weight = std::atoi(value);
      } else if (std::strcmp(name, "style") == 0) {
        italic = std::strcmp(value, "italic") == 0;
      } else if (std::strcmp(name, "index") == 0) {
        ttcIndex = std::atoi(value);
      }
    } else if (std::strcmp(name, "name") == 0) {
      familyName = value;
    } else if (std::strcmp(name, "lang") == 0) {
      familyLang = value;
    }
    return false;
  }

  bool onText(const std::string& text) override {
    if (inFont) {
      auto start = text.find_first_not_of(" \t\r\n");
      if (start != std::string::npos) {
        auto end = text.find_last_not_of(" \t\r\n");
        fileName = text.substr(start, end - start + 1);
      }
    }
    return false;
  }

  bool onEndElement(const char* element) override {
    if (std::strcmp(element, "font") == 0) {
      if (inFont && !fileName.empty()) {
        AndroidFontFace face = {};
        face.path = ResolveFontPath(fileName);
        face.family = familyName;
        face.style = WeightToStyleName(weight, italic);
        face.lang = familyLang;
        face.ttcIndex = ttcIndex;
        faces.push_back(std::move(face));
      }
      inFont = false;
    } else if (std::strcmp(element, "family") == 0) {
      familyName.clear();
      familyLang.clear();
    }
    return false;
  }

 private:
  bool inFont = false;
  std::string familyName = {};
  std::string familyLang = {};
  std::string fileName = {};
  int weight = 400;
  bool italic = false;
  int ttcIndex = 0;
};

void ParseFontsXml(const char* path, std::vector<AndroidFontFace>* faces) {
  if (path == nullptr || access(path, R_OK) != 0) {
    return;
  }
  FontsXmlParser parser = {};
  if (!parser.parseFile(path)) {
    return;
  }
  for (const auto& face : parser.faces) {
    if (access(face.path.c_str(), R_OK) != 0) {
      continue;
    }
    faces->push_back(face);
  }
}

std::vector<AndroidFontFace> BuildSystemFaces() {
  std::vector<AndroidFontFace> faces = {};
  ParseFontsXml(FontsXmlPath, &faces);
  ParseFontsXml(FontFallbackXmlPath, &faces);
  return faces;
}

const std::vector<AndroidFontFace>& SystemFaces() {
  static const std::vector<AndroidFontFace> faces = BuildSystemFaces();
  return faces;
}

// The family and style names exposed by Android's own font APIs are the ones recorded inside the
// font files, so the name table is built by opening each face listed in fonts.xml. Only the
// families a document actually asks for are looked up through this table (or through
// AllFontFamilies), because opening every face is expensive.
struct NamedFace {
  std::string path = {};
  std::string family = {};
  std::string style = {};
  int ttcIndex = 0;
};

std::vector<NamedFace> BuildNamedFaces() {
  std::vector<NamedFace> result = {};
  std::set<std::string> seen = {};
  for (const auto& face : SystemFaces()) {
    auto key = face.path + "#" + std::to_string(face.ttcIndex);
    if (!seen.insert(key).second) {
      continue;
    }
    auto typeface = tgfx::Typeface::MakeFromPath(face.path, face.ttcIndex);
    if (typeface == nullptr || typeface->fontFamily().empty()) {
      continue;
    }
    NamedFace named = {};
    named.path = face.path;
    named.family = typeface->fontFamily();
    named.style = typeface->fontStyle();
    named.ttcIndex = face.ttcIndex;
    result.push_back(named);
    if (!face.family.empty() && SystemFonts::NormalizeFontName(face.family) !=
                                    SystemFonts::NormalizeFontName(named.family)) {
      NamedFace alias = named;
      alias.family = face.family;
      alias.style = face.style;
      result.push_back(std::move(alias));
    }
  }
  return result;
}

const std::vector<NamedFace>& NamedFaces() {
  static const std::vector<NamedFace> faces = BuildNamedFaces();
  return faces;
}

}  // namespace

std::vector<FontLocation> SystemFonts::FallbackTypefaces() {
  std::vector<FontLocation> fallbacks = {};
  std::set<std::string> seen = {};
  for (const auto& face : SystemFaces()) {
    auto key = face.path + "#" + std::to_string(face.ttcIndex);
    if (!seen.insert(key).second) {
      continue;
    }
    FontLocation location = {};
    location.path = face.path;
    location.fontFamily = face.family;
    location.fontStyle = face.style;
    location.ttcIndex = face.ttcIndex;
    fallbacks.push_back(std::move(location));
  }
  return fallbacks;
}

std::vector<FontFamilyEntry> SystemFonts::AllFontFamilies() {
  std::vector<FontFamilyEntry> entries = {};
  std::map<std::string, size_t> familyIndex = {};
  std::vector<std::set<std::string> > seenStyles = {};
  for (const auto& face : NamedFaces()) {
    if (face.family.empty()) {
      continue;
    }
    auto [it, inserted] = familyIndex.try_emplace(face.family, entries.size());
    if (inserted) {
      FontFamilyEntry entry = {};
      entry.family = face.family;
      entries.push_back(std::move(entry));
      seenStyles.emplace_back();
      it->second = entries.size() - 1;
    }
    auto index = it->second;
    if (seenStyles[index].insert(face.style).second) {
      entries[index].styles.push_back(face.style);
    }
  }
  return entries;
}

FontLocation SystemFonts::FindFont(const std::string& family, const std::string& style) {
  if (family.empty()) {
    return {};
  }
  auto normalizedFamily = SystemFonts::NormalizeFontName(family);
  auto normalizedStyle = SystemFonts::NormalizeFontName(style);
  // fonts.xml also names a few generic families (sans-serif, serif...). Resolve those first; they
  // point at the family Google installs as the default for that generic name.
  const AndroidFontFace* regular = nullptr;
  const AndroidFontFace* exact = nullptr;
  for (const auto& face : SystemFaces()) {
    if (face.family.empty() || SystemFonts::NormalizeFontName(face.family) != normalizedFamily) {
      continue;
    }
    if (regular == nullptr &&
        SystemFonts::NormalizeFontName(face.style) == SystemFonts::NormalizeFontName("Regular")) {
      regular = &face;
    }
    if (!normalizedStyle.empty() && SystemFonts::NormalizeFontName(face.style) == normalizedStyle) {
      exact = &face;
      break;
    }
  }
  const AndroidFontFace* alias = exact != nullptr ? exact : (style.empty() ? regular : nullptr);
  if (alias != nullptr) {
    FontLocation location = {};
    location.path = alias->path;
    location.fontFamily = alias->family;
    location.fontStyle = alias->style;
    location.ttcIndex = alias->ttcIndex;
    return location;
  }
  // The family and style names recorded inside the font files are the ones documents use; the
  // XML names resolved above are only aliases.
  FontLocation location = {};
  const NamedFace* namedRegular = nullptr;
  const NamedFace* namedExact = nullptr;
  for (const auto& face : NamedFaces()) {
    if (SystemFonts::NormalizeFontName(face.family) != normalizedFamily) {
      continue;
    }
    if (namedRegular == nullptr &&
        SystemFonts::NormalizeFontName(face.style) == SystemFonts::NormalizeFontName("Regular")) {
      namedRegular = &face;
    }
    if (!normalizedStyle.empty() && SystemFonts::NormalizeFontName(face.style) == normalizedStyle) {
      namedExact = &face;
      break;
    }
  }
  const NamedFace* matched =
      namedExact != nullptr ? namedExact : (style.empty() ? namedRegular : nullptr);
  if (matched == nullptr) {
    return {};
  }
  location.path = matched->path;
  location.fontFamily = matched->family;
  location.fontStyle = matched->style;
  location.ttcIndex = matched->ttcIndex;
  return location;
}

}  // namespace pagx

#elif defined(__linux__)

#include <fontconfig/fontconfig.h>
#include <strings.h>
#include <unistd.h>
#include <map>
#include <set>
#include <string>

namespace pagx {

std::vector<FontLocation> SystemFonts::FallbackTypefaces() {
  FcPattern* pattern = FcPatternCreate();
  if (pattern == nullptr) {
    return {};
  }

  FcPatternAddBool(pattern, FC_SCALABLE, FcTrue);
  FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
  FcDefaultSubstitute(pattern);

  FcResult result = FcResultMatch;
  FcFontSet* fontSet = FcFontSort(nullptr, pattern, FcTrue, nullptr, &result);
  FcPatternDestroy(pattern);
  if (fontSet == nullptr) {
    return {};
  }

  std::vector<FontLocation> fallbacks = {};
  fallbacks.reserve(static_cast<size_t>(fontSet->nfont));
  std::set<std::string> loadedFamilies = {};

  for (int i = 0; i < fontSet->nfont; i++) {
    FcPattern* font = fontSet->fonts[i];

    FcBool isScalable = FcFalse;
    if (FcPatternGetBool(font, FC_SCALABLE, 0, &isScalable) != FcResultMatch || !isScalable) {
      continue;
    }

    FcChar8* filePath = nullptr;
    if (FcPatternGetString(font, FC_FILE, 0, &filePath) != FcResultMatch) {
      continue;
    }

    if (access(reinterpret_cast<const char*>(filePath), R_OK) != 0) {
      continue;
    }

    FcChar8* familyName = nullptr;
    if (FcPatternGetString(font, FC_FAMILY, 0, &familyName) != FcResultMatch) {
      continue;
    }
    auto family = std::string(reinterpret_cast<const char*>(familyName));

    if (loadedFamilies.count(family) > 0) {
      continue;
    }
    loadedFamilies.insert(family);

    int ttcIndex = 0;
    FcPatternGetInteger(font, FC_INDEX, 0, &ttcIndex);

    FontLocation location = {};
    location.path = std::string(reinterpret_cast<const char*>(filePath));
    location.fontFamily = family;
    location.ttcIndex = ttcIndex;
    fallbacks.push_back(std::move(location));
  }

  FcFontSetDestroy(fontSet);
  return fallbacks;
}

std::vector<FontFamilyEntry> SystemFonts::AllFontFamilies() {
  FcPattern* pattern = FcPatternCreate();
  if (pattern == nullptr) {
    return {};
  }
  FcObjectSet* objectSet = FcObjectSetBuild(FC_FAMILY, FC_STYLE, (char*)0);
  if (objectSet == nullptr) {
    FcPatternDestroy(pattern);
    return {};
  }
  FcFontSet* fontSet = FcFontList(nullptr, pattern, objectSet);
  FcObjectSetDestroy(objectSet);
  FcPatternDestroy(pattern);
  if (fontSet == nullptr) {
    return {};
  }

  std::vector<FontFamilyEntry> entries = {};
  std::map<std::string, size_t> familyIndex = {};
  std::vector<std::set<std::string> > seenStylesPerEntry = {};

  for (int i = 0; i < fontSet->nfont; i++) {
    FcPattern* font = fontSet->fonts[i];
    FcChar8* familyRaw = nullptr;
    if (FcPatternGetString(font, FC_FAMILY, 0, &familyRaw) != FcResultMatch ||
        familyRaw == nullptr) {
      continue;
    }
    std::string familyStr(reinterpret_cast<const char*>(familyRaw));
    if (familyStr.empty()) {
      continue;
    }

    auto [it, inserted] = familyIndex.try_emplace(familyStr, entries.size());
    if (inserted) {
      FontFamilyEntry entry = {};
      entry.family = familyStr;
      entries.push_back(std::move(entry));
      seenStylesPerEntry.emplace_back();
      it->second = entries.size() - 1;
    }

    FcChar8* styleRaw = nullptr;
    if (FcPatternGetString(font, FC_STYLE, 0, &styleRaw) != FcResultMatch || styleRaw == nullptr) {
      continue;
    }
    std::string styleStr(reinterpret_cast<const char*>(styleRaw));
    if (styleStr.empty()) {
      continue;
    }

    size_t idx = it->second;
    if (seenStylesPerEntry[idx].insert(styleStr).second) {
      entries[idx].styles.push_back(std::move(styleStr));
    }
  }

  FcFontSetDestroy(fontSet);
  return entries;
}

FontLocation SystemFonts::FindFont(const std::string& family, const std::string& style) {
  if (family.empty()) {
    return {};
  }
  FcPattern* pattern = FcPatternCreate();
  if (pattern == nullptr) {
    return {};
  }
  FcPatternAddString(pattern, FC_FAMILY, reinterpret_cast<const FcChar8*>(family.c_str()));
  if (!style.empty()) {
    FcPatternAddString(pattern, FC_STYLE, reinterpret_cast<const FcChar8*>(style.c_str()));
  }
  FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
  FcDefaultSubstitute(pattern);

  FcResult result = FcResultMatch;
  FcPattern* matched = FcFontMatch(nullptr, pattern, &result);
  FcPatternDestroy(pattern);
  if (matched == nullptr) {
    return {};
  }
  FcChar8* filePath = nullptr;
  if (FcPatternGetString(matched, FC_FILE, 0, &filePath) != FcResultMatch || filePath == nullptr) {
    FcPatternDestroy(matched);
    return {};
  }
  FcChar8* matchedFamily = nullptr;
  FcPatternGetString(matched, FC_FAMILY, 0, &matchedFamily);
  if (matchedFamily == nullptr ||
      strcasecmp(reinterpret_cast<const char*>(matchedFamily), family.c_str()) != 0) {
    FcPatternDestroy(matched);
    return {};
  }
  FontLocation location = {};
  location.path = std::string(reinterpret_cast<const char*>(filePath));
  location.fontFamily = std::string(reinterpret_cast<const char*>(matchedFamily));
  int ttcIndex = 0;
  FcPatternGetInteger(matched, FC_INDEX, 0, &ttcIndex);
  location.ttcIndex = ttcIndex;
  FcChar8* matchedStyle = nullptr;
  if (FcPatternGetString(matched, FC_STYLE, 0, &matchedStyle) == FcResultMatch &&
      matchedStyle != nullptr) {
    location.fontStyle = std::string(reinterpret_cast<const char*>(matchedStyle));
  }
  FcPatternDestroy(matched);
  return location;
}

}  // namespace pagx

#else

namespace pagx {

std::vector<FontLocation> SystemFonts::FallbackTypefaces() {
  return {};
}

std::vector<FontFamilyEntry> SystemFonts::AllFontFamilies() {
  return {};
}

FontLocation SystemFonts::FindFont(const std::string&, const std::string&) {
  return {};
}

}  // namespace pagx

#endif
