/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2015 - 2016 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "server/ClientProxy1_6.h"

#include "base/Log.h"
#include "deskflow/ClipboardChunk.h"
#include "deskflow/ProtocolUtil.h"
#include "io/IStream.h"
#include "server/Server.h"

#include <cstring>
#include <utility>

//
// ClientProxy1_6
//

ClientProxy1_6::ClientProxy1_6(const std::string &name, deskflow::IStream *stream, Server *server, IEventQueue *events)
    : ClientProxy1_5(name, stream, server, events),
      m_events(events),
      m_clipboardSender(events, getStream(), [this] { requestClipboardAck(); })
{
}

void ClientProxy1_6::keepAlive()
{
  ++m_outstandingKeepAlives;
  ClientProxy1_5::keepAlive();
}

void ClientProxy1_6::requestClipboardAck()
{
  // 现有协议按序回显 CALV. 只有对端处理完前面的分块才继续, 防止图片填满 TCP 发送缓存.
  keepAlive();
  m_repliesUntilClipboardAck = m_outstandingKeepAlives;
}

bool ClientProxy1_6::parseMessage(const uint8_t *code)
{
  // 远端已复制新内容. 所有权事件异步分发, 在同一批消息中的回执之前取消旧粘贴.
  if (std::memcmp(code, kMsgCClipboard, 4) == 0)
    m_pendingPaste.reset();

  if (std::memcmp(code, kMsgCKeepAlive, 4) == 0 && m_outstandingKeepAlives != 0) {
    --m_outstandingKeepAlives;
    // 分块之前发送的普通心跳也会收到回显, 不能提前放行下一块.
    if (m_repliesUntilClipboardAck != 0 && --m_repliesUntilClipboardAck == 0) {
      m_clipboardSender.acknowledge();
      sendPendingPaste();
    }
  }
  return ClientProxy1_5::parseMessage(code);
}

void ClientProxy1_6::keyDown(KeyID key, KeyModifierMask mask, KeyButton button, const std::string &language)
{
  if (m_heldPasteButton == button)
    return;

  m_pendingPaste.reset();
  if (isPasteShortcut(key, mask) && m_clipboardSender.hasPending(kClipboardClipboard)) {
    // 不阻塞输入线程. 仅保留一次快捷键, 用原有修饰键和布局发送一对按下和松开.
    constexpr auto maxPasteWait = std::chrono::milliseconds(1500);
    m_pendingPaste = PendingPaste{key, mask, button, language, std::chrono::steady_clock::now() + maxPasteWait};
    m_heldPasteButton = button;
    return;
  }
  sendKeyDown(key, mask, button, language);
}

void ClientProxy1_6::sendPendingPaste()
{
  if (!m_pendingPaste || m_clipboardSender.hasPending(kClipboardClipboard))
    return;

  const auto paste = std::move(*m_pendingPaste);
  m_pendingPaste.reset();
  if (std::chrono::steady_clock::now() >= paste.deadline) {
    LOG_DEBUG("cancelled paste after clipboard timeout");
    return;
  }
  sendKeyDown(paste.key, paste.mask, paste.button, paste.language);
  ClientProxy1_5::keyUp(paste.key, paste.mask, paste.button);
}

void ClientProxy1_6::keyUp(KeyID key, KeyModifierMask mask, KeyButton button)
{
  if (m_heldPasteButton == button) {
    m_heldPasteButton.reset();
    return;
  }
  ClientProxy1_5::keyUp(key, mask, button);
}

void ClientProxy1_6::keyRepeat(
    KeyID key, KeyModifierMask mask, int32_t count, KeyButton button, const std::string &language
)
{
  if (m_heldPasteButton != button)
    sendKeyRepeat(key, mask, count, button, language);
}

void ClientProxy1_6::sendKeyDown(KeyID key, KeyModifierMask mask, KeyButton button, const std::string &language)
{
  ClientProxy1_5::keyDown(key, mask, button, language);
}

void ClientProxy1_6::sendKeyRepeat(
    KeyID key, KeyModifierMask mask, int32_t count, KeyButton button, const std::string &language
)
{
  ClientProxy1_5::keyRepeat(key, mask, count, button, language);
}

bool ClientProxy1_6::leave()
{
  m_pendingPaste.reset();
  m_heldPasteButton.reset();
  return ClientProxy1_5::leave();
}

void ClientProxy1_6::mouseDown(ButtonID button)
{
  m_pendingPaste.reset();
  ClientProxy1_5::mouseDown(button);
}

void ClientProxy1_6::mouseWheel(int32_t xDelta, int32_t yDelta)
{
  m_pendingPaste.reset();
  ClientProxy1_5::mouseWheel(xDelta, yDelta);
}

void ClientProxy1_6::cancelClipboard(ClipboardID id)
{
  if (id == kClipboardClipboard)
    m_pendingPaste.reset();
  m_clipboardSender.cancel(id);
}

void ClientProxy1_6::grabClipboard(ClipboardID id)
{
  cancelClipboard(id);
  ClientProxy1_5::grabClipboard(id);
}

void ClientProxy1_6::setClipboardDirty(ClipboardID id, bool dirty)
{
  cancelClipboard(id);
  ClientProxy1_5::setClipboardDirty(id, dirty);
}

void ClientProxy1_6::setClipboard(ClipboardID id, const IClipboard *clipboard)
{
  // ignore if this clipboard is already clean
  if (m_clipboard[id].m_dirty) {
    // this clipboard is now clean
    m_clipboard[id].m_dirty = false;
    Clipboard::copy(&m_clipboard[id].m_clipboard, clipboard);

    std::string data = m_clipboard[id].m_clipboard.marshall();

    LOG_DEBUG("sending clipboard %d to \"%s\"", id, getName().c_str());

    m_clipboardSender.sendClipboard(std::move(data), id, 0);
  }
}

bool ClientProxy1_6::recvClipboard()
{
  // parse message
  ClipboardID id;
  uint32_t seq;

  auto r = ClipboardChunk::assemble(
      getStream(), m_clipboardDataCached, id, seq, m_clipboardChunkState, m_server->getMaximumClipboardSizeBytes()
  );

  if (r == TransferState::Finished) {
    LOG_DEBUG("received clipboard %d from \"%s\", sequence: %u", id, getName().c_str(), seq);
    // save clipboard
    m_clipboard[id].m_clipboard.unmarshall(m_clipboardDataCached, 0);
    m_clipboard[id].m_sequenceNumber = seq;
    m_clipboardDataCached.clear();
    m_clipboardDataCached.shrink_to_fit();

    // notify
    auto *info = new ClipboardInfo;
    info->m_id = id;
    info->m_sequenceNumber = seq;
    m_events->addEvent(Event(EventTypes::ClipboardChanged, getEventTarget(), info));
  } else if (r == TransferState::Error) {
    return false;
  }

  return true;
}
