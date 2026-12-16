#pragma once

#include "session.h"
#include <QByteArray>

namespace ProtocolCodec {
constexpr qsizetype requestLimit = 256 * 1024; // dde_session.transport.LIMIT, including newline
constexpr qsizetype snapshotLimit = 16 * 1024 * 1024;

QByteArray encode(const Request &request);
std::optional<Snapshot> decode(const QByteArray &frame);
}
