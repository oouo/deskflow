/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2015 - 2016 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/ClipboardChunk.h"
#include "deskflow/ClipboardSender.h"
#include "server/ClientProxy1_5.h"

#include <chrono>
#include <optional>
#include <string>

class Server;
class IEventQueue;

//! Proxy for client implementing protocol version 1.6
class ClientProxy1_6 : public ClientProxy1_5
{
public:
  ClientProxy1_6(const std::string &name, deskflow::IStream *adoptedStream, Server *server, IEventQueue *events);

  bool leave() override;
  void grabClipboard(ClipboardID id) override;
  void setClipboardDirty(ClipboardID id, bool dirty) override;
  void setClipboard(ClipboardID id, const IClipboard *clipboard) override;
  void mouseDown(ButtonID button) override;
  void mouseWheel(int32_t xDelta, int32_t yDelta) override;
  void keyDown(KeyID key, KeyModifierMask mask, KeyButton button, const std::string &language) final;
  void keyRepeat(KeyID key, KeyModifierMask mask, int32_t count, KeyButton button, const std::string &language) final;
  void keyUp(KeyID key, KeyModifierMask mask, KeyButton button) override;
  bool recvClipboard() override;
  bool parseMessage(const uint8_t *code) override;

protected:
  void keepAlive() override;
  virtual void sendKeyDown(KeyID key, KeyModifierMask mask, KeyButton button, const std::string &language);
  virtual void
  sendKeyRepeat(KeyID key, KeyModifierMask mask, int32_t count, KeyButton button, const std::string &language);

private:
  struct PendingPaste
  {
    KeyID key;
    KeyModifierMask mask;
    KeyButton button;
    std::string language;
    std::chrono::steady_clock::time_point deadline;
  };

  void cancelClipboard(ClipboardID id);
  void requestClipboardAck();
  void sendPendingPaste();

  IEventQueue *m_events;
  unsigned m_outstandingKeepAlives = 0;
  unsigned m_repliesUntilClipboardAck = 0;
  ClipboardSender m_clipboardSender;
  std::optional<PendingPaste> m_pendingPaste;
  std::optional<KeyButton> m_heldPasteButton;
  std::string m_clipboardDataCached;
  ClipboardChunkAssemblyState m_clipboardChunkState;
};
