/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "platform/OSXClipboardImageConverter.h"

#include "base/Log.h"

#include <ImageIO/ImageIO.h>

namespace {

// 仅读取元数据, 在分配像素缓冲区前检查尺寸.
bool fitsDecodeBudget(CGImageSourceRef source, int64_t maxPixels)
{
  CFDictionaryRef properties = CGImageSourceCopyPropertiesAtIndex(source, 0, nullptr);
  if (properties == nullptr)
    return false;

  const auto dimension = [properties](CFStringRef key) {
    int64_t value = 0;
    const auto number = static_cast<CFNumberRef>(CFDictionaryGetValue(properties, key));
    if (number == nullptr || CFGetTypeID(number) != CFNumberGetTypeID() ||
        !CFNumberGetValue(number, kCFNumberSInt64Type, &value))
      return int64_t{0};
    return value;
  };
  const auto width = dimension(kCGImagePropertyPixelWidth);
  const auto height = dimension(kCGImagePropertyPixelHeight);
  CFRelease(properties);

  return width > 0 && height > 0 && width <= maxPixels / height;
}

} // namespace

OSXClipboardImageConverter::OSXClipboardImageConverter(const char *uti, const char *aliasUti)
    : m_utiName(uti),
      m_uti(CFStringCreateWithCString(kCFAllocatorDefault, uti, kCFStringEncodingUTF8)),
      m_aliasUti(aliasUti ? CFStringCreateWithCString(kCFAllocatorDefault, aliasUti, kCFStringEncodingUTF8) : nullptr)
{
}

OSXClipboardImageConverter::~OSXClipboardImageConverter()
{
  CFRelease(m_uti);
  if (m_aliasUti != nullptr) {
    CFRelease(m_aliasUti);
  }
}

IClipboard::Format OSXClipboardImageConverter::getFormat() const
{
  return IClipboard::Format::Bitmap;
}

CFStringRef OSXClipboardImageConverter::getOSXFormat() const
{
  return m_uti;
}

CFStringRef OSXClipboardImageConverter::getAliasOSXFormat() const
{
  return m_aliasUti;
}

std::string OSXClipboardImageConverter::fromIClipboard(const std::string &dib) const
{
  const auto bmp = m_bmpConverter.fromIClipboard(dib);
  if (bmp.empty()) {
    LOG_WARN("failed to convert clipboard bitmap to bmp");
    return {};
  }

  auto encoded = convertImage(bmp, m_uti);
  if (encoded.empty()) {
    LOG_DEBUG("failed to encode clipboard image, format: %s", m_utiName);
  }
  return encoded;
}

std::string OSXClipboardImageConverter::toIClipboard(const std::string &encoded) const
{
  const auto bmp = convertImage(encoded, m_bmpConverter.getOSXFormat());
  if (bmp.empty()) {
    LOG_WARN("failed to decode clipboard image, format: %s", m_utiName);
    return {};
  }

  return m_bmpConverter.toIClipboard(bmp);
}

std::string OSXClipboardImageConverter::convertImage(const std::string &image, CFStringRef toType)
{
  CFDataRef sourceData = CFDataCreate(
      kCFAllocatorDefault, reinterpret_cast<const UInt8 *>(image.data()), static_cast<CFIndex>(image.size())
  );
  if (sourceData == nullptr) {
    return {};
  }

  auto converted = convertImage(sourceData, toType);
  CFRelease(sourceData);
  return converted;
}

std::string OSXClipboardImageConverter::convertImage(CFDataRef image, CFStringRef toType, int64_t maxPixels)
{
  CGImageSourceRef source = CGImageSourceCreateWithData(image, nullptr);
  if (source == nullptr)
    return {};

  if (CGImageSourceGetCount(source) != 1 || !fitsDecodeBudget(source, maxPixels)) {
    CFRelease(source);
    LOG_WARN("skipping clipboard image with invalid or excessive dimensions");
    return {};
  }

  CGImageRef decoded = CGImageSourceCreateImageAtIndex(source, 0, nullptr);
  CFRelease(source);
  if (decoded == nullptr) {
    return {};
  }

  std::string converted;
  CFMutableDataRef convertedData = CFDataCreateMutable(kCFAllocatorDefault, 0);
  CGImageDestinationRef destination =
      convertedData != nullptr ? CGImageDestinationCreateWithData(convertedData, toType, 1, nullptr) : nullptr;
  if (destination != nullptr) {
    CGImageDestinationAddImage(destination, decoded, nullptr);
    if (CGImageDestinationFinalize(destination)) {
      converted.assign(
          reinterpret_cast<const char *>(CFDataGetBytePtr(convertedData)),
          static_cast<size_t>(CFDataGetLength(convertedData))
      );
    }
    CFRelease(destination);
  }
  if (convertedData != nullptr) {
    CFRelease(convertedData);
  }
  CGImageRelease(decoded);

  return converted;
}
