/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "ClientProxyTests.h"

#include "../deskflow/MockEventQueue.h"
#include "deskflow/AppUtil.h"
#include "deskflow/Clipboard.h"
#include "io/IStream.h"
#include "server/ClientProxy1_0.h"
#include "server/ClientProxy1_1.h"
#include "server/ClientProxy1_6.h"
#include "server/ClientProxy1_7.h"
#include "server/ClientProxy1_8.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <QByteArray>
#include <QTest>

namespace {

class TestAppUtil : public AppUtil
{
public:
  int run() override
  {
    return 0;
  }

  std::vector<std::string> getKeyboardLayoutList() override
  {
    return {"en"};
  }

  std::string getCurrentLanguageCode() override
  {
    return "en";
  }
};

class CapturingStream : public deskflow::IStream
{
public:
  QByteArray take()
  {
    auto bytes = m_buffer;
    m_buffer.clear();
    return bytes;
  }

  void write(const void *buffer, uint32_t n) override
  {
    m_buffer.append(static_cast<const char *>(buffer), n);
  }

  void close() override
  {
  }

  QByteArray incoming;

  uint32_t read(void *buffer, uint32_t n) override
  {
    const auto size = std::min(n, static_cast<uint32_t>(incoming.size()));
    if (size && buffer)
      std::memcpy(buffer, incoming.constData(), size);
    incoming.remove(0, size);
    return size;
  }

  void flush() override
  {
  }

  void shutdownInput() override
  {
  }

  void shutdownOutput() override
  {
  }

  void *getEventTarget() const override
  {
    return const_cast<CapturingStream *>(this);
  }

  bool isReady() const override
  {
    return false;
  }

  uint32_t getSize() const override
  {
    return 0;
  }

private:
  QByteArray m_buffer;
};

std::unique_ptr<ClientProxy> makeProxy(int minor, deskflow::IStream *stream, IEventQueue *events)
{
  // the 1.4 and later constructors assert the server pointer is non-null but only store it
  auto *server = reinterpret_cast<Server *>(0x1);

  std::unique_ptr<ClientProxy> proxy;
  switch (minor) {
  case 0:
    proxy = std::make_unique<ClientProxy1_0>("client", stream, events);
    break;
  case 1:
    proxy = std::make_unique<ClientProxy1_1>("client", stream, events);
    break;
  case 6:
    proxy = std::make_unique<ClientProxy1_6>("client", stream, server, events);
    break;
  case 7:
    proxy = std::make_unique<ClientProxy1_7>("client", stream, server, events);
    break;
  case 8:
    proxy = std::make_unique<ClientProxy1_8>("client", stream, server, events);
    break;
  default:
    break;
  }
  return proxy;
}

class ProxyEvents : public MockEventQueue
{
public:
  void addHandler(EventTypes type, void *target, const EventHandler &handler) override
  {
    if (type == EventTypes::StreamInputReady)
      input = handler;
    // MockEventQueue 的周期定时器使用空目标, 断线定时器使用代理自身.
    if (type == EventTypes::Timer && target == nullptr)
      heartbeat = handler;
  }

  EventHandler input;
  EventHandler heartbeat;
};

struct ProxyUnderTest
{
  ProxyEvents events;
  CapturingStream *stream = new CapturingStream;
  std::unique_ptr<ClientProxy> proxy;

  explicit ProxyUnderTest(int minor) : proxy(makeProxy(minor, stream, &events))
  {
    // drop the query-info and layout-sync messages the constructors send
    stream->take();
  }

  void receive(const QByteArray &packet)
  {
    stream->incoming = packet;
    events.input(Event(EventTypes::StreamInputReady, stream->getEventTarget()));
  }

  void connectClient()
  {
    receive("DINF" + QByteArray::fromHex("0000 0000 0400 0300 0000 0001 0001"));
    QCOMPARE(stream->take(), QByteArray("CIAK"));
  }

  void copyImage(size_t bytes)
  {
    Clipboard clipboard;
    QVERIFY(clipboard.open(0));
    clipboard.add(IClipboard::Format::PNG, std::string(bytes, 'p'));
    clipboard.close();
    proxy->setClipboardDirty(kClipboardClipboard, true);
    proxy->setClipboard(kClipboardClipboard, &clipboard);
  }
};

const KeyID kKey = 0x61;
const KeyModifierMask kMask = 0;
const KeyButton kButton = 0x1e;
const int32_t kCount = 3;
const std::string kLang = "en";

} // namespace

void ClientProxyTests::initTestCase()
{
  // the 1.8 constructor reads the keyboard layouts through AppUtil::instance()
  static TestAppUtil appUtil;
}

// These formats are frozen because shipped third-party clients parse them byte
// for byte: Synergy 1.4 through 1.14.1 negotiate 1.4 through 1.7, Barrier and
// Input Leap negotiate 1.6, and Synergy 1.14.2 onwards and Deskflow negotiate 1.8.
void ClientProxyTests::keyDown_data()
{
  QTest::addColumn<int>("minor");
  QTest::addColumn<QByteArray>("expected");

  QTest::newRow("1.0") << 0 << "DKDN" + QByteArray::fromHex("0061 0000");
  QTest::newRow("1.1") << 1 << "DKDN" + QByteArray::fromHex("0061 0000 001e");
  QTest::newRow("1.6") << 6 << "DKDN" + QByteArray::fromHex("0061 0000 001e");
  QTest::newRow("1.7") << 7 << "DKDN" + QByteArray::fromHex("0061 0000 001e");
  QTest::newRow("1.8") << 8 << "DKDL" + QByteArray::fromHex("0061 0000 001e 00000002") + "en";
}

void ClientProxyTests::keyDown()
{
  QFETCH(int, minor);
  QFETCH(QByteArray, expected);

  ProxyUnderTest test(minor);
  test.proxy->keyDown(kKey, kMask, kButton, kLang);
  QCOMPARE(test.stream->take(), expected);
}

void ClientProxyTests::keyRepeat_data()
{
  QTest::addColumn<int>("minor");
  QTest::addColumn<QByteArray>("expected");

  QTest::newRow("1.0") << 0 << "DKRP" + QByteArray::fromHex("0061 0000 0003");
  QTest::newRow("1.1") << 1 << "DKRP" + QByteArray::fromHex("0061 0000 0003 001e");
  QTest::newRow("1.6") << 6 << "DKRP" + QByteArray::fromHex("0061 0000 0003 001e");
  QTest::newRow("1.7") << 7 << "DKRP" + QByteArray::fromHex("0061 0000 0003 001e");
  QTest::newRow("1.8") << 8 << "DKRP" + QByteArray::fromHex("0061 0000 0003 001e 00000002") + "en";
}

void ClientProxyTests::keyRepeat()
{
  QFETCH(int, minor);
  QFETCH(QByteArray, expected);

  ProxyUnderTest test(minor);
  test.proxy->keyRepeat(kKey, kMask, kCount, kButton, kLang);
  QCOMPARE(test.stream->take(), expected);
}

void ClientProxyTests::keyUp_data()
{
  QTest::addColumn<int>("minor");
  QTest::addColumn<QByteArray>("expected");

  QTest::newRow("1.0") << 0 << "DKUP" + QByteArray::fromHex("0061 0000");
  QTest::newRow("1.1") << 1 << "DKUP" + QByteArray::fromHex("0061 0000 001e");
  QTest::newRow("1.6") << 6 << "DKUP" + QByteArray::fromHex("0061 0000 001e");
  QTest::newRow("1.7") << 7 << "DKUP" + QByteArray::fromHex("0061 0000 001e");
  QTest::newRow("1.8") << 8 << "DKUP" + QByteArray::fromHex("0061 0000 001e");
}

void ClientProxyTests::keyUp()
{
  QFETCH(int, minor);
  QFETCH(QByteArray, expected);

  ProxyUnderTest test(minor);
  test.proxy->keyUp(kKey, kMask, kButton);
  QCOMPARE(test.stream->take(), expected);
}

void ClientProxyTests::slowClipboardKeepsMouseAheadOfNextChunk()
{
  ProxyUnderTest test(8);
  test.connectClient();
  QVERIFY(test.events.heartbeat);
  test.events.heartbeat(Event(EventTypes::Timer, nullptr));
  QCOMPARE(test.stream->take(), QByteArray("CALV"));

  test.copyImage(256 * 1024);
  for (int i = 0; i < 16; ++i)
    test.copyImage(128 * 1024);
  test.proxy->mouseMove(9, 12);
  test.proxy->mouseDown(1);
  const auto first = test.stream->take();
  QVERIFY(first.startsWith("DCLP"));
  QVERIFY(first.size() < 64 * 1024 + 128);
  QVERIFY(first.endsWith("CALVDMMV" + QByteArray::fromHex("0009 000c") + "DMDN" + QByteArray(1, 1)));

  // 周期心跳先返回, 不能用它提前放行图片.
  test.receive("CALV");
  QVERIFY(test.stream->take().isEmpty());
  test.receive("CALV");
  const auto next = test.stream->take();
  QVERIFY(next.startsWith("DCLP"));
  QVERIFY(next.endsWith("CALV"));
  QVERIFY(next.size() < 64 * 1024 + 128);
}

void ClientProxyTests::pasteWaitsForLastClipboardReply_data()
{
  QTest::addColumn<int>("minor");
  QTest::addColumn<int>("key");
  QTest::addColumn<int>("mask");
  QTest::newRow("ctrl-v") << 8 << int('v') << int(KeyModifierControl);
  QTest::newRow("cmd-v") << 8 << int('v') << int(KeyModifierSuper);
  QTest::newRow("cmd-shift-v") << 7 << int('V') << int(KeyModifierMeta | KeyModifierShift);
  QTest::newRow("shift-insert") << 6 << int(kKeyInsert) << int(KeyModifierShift);
}

void ClientProxyTests::pasteWaitsForLastClipboardReply()
{
  QFETCH(int, minor);
  QFETCH(int, key);
  QFETCH(int, mask);
  ProxyUnderTest test(minor);
  test.connectClient();
  test.proxy->keyDown(key, mask, kButton, kLang);
  test.proxy->keyUp(key, mask, kButton);
  const auto shortcut = test.stream->take();
  QVERIFY(!shortcut.isEmpty());

  test.copyImage(80 * 1024);
  QVERIFY(test.stream->take().endsWith("CALV"));
  test.proxy->keyDown(key, mask, kButton, kLang);
  test.proxy->keyRepeat(key, mask, 2, kButton, kLang);
  test.proxy->keyUp(key, mask, kButton);
  test.proxy->mouseMove(9, 12);
  QCOMPARE(test.stream->take(), "DMMV" + QByteArray::fromHex("0009 000c"));

  test.receive("CALV");
  const auto last = test.stream->take();
  QVERIFY(last.startsWith("DCLP"));
  QVERIFY(last.endsWith("CALV"));
  QVERIFY(!last.contains("DKD"));
  test.receive("CALV");
  QCOMPARE(test.stream->take(), shortcut);
  test.receive("CALV");
  QVERIFY(test.stream->take().isEmpty());
}

void ClientProxyTests::cancelledPasteIsNotReplayed_data()
{
  QTest::addColumn<QByteArray>("action");
  for (const auto *action : {"leave", "grab", "replace", "click", "wheel", "typing", "timeout"})
    QTest::newRow(action) << QByteArray(action);
}

void ClientProxyTests::cancelledPasteIsNotReplayed()
{
  QFETCH(QByteArray, action);
  ProxyUnderTest test(8);
  test.connectClient();
  test.copyImage(1024);
  QVERIFY(test.stream->take().endsWith("CALV"));
  test.proxy->keyDown('v', KeyModifierControl, kButton, kLang);
  test.proxy->keyUp('v', KeyModifierControl, kButton);
  QVERIFY(test.stream->take().isEmpty());

  if (action == "leave") {
    QVERIFY(test.proxy->leave());
    QCOMPARE(test.stream->take(), QByteArray("COUT"));
  } else if (action == "grab") {
    test.proxy->grabClipboard(kClipboardClipboard);
    QVERIFY(test.stream->take().startsWith("CCLP"));
  } else if (action == "replace") {
    test.copyImage(2048);
    QVERIFY(test.stream->take().isEmpty());
  } else if (action == "click") {
    test.proxy->mouseDown(1);
    QVERIFY(test.stream->take().startsWith("DMDN"));
  } else if (action == "wheel") {
    test.proxy->mouseWheel(0, 120);
    QVERIFY(test.stream->take().startsWith("DMWM"));
  } else if (action == "typing") {
    test.proxy->keyDown(kKey, 0, kButton, kLang);
    test.proxy->keyUp(kKey, 0, kButton);
    QVERIFY(test.stream->take().startsWith("DKDL"));
  } else {
    QTest::qWait(1550);
  }
  test.receive("CALV");
  if (action == "replace") {
    QVERIFY(test.stream->take().endsWith("CALV"));
    test.receive("CALV");
  }
  QVERIFY(test.stream->take().isEmpty());
}

QTEST_MAIN(ClientProxyTests)
