/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2013 - 2016, 2026 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/ClipboardTypes.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

#include <QElapsedTimer>

class IEventQueue;

namespace deskflow {
class IStream;
}

class ClipboardSender
{
public:
  ClipboardSender(IEventQueue *events, deskflow::IStream *stream, std::function<void()> requestAck = {});
  ClipboardSender(ClipboardSender const &) = delete;
  ClipboardSender(ClipboardSender &&) = delete;
  ~ClipboardSender();

  ClipboardSender &operator=(ClipboardSender const &) = delete;
  ClipboardSender &operator=(ClipboardSender &&) = delete;

  void sendClipboard(std::string data, ClipboardID id, uint32_t sequence);
  void cancel(ClipboardID id);
  void acknowledge();
  bool hasPending(ClipboardID id) const;

private:
  struct Transfer
  {
    std::string data;
    uint32_t sequence;
    size_t sent = 0;
    bool endSent = false;
  };

  void sendNextChunk();

  static constexpr size_t kChunkSize = 64 * 1024;

  IEventQueue *m_events;
  deskflow::IStream *m_stream;
  void *m_streamTarget;
  std::function<void()> m_requestAck;
  // 每类剪贴板仅保留最新内容. 末块写出后仍占用发送名额, 直到确认排空.
  ClipboardID m_inFlight = kClipboardEnd;
  std::array<std::optional<Transfer>, kClipboardEnd> m_pending;
  QElapsedTimer m_sinceStart;
};
