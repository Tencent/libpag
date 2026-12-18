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
#include <algorithm>
#include <cmath>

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

static bool ReadFontTrait(CFDictionaryRef traits, CFStringRef key, double* out) {
  auto value = static_cast<CFNumberRef>(CFDictionaryGetValue(traits, key));
  return value && CFGetTypeID(value) == CFNumberGetTypeID() &&
         CFNumberGetValue(value, kCFNumberDoubleType, out) && std::isfinite(*out);
}

static CSSFontStyle DescriptorStyle(CTFontDescriptorRef descriptor, const std::string& name) {
  auto result = FontStyleFromName(name);
  auto traits = static_cast<CFDictionaryRef>(
      CTFontDescriptorCopyAttribute(descriptor, kCTFontTraitsAttribute));
  if (!traits) return result;
  double value = 0;
  if (ReadFontTrait(traits, kCTFontWeightTrait, &value)) {
    static const double weights[] = {-0.8, -0.6, -0.4, 0, 0.23, 0.3, 0.4, 0.56, 0.62, 0.7};
    int index = 0;
    while (index < 9 && value > weights[index + 1]) ++index;
    result.weight =
        index == 9 ? 1000
                   : (index + 1) * 100 + 100 * std::clamp((value - weights[index]) /
                                                              (weights[index + 1] - weights[index]),
                                                          0.0, 1.0);
  }
  if (ReadFontTrait(traits, kCTFontWidthTrait, &value)) {
    result.width =
        CSSFontWidthFromClass(std::clamp(static_cast<int>(std::round(value * 5)) + 5, 1, 9));
  }
  if (ReadFontTrait(traits, kCTFontSymbolicTrait, &value)) {
    if (static_cast<uint32_t>(value) & kCTFontItalicTrait) {
      if (result.slant == CSSFontSlant::Normal) result.slant = CSSFontSlant::Italic;
    } else {
      result.slant = CSSFontSlant::Normal;
    }
  }
  CFRelease(traits);
  return result;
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
              entry.faces.push_back({styleStr, DescriptorStyle(descriptor, styleStr)});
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

// Resolves a family's default face to a loadable file location. A FontLocation that carries only a
// family name cannot be loaded later, so the system fallback list must also record the file and the
// face index, exactly like FindFont does for a named lookup.
static FontLocation ResolveFamilyLocation(IDWriteFontFamily* fontFamily,
                                          const std::string& familyName) {
  FontLocation location = {};
  location.fontFamily = familyName;
  UINT32 fontCount = fontFamily->GetFontCount();
  IDWriteFont* font = nullptr;
  for (UINT32 j = 0; j < fontCount; j++) {
    IDWriteFont* candidate = nullptr;
    if (FAILED(fontFamily->GetFont(j, &candidate)) || candidate == nullptr) {
      continue;
    }
    if (candidate->GetSimulations() != DWRITE_FONT_SIMULATIONS_NONE) {
      SafeRelease(&candidate);
      continue;
    }
    font = candidate;
    break;
  }
  if (font == nullptr && fontCount > 0) {
    fontFamily->GetFont(0, &font);
  }
  if (font == nullptr) {
    return location;
  }
  IDWriteFontFace* fontFace = nullptr;
  if (SUCCEEDED(font->CreateFontFace(&fontFace)) && fontFace != nullptr) {
    UINT32 fileCount = 1;
    IDWriteFontFile* fontFile = nullptr;
    if (SUCCEEDED(fontFace->GetFiles(&fileCount, &fontFile)) && fontFile != nullptr) {
      location.path = GetFilePath(fontFile);
      location.ttcIndex = static_cast<int>(fontFace->GetIndex());
      SafeRelease(&fontFile);
    }
    SafeRelease(&fontFace);
  }
  SafeRelease(&font);
  return location;
}

static std::vector<FontLocation> EnumerateFallbackTypefaces() {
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
    if (familyName.empty()) {
      SafeRelease(&fontFamily);
      continue;
    }

    auto location = ResolveFamilyLocation(fontFamily, familyName);
    SafeRelease(&fontFamily);
    if (!location.path.empty()) {
      fallbacks.push_back(std::move(location));
    }
  }

  SafeRelease(&fontCollection);
  SafeRelease(&factory);
  return fallbacks;
}

std::vector<FontLocation> SystemFonts::FallbackTypefaces() {
  // A LayoutContext is rebuilt for every reshape, and enumerating the collection plus resolving
  // each family's default face costs hundreds of milliseconds, so build the list once per process.
  static const std::vector<FontLocation> cached = EnumerateFallbackTypefaces();
  return cached;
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
      CSSFontStyle properties;
      properties.weight = font->GetWeight();
      properties.width = CSSFontWidthFromClass(font->GetStretch());
      properties.slant = font->GetStyle() == DWRITE_FONT_STYLE_ITALIC    ? CSSFontSlant::Italic
                         : font->GetStyle() == DWRITE_FONT_STYLE_OBLIQUE ? CSSFontSlant::Oblique
                                                                         : CSSFontSlant::Normal;
      SafeRelease(&font);
      if (faceName.empty()) {
        continue;
      }
      if (seenStyles.insert(faceName).second) {
        entry.faces.push_back({faceName, properties});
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
  FcObjectSet* objectSet =
      FcObjectSetBuild(FC_FAMILY, FC_STYLE, FC_WEIGHT, FC_WIDTH, FC_SLANT, (char*)0);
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
      auto properties = FontStyleFromName(styleStr);
      int value = 0;
      if (FcPatternGetInteger(font, FC_WEIGHT, 0, &value) == FcResultMatch) {
        auto weight = FcWeightToOpenType(value);
        if (weight > 0) properties.weight = weight;
      }
      if (FcPatternGetInteger(font, FC_WIDTH, 0, &value) == FcResultMatch && value > 0)
        properties.width = value;
      if (FcPatternGetInteger(font, FC_SLANT, 0, &value) == FcResultMatch)
        properties.slant = value == FC_SLANT_ITALIC    ? CSSFontSlant::Italic
                           : value == FC_SLANT_OBLIQUE ? CSSFontSlant::Oblique
                                                       : CSSFontSlant::Normal;
      entries[idx].faces.push_back({styleStr, properties});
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
