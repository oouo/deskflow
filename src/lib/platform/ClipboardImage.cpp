/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "platform/ClipboardImage.h"

#include "base/Log.h"

#include <QBuffer>
#include <QDataStream>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QtEndian>

namespace deskflow {

QByteArray ClipboardImage::dibToImage(const QByteArray &dib, const char *format)
{
  QByteArray encoded;
  QBuffer buf(&encoded);
  buf.open(QIODevice::WriteOnly);
  return writeDibAsImage(dib, format, &buf) ? encoded : QByteArray{};
}

bool ClipboardImage::writeDibAsImage(const QByteArray &dib, const char *format, QIODevice *device)
{
  const auto bmpFile = dibToBmp(dib);
  if (bmpFile.isEmpty()) {
    LOG_WARN("clipboard bitmap data is malformed");
    return false;
  }

  const auto image = decode(bmpFile, "BMP");
  return !image.isNull() && write(image, format, device);
}

QByteArray ClipboardImage::imageToDib(const QByteArray &encoded, const char *format, QByteArray *png)
{
  const auto image = decode(encoded, format);
  // 聊天应用和画图工具读取的格式不同, 共用一次解码结果.
  if (png != nullptr) {
    png->clear();
    if (!image.isNull()) {
      QBuffer buffer(png);
      buffer.open(QIODevice::WriteOnly);
      if (!write(image, "PNG", &buffer))
        png->clear();
    }
  }
  QByteArray bmp;
  QBuffer buf(&bmp);
  buf.open(QIODevice::WriteOnly);
  return !image.isNull() && write(image, "BMP", &buf) ? bmpToDib(bmp) : QByteArray{};
}

QByteArray ClipboardImage::toPng(const QByteArray &encoded, const char *format)
{
  QByteArray png;
  QBuffer buf(&png);
  buf.open(QIODevice::WriteOnly);
  return writeAsPng(encoded, format, &buf) ? png : QByteArray{};
}

bool ClipboardImage::writeAsPng(const QByteArray &encoded, const char *format, QIODevice *device)
{
  const auto image = decode(encoded, format);
  return !image.isNull() && write(image, "PNG", device);
}

const char *ClipboardImage::qtFormat(IClipboard::Format format)
{
  const char *name = nullptr;
  if (format == IClipboard::Format::PNG)
    name = "PNG";
  else if (format == IClipboard::Format::JPEG)
    name = "JPEG";
  else if (format == IClipboard::Format::WebP)
    name = "WEBP";
  else if (format == IClipboard::Format::TIFF)
    name = "TIFF";
  return name;
}

QImage ClipboardImage::decode(const QByteArray &encoded, const char *format)
{
  if (encoded.isEmpty() || encoded.size() > kMaxImageBytes)
    return {};

  QBuffer buffer;
  buffer.setData(encoded);
  buffer.open(QIODevice::ReadOnly);
  QImageReader reader(&buffer, format);
  const auto dimensions = reader.size();
  if (dimensions.isValid() && qint64(dimensions.width()) * dimensions.height() > kMaxImageBytes / 4) {
    LOG_WARN("clipboard image too large: %dx%d", dimensions.width(), dimensions.height());
    return {};
  }
  const auto image = reader.read();
  if (image.isNull())
    LOG_WARN("failed to decode clipboard image, format: %s", format);
  return image;
}

bool ClipboardImage::write(const QImage &image, const char *format, QIODevice *device)
{
  QImageWriter writer(device, format);
  if (qstricmp(format, "PNG") == 0)
    writer.setCompression(kPngCompression);

  const bool written = writer.write(image);
  if (!written)
    LOG_WARN("failed to encode clipboard image, format: %s", format);
  return written;
}

quint32 ClipboardImage::dibPixelOffset(const QByteArray &dib)
{
  if (dib.size() < kMinDibHeaderSize || dib.size() > kMaxImageBytes)
    return 0;

  const auto *bytes = dib.constData();
  const auto header = qFromLittleEndian<quint32>(bytes);
  const auto width = qFromLittleEndian<qint32>(bytes + 4);
  const auto height = qAbs(qint64(qFromLittleEndian<qint32>(bytes + 8)));
  const auto planes = qFromLittleEndian<quint16>(bytes + 12);
  const auto depth = qFromLittleEndian<quint16>(bytes + 14);
  const auto compression = qFromLittleEndian<quint32>(bytes + 16);
  quint64 palette = qFromLittleEndian<quint32>(bytes + 32);
  if ((header != 40 && header != 52 && header != 56 && header != 108 && header != 124) ||
      header > dib.size() || width <= 0 || height == 0 || width * height > kMaxImageBytes / 4 || planes != 1)
    return 0;
  if (depth != 1 && depth != 4 && depth != 8 && depth != 16 && depth != 24 && depth != 32)
    return 0;
  if (compression != 0 && !(compression == 3 && (depth == 16 || depth == 32)))
    return 0;

  // BITMAPINFOHEADER 的掩码在头部之后, V4/V5 已包含掩码, 不得再跳过 12 字节.
  if (depth <= 8 && palette == 0)
    palette = quint64(1) << depth;
  const quint64 offset = header + (header == 40 && compression == 3 ? 12 : 0) + palette * 4;
  const quint64 stride = (quint64(width) * depth + 31) / 32 * 4;
  if (offset + stride * height > static_cast<quint64>(dib.size()))
    return 0;
  return static_cast<quint32>(offset);
}

QByteArray ClipboardImage::dibToBmp(const QByteArray &dib)
{
  const auto offset = dibPixelOffset(dib);
  if (offset == 0)
    return {};

  const auto fileSize = static_cast<quint32>(kBmpFileHeaderSize + dib.size());
  const quint32 pixelOffset = kBmpFileHeaderSize + offset;

  QByteArray bmp;
  QDataStream ds(&bmp, QIODevice::WriteOnly);
  ds.setByteOrder(QDataStream::LittleEndian);
  ds.writeRawData("BM", kBmpSignatureSize);
  ds << fileSize;
  ds << quint32(0);
  ds << pixelOffset;
  ds.writeRawData(dib.constData(), static_cast<int>(dib.size()));
  return bmp;
}

QByteArray ClipboardImage::bmpToDib(const QByteArray &bmp)
{
  if (bmp.size() < kBmpFileHeaderSize)
    return {};

  return bmp.mid(kBmpFileHeaderSize);
}

} // namespace deskflow
