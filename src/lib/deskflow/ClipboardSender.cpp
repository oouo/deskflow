/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2013 - 2016, 2026 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/ClipboardSender.h"

#include "base/Event.h"
#include "base/IEventQueue.h"
#include "base/Log.h"
#include "deskflow/ClipboardChunk.h"
#include "io/IStream.h"

#include <algorithm>
#include <memory>
#include <utility>

ClipboardSender::ClipboardSender(IEventQueue *events, deskflow::IStream *stream, std::function<void()> requestAck)
    : m_events(events),
      m_stream(stream),
      m_streamTarget(stream->getEventTarget()),
      m_requestAck(std::move(requestAck))
{
  if (m_requestAck)
    return;

  m_events->addHandler(EventTypes::StreamOutputFlushed, m_streamTarget, [this](const auto &) {
    // 数据头和内容的写入可能各触发一次排空通知, 处理旧通知前要核对当前队列.
    if (m_inFlight != kClipboardEnd && !m_stream->hasPendingOutput())
      acknowledge();
  });
}

ClipboardSender::~ClipboardSender()
{
  if (!m_requestAck)
    m_events->removeHandler(EventTypes::StreamOutputFlushed, m_streamTarget);
}

void ClipboardSender::sendClipboard(std::string data, ClipboardID id, uint32_t sequence)
{
  m_pending[id] = Transfer{std::move(data), sequence};
  if (m_inFlight == kClipboardEnd)
    sendNextChunk();
}

void ClipboardSender::cancel(ClipboardID id)
{
  // 已写出的块仍须等待排空, 否则每次换图都会多挤入一个首块.
  m_pending[id].reset();
}

bool ClipboardSender::hasPending(ClipboardID id) const
{
  return m_pending[id].has_value();
}

void ClipboardSender::acknowledge()
{
  if (m_inFlight == kClipboardEnd)
    return;

  auto &current = m_pending[m_inFlight];
  if (current && current->endSent)
    current.reset();
  sendNextChunk();
}

void ClipboardSender::sendNextChunk()
{
  if (m_inFlight == kClipboardEnd || !m_pending[m_inFlight]) {
    const auto next = std::ranges::find_if(m_pending, [](const auto &item) { return item.has_value(); });
    m_inFlight = static_cast<ClipboardID>(next - m_pending.begin());
    if (m_inFlight == kClipboardEnd)
      return;
  }

  const auto id = m_inFlight;
  auto &transfer = *m_pending[id];
  if (transfer.sent == 0) {
    m_sinceStart.start();
    const std::unique_ptr<ClipboardChunk> start(
        ClipboardChunk::start(id, transfer.sequence, std::to_string(transfer.data.size()))
    );
    ClipboardChunk::send(m_stream, *start);
  }

  const auto size = std::min(kChunkSize, transfer.data.size() - transfer.sent);
  if (size != 0) {
    const std::unique_ptr<ClipboardChunk> chunk(
        ClipboardChunk::data(id, transfer.sequence, transfer.data.substr(transfer.sent, size))
    );
    ClipboardChunk::send(m_stream, *chunk);
    transfer.sent += size;
  }
  // 结束标志和最后一块一起发, 小图和文本只需一次写入机会.
  if (transfer.sent == transfer.data.size()) {
    const std::unique_ptr<ClipboardChunk> end(ClipboardChunk::end(id, transfer.sequence));
    ClipboardChunk::send(m_stream, *end);
    const auto description = ClipboardChunk::describeTransfer(transfer.sent, m_sinceStart.elapsed());
    LOG_DEBUG("sent clipboard %d: %s", id, description.constData());
    transfer.endSent = true;
    std::string{}.swap(transfer.data);
  }
  if (m_requestAck)
    m_requestAck();
}
