/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2012 - 2016, 2026 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2004 Chris Schoeneman
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "platform/OSXClipboard.h"

#include "base/Log.h"
#include "platform/OSXClipboardBMPConverter.h"
#include "platform/OSXClipboardHTMLConverter.h"
#include "platform/OSXClipboardImageConverter.h"
#include "platform/OSXClipboardRawConverter.h"
#include "platform/OSXClipboardTextConverter.h"
#include "platform/OSXClipboardUTF16Converter.h"
#include "platform/OSXClipboardUTF8Converter.h"

#include <algorithm>
#include <utility>

//
// OSXClipboard
//

OSXClipboard::OSXClipboard() : m_time(0), m_pboard(nullptr)
{
  m_converters.push_back(new OSXClipboardHTMLConverter);

  // image files go under both the standard type and the one qt apps read
  m_converters.push_back(new OSXClipboardRawConverter("public.png", IClipboard::Format::PNG));
  m_converters.push_back(new OSXClipboardRawConverter(kQtPngType, IClipboard::Format::PNG));
  m_converters.push_back(new OSXClipboardRawConverter("public.jpeg", IClipboard::Format::JPEG));
  m_converters.push_back(new OSXClipboardRawConverter("com.trolltech.anymime.image--jpeg", IClipboard::Format::JPEG));
  m_converters.push_back(new OSXClipboardRawConverter("org.webmproject.webp", IClipboard::Format::WebP));
  m_converters.push_back(new OSXClipboardRawConverter("com.trolltech.anymime.image--webp", IClipboard::Format::WebP));
  m_converters.push_back(new OSXClipboardRawConverter("public.tiff", IClipboard::Format::TIFF));
  m_converters.push_back(new OSXClipboardRawConverter("com.trolltech.anymime.image--tiff", IClipboard::Format::TIFF));
  m_converters.push_back(new OSXClipboardRawConverter("com.compuserve.gif", IClipboard::Format::GIF));
  m_converters.push_back(new OSXClipboardRawConverter("com.trolltech.anymime.image--gif", IClipboard::Format::GIF));
  m_converters.push_back(new OSXClipboardRawConverter("public.svg-image", IClipboard::Format::SVG));
  m_converters.push_back(new OSXClipboardRawConverter("com.trolltech.anymime.image--svg+xml", IClipboard::Format::SVG));

  // raw pixels: older peers' bitmaps are written as png, and the rest are read to send as png
  m_converters.push_back(new OSXClipboardImageConverter("public.png", kQtPngType));
  m_converters.push_back(new OSXClipboardImageConverter("public.heic"));
  m_converters.push_back(new OSXClipboardImageConverter("com.trolltech.anymime.image--bmp"));
  m_converters.push_back(new OSXClipboardBMPConverter);

  m_converters.push_back(new OSXClipboardRawConverter("public.rtf", IClipboard::Format::RTF));
  m_converters.push_back(new OSXClipboardRawConverter("com.trolltech.anymime.text--rtf", IClipboard::Format::RTF));

  m_converters.push_back(new OSXClipboardUTF8Converter);
  m_converters.push_back(new OSXClipboardUTF16Converter);
  m_converters.push_back(new OSXClipboardTextConverter);

  OSStatus createErr = PasteboardCreate(kPasteboardClipboard, &m_pboard);
  if (createErr != noErr) {
    LOG_WARN("failed to create clipboard reference: error %i", createErr);
    LOG_ERR("unable to connect to pasteboard, clipboard sharing disabled", createErr);
    m_pboard = nullptr;
    return;
  }

  PasteboardSynchronize(m_pboard);
}

OSXClipboard::~OSXClipboard()
{
  clearConverters();
  if (m_pboard != nullptr)
    CFRelease(m_pboard);
}

bool OSXClipboard::empty()
{
  LOG_DEBUG("emptying clipboard");
  if (m_pboard == nullptr)
    return false;

  m_flavors.reset();

  OSStatus err = PasteboardClear(m_pboard);
  if (err != noErr) {
    LOG_WARN("failed to clear clipboard: error %i", err);
    return false;
  }

  return true;
}

bool OSXClipboard::synchronize()
{
  if (m_pboard == nullptr)
    return false;

  PasteboardSyncFlags flags = PasteboardSynchronize(m_pboard);
  LOG_VERBOSE("flags: %x", flags);

  if (flags & kPasteboardModified) {
    m_flavors.reset();
    return true;
  }
  return false;
}

void OSXClipboard::add(Format format, const std::string &data)
{
  if (m_pboard == nullptr || data.empty())
    return;

  m_flavors.reset();
  const auto size = formatSize(data.size());
  LOG_DEBUG("adding to clipboard, format: %d, size: %s", format, size.constData());
  if (format == IClipboard::Format::Text) {
    LOG_DEBUG("format of data to be added to clipboard was kText");
  } else if (format == IClipboard::Format::Bitmap) {
    LOG_DEBUG("format of data to be added to clipboard was kBitmap");
  } else if (format == IClipboard::Format::HTML) {
    LOG_DEBUG("format of data to be added to clipboard was kHTML");
  }

  // macos converts other flavours on demand, but native and qt apps look for unchanged files under different types
  const bool writeEveryFlavour = isFile(format);
  bool added = false;
  for (ConverterList::const_iterator index = m_converters.begin();
       index != m_converters.end() && (!added || writeEveryFlavour); ++index) {
    IOSXClipboardConverter *converter = *index;
    if (converter->getFormat() == format) {
      // 原始文件和 Qt 别名共享同一份输入, 避免为每个格式复制整张图片.
      const auto converted = writeEveryFlavour ? std::string{} : converter->fromIClipboard(data);
      const auto &osXData = writeEveryFlavour ? data : converted;
      if (osXData.empty()) {
        continue;
      }

      CFStringRef flavorType = converter->getOSXFormat();
      CFDataRef dataRef = CFDataCreate(
          kCFAllocatorDefault, reinterpret_cast<const UInt8 *>(osXData.data()), static_cast<CFIndex>(osXData.size())
      );
      PasteboardItemID itemID = 0;

      if (dataRef) {
        const auto status = PasteboardPutItemFlavor(m_pboard, itemID, flavorType, dataRef, kPasteboardFlavorNoFlags);
        if (status != noErr) {
          LOG_WARN("failed to write clipboard flavour, error: %d", status);
          CFRelease(dataRef);
          continue;
        }
        if (CFStringRef alias = converter->getAliasOSXFormat(); alias != nullptr) {
          PasteboardPutItemFlavor(m_pboard, itemID, alias, dataRef, kPasteboardFlavorNoFlags);
        }

        CFRelease(dataRef);
        LOG_DEBUG("added to clipboard, format: %d, size: %s", format, size.constData());
        added = true;
      }
    }
  }
}

bool OSXClipboard::open(Time time) const
{
  if (m_pboard == nullptr)
    return false;

  LOG_DEBUG("opening clipboard");
  m_time = time;
  m_flavors.reset();
  return true;
}

void OSXClipboard::close() const
{
  LOG_DEBUG("closing clipboard");
  m_flavors.reset();
}

IClipboard::Time OSXClipboard::getTime() const
{
  return m_time;
}

bool OSXClipboard::copyTo(IClipboard *dst) const
{
  // 仅在没有其他原生图像格式时处理 TIFF. 同一次复制的 has/get 共用一次读取和转换.
  if (has(Format::TIFF) && !has(Format::GIF) && !has(Format::SVG)) {
    if (const auto *converter = findConverter(Format::TIFF))
      m_outgoingImage = prepareTiff(converter->getOSXFormat());
  }
  const bool copied = IClipboard::copy(dst, this);
  m_outgoingImage.reset();
  return copied;
}

OSXClipboard::OutgoingImage OSXClipboard::prepareTiff(CFStringRef type) const
{
  const auto contents = readData(type);
  if (!contents)
    return {};

  // 单一图片包包含格式数, 格式和长度各 4 字节.
  constexpr size_t kHeaderBytes = 3 * sizeof(uint32_t);
  if (m_maximumImageBytes <= kHeaderBytes)
    return {};

  const auto budget = m_maximumImageBytes - kHeaderBytes;
  const auto size = static_cast<size_t>(CFDataGetLength(contents.get()));
  // 在事件线程上只转换不超过 64 MiB 和 1600 万像素左右的单页截图, 避免超大 TIFF 阻塞切屏.
  constexpr size_t kMaxTiffBytes = 64 * 1024 * 1024;
  if (size <= kMaxTiffBytes) {
    auto png = OSXClipboardImageConverter::convertImage(contents.get(), CFSTR("public.png"), kMaxTiffBytes / 4);
    if (!png.empty() && png.size() <= budget)
      return {Format::PNG, std::move(png)};
  }
  if (size > budget)
    return {};

  return {Format::TIFF, std::string(reinterpret_cast<const char *>(CFDataGetBytePtr(contents.get())), size)};
}

bool OSXClipboard::has(Format format) const
{
  if (m_outgoingImage && (format == Format::TIFF || format == Format::PNG))
    return m_outgoingImage->format == format && !m_outgoingImage->data.empty();

  const auto available = [this](Format candidate) { return findConverter(candidate) != nullptr; };
  return m_pboard != nullptr && sourceToSend(format, available).has_value();
}

std::string OSXClipboard::get(Format format) const
{
  if (m_pboard == nullptr)
    return {};

  if (m_outgoingImage && (format == Format::TIFF || format == Format::PNG))
    return m_outgoingImage->format == format ? m_outgoingImage->data : std::string{};

  const auto available = [this](Format candidate) { return findConverter(candidate) != nullptr; };
  const auto source = sourceToSend(format, available);
  return source ? read(findConverter(*source)) : std::string{};
}

IOSXClipboardConverter *OSXClipboard::findConverter(Format format) const
{
  PasteboardItemID item = nullptr;
  if (PasteboardGetItemIdentifier(m_pboard, 1, &item) != noErr)
    return nullptr;

  // each flavour query can make the copying app produce its data again, so list the flavours once per read
  if (!m_flavors) {
    CFArrayRef flavors = nullptr;
    if (PasteboardCopyItemFlavors(m_pboard, item, &flavors) == noErr)
      m_flavors.reset(flavors);
    else
      LOG_DEBUG("failed to list clipboard flavours");
  }

  // macos converts between types on request, which would hide which file was copied
  const bool skipConverted = isFile(format);
  const auto found = std::ranges::find_if(m_converters, [this, item, format, skipConverted](auto *converter) {
    const auto type = converter->getOSXFormat();
    PasteboardFlavorFlags flags = kPasteboardFlavorNoFlags;
    return converter->getFormat() == format && m_flavors &&
           CFArrayContainsValue(m_flavors.get(), CFRangeMake(0, CFArrayGetCount(m_flavors.get())), type) &&
           PasteboardGetItemFlavorFlags(m_pboard, item, type, &flags) == noErr &&
           !(skipConverted && (flags & kPasteboardFlavorSystemTranslated));
  });
  return found != m_converters.end() ? *found : nullptr;
}

OSXClipboard::PasteboardData OSXClipboard::readData(CFStringRef type) const
{
  PasteboardItemID item = nullptr;
  if (PasteboardGetItemIdentifier(m_pboard, 1, &item) != noErr)
    return {nullptr, &CFRelease};

  CFDataRef buffer = nullptr;
  const auto status = PasteboardCopyItemFlavorData(m_pboard, item, type, &buffer);
  PasteboardData contents(buffer, &CFRelease);
  if (status != noErr || !contents || CFDataGetLength(buffer) == 0) {
    LOG_DEBUG("failed to read clipboard flavour, error: %d", status);
    contents.reset();
  }
  return contents;
}

std::string OSXClipboard::read(const IOSXClipboardConverter *converter) const
{
  if (converter == nullptr) {
    LOG_DEBUG("clipboard changed while reading it");
    return {};
  }

  const auto type = converter->getOSXFormat();
  const auto contents = readData(type);
  const auto buffer = contents.get();
  if (buffer == nullptr)
    return {};

  const auto format = converter->getFormat();
  // 位图仅作为 PNG 回退来源. 直接从原始数据编码一次, 不经由中间 BMP 解码两次.
  if (format == Format::Bitmap && !CFEqual(type, CFSTR("public.png")))
    return OSXClipboardImageConverter::convertImage(buffer, CFSTR("public.png"));

  const auto size = static_cast<size_t>(CFDataGetLength(buffer));
  if (isImageFile(format) && size > m_maximumImageBytes) {
    LOG_WARN("skipping clipboard image, size: %zu bytes, limit: %zu bytes", size, m_maximumImageBytes);
    return {};
  }

  std::string result(reinterpret_cast<const char *>(CFDataGetBytePtr(buffer)), size);
  if (isFile(format) || format == Format::Bitmap)
    return result;
  return converter->toIClipboard(result);
}

void OSXClipboard::clearConverters()
{
  for (ConverterList::iterator index = m_converters.begin(); index != m_converters.end(); ++index) {
    delete *index;
  }
  m_converters.clear();
}
