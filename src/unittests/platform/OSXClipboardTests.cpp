/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 Chris Rizzitello <sithlord48@gmail.com>
 * SPDX-FileCopyrightText: (C) 2012 - 2016 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2011 Nick Bolton
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "OSXClipboardTests.h"

#include "deskflow/Clipboard.h"
#include "platform/OSXClipboard.h"
#include "platform/OSXClipboardImageConverter.h"
#include "platform/OSXClipboardUTF8Converter.h"

#include <cstdlib>

#include <QDataStream>
#include <QIODevice>
#include <QtEndian>

static std::string twoPixelDib()
{
  QByteArray dib;
  QDataStream stream(&dib, QIODevice::WriteOnly);
  stream.setByteOrder(QDataStream::LittleEndian);
  stream << quint32(40) << qint32(2) << qint32(1) << quint16(1) << quint16(32) << quint32(0) << quint32(8) << qint32(0)
         << qint32(0) << quint32(0) << quint32(0);
  stream << quint32(0xFFFF0000) << quint32(0xFF0000FF);
  return dib.toStdString();
}

static bool pasteboardHasFlavor(CFStringRef flavor)
{
  PasteboardRef pasteboard = nullptr;
  if (PasteboardCreate(kPasteboardClipboard, &pasteboard) != noErr)
    return false;
  PasteboardSynchronize(pasteboard);
  PasteboardItemID item = nullptr;
  PasteboardFlavorFlags flags = 0;
  const bool found = PasteboardGetItemIdentifier(pasteboard, 1, &item) == noErr &&
                     PasteboardGetItemFlavorFlags(pasteboard, item, flavor, &flags) == noErr;
  CFRelease(pasteboard);
  return found;
}

void OSXClipboardTests::open()
{
  OSXClipboard clipboard;
  QVERIFY(clipboard.open(0));
  QVERIFY(clipboard.empty());
  QVERIFY(!clipboard.has(IClipboard::Format::PNG));
  QVERIFY(!clipboard.has(IClipboard::Format::Text));
  QVERIFY(clipboard.get(IClipboard::Format::PNG).empty());
  clipboard.close();
}

void OSXClipboardTests::singleFormat()
{
  using enum IClipboard::Format;

  OSXClipboard clipboard;
  QVERIFY(clipboard.empty());
  clipboard.add(Text, m_testString);
  QVERIFY(clipboard.has(Text));
  QCOMPARE(clipboard.get(Text), m_testString);
}

void OSXClipboardTests::formatConvert_UTF8()
{
  OSXClipboardUTF8Converter converter;
  QCOMPARE(IClipboard::Format::Text, converter.getFormat());
  QCOMPARE(converter.getOSXFormat(), CFSTR("public.utf8-plain-text"));
  QCOMPARE(converter.fromIClipboard("test data\n"), "test data\n");
  QCOMPARE(converter.toIClipboard("test data\r"), "test data\n");
}

void OSXClipboardTests::formatConvert_png()
{
  OSXClipboardImageConverter converter("public.png");
  QCOMPARE(converter.getFormat(), IClipboard::Format::Bitmap);
  QCOMPARE(CFStringCompare(converter.getOSXFormat(), CFSTR("public.png"), 0), kCFCompareEqualTo);

  const auto png = converter.fromIClipboard(twoPixelDib());
  QVERIFY(png.starts_with("\x89PNG"));

  const auto dib = converter.toIClipboard(png);
  QVERIFY(dib.size() >= 40);
  QCOMPARE(qFromLittleEndian<qint32>(dib.data() + 4), 2);
  QCOMPARE(std::abs(qFromLittleEndian<qint32>(dib.data() + 8)), 1);
}

void OSXClipboardTests::add_bitmap_offeredAsPng()
{
  OSXClipboard clipboard;
  QVERIFY(clipboard.empty());
  clipboard.add(IClipboard::Format::Bitmap, twoPixelDib());

  QVERIFY(pasteboardHasFlavor(CFSTR("public.png")));
  QVERIFY(pasteboardHasFlavor(CFSTR("com.trolltech.anymime.image--png")));
}

void OSXClipboardTests::add_gif_offeredUnderStandardAndQtTypes()
{
  OSXClipboard clipboard;
  QVERIFY(clipboard.empty());
  clipboard.add(IClipboard::Format::GIF, std::string("GIF89a\0\x01", 8));

  QVERIFY(pasteboardHasFlavor(CFSTR("com.compuserve.gif")));
  QVERIFY(pasteboardHasFlavor(CFSTR("com.trolltech.anymime.image--gif")));
}

void OSXClipboardTests::add_jpeg_sentAsJpegNotPng()
{
  OSXClipboard clipboard;
  QVERIFY(clipboard.empty());
  clipboard.add(IClipboard::Format::JPEG, std::string("\xff\xd8\xff\xe0", 4));

  QVERIFY(pasteboardHasFlavor(CFSTR("public.jpeg")));
  QVERIFY(pasteboardHasFlavor(CFSTR("com.trolltech.anymime.image--jpeg")));
  QVERIFY(clipboard.has(IClipboard::Format::JPEG));
  QVERIFY(!clipboard.has(IClipboard::Format::PNG));
  QVERIFY(!clipboard.has(IClipboard::Format::Bitmap));
}

void OSXClipboardTests::nativeImagesKeepOriginalBytes()
{
  using enum IClipboard::Format;
  const auto png = OSXClipboardImageConverter("public.png").fromIClipboard(twoPixelDib());
  const auto tiff = OSXClipboardImageConverter("public.tiff").fromIClipboard(twoPixelDib());
  QVERIFY(!png.empty());
  QVERIFY(!tiff.empty());

  OSXClipboard clipboard;
  QVERIFY(clipboard.open(0));
  QVERIFY(clipboard.empty());
  clipboard.add(TIFF, tiff);
  QVERIFY(clipboard.has(TIFF));
  QCOMPARE(clipboard.get(TIFF), tiff);
  QVERIFY(!clipboard.has(PNG));

  clipboard.add(PNG, png);
  QVERIFY(clipboard.has(PNG));
  QCOMPARE(clipboard.get(PNG), png);
  QVERIFY(!clipboard.has(TIFF));
  QVERIFY(!clipboard.has(Bitmap));
  clipboard.setMaximumImageBytes(png.size() - 1);
  QVERIFY(clipboard.get(PNG).empty());
  clipboard.setMaximumImageBytes(png.size());
  QCOMPARE(clipboard.get(PNG), png);
  clipboard.close();
}

void OSXClipboardTests::sendTiffAsPng()
{
  using enum IClipboard::Format;
  const auto tiff = OSXClipboardImageConverter("public.tiff").fromIClipboard(twoPixelDib());
  QVERIFY(!tiff.empty());

  OSXClipboard clipboard;
  QVERIFY(clipboard.empty());
  clipboard.add(TIFF, tiff);
  Clipboard sent;
  QVERIFY(clipboard.copyTo(&sent));
  QVERIFY(sent.open(0));
  QVERIFY(sent.has(PNG));
  QVERIFY(!sent.has(TIFF));
  QVERIFY(sent.get(PNG).starts_with("\x89PNG"));
  sent.close();
  QCOMPARE(clipboard.get(TIFF), tiff);

  const auto jpeg = OSXClipboardImageConverter("public.jpeg").fromIClipboard(twoPixelDib());
  QVERIFY(!jpeg.empty());
  clipboard.add(JPEG, jpeg);
  QVERIFY(clipboard.copyTo(&sent));
  QVERIFY(sent.open(0));
  QVERIFY(!sent.has(PNG));
  QVERIFY(!sent.has(TIFF));
  QCOMPARE(sent.get(JPEG), jpeg);
  sent.close();
}

void OSXClipboardTests::sendTiffFallback()
{
  using enum IClipboard::Format;
  const std::string tiff("II*\0", 4);
  OSXClipboard clipboard;
  QVERIFY(clipboard.empty());
  clipboard.add(TIFF, tiff);
  Clipboard sent;

  clipboard.setMaximumImageBytes(tiff.size() + 12);
  QVERIFY(clipboard.copyTo(&sent));
  QVERIFY(sent.open(0));
  QVERIFY(!sent.has(PNG));
  QCOMPARE(sent.get(TIFF), tiff);
  sent.close();

  clipboard.setMaximumImageBytes(tiff.size() + 11);
  QVERIFY(clipboard.copyTo(&sent));
  QVERIFY(sent.open(0));
  QVERIFY(!sent.has(PNG));
  QVERIFY(!sent.has(TIFF));
  sent.close();
}

QTEST_MAIN(OSXClipboardTests)
