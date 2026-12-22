#pragma once

#include <QByteArray>

// The record is private to BiliAccount. Never fall back to unprotected storage.
namespace BiliSessionStore {
QByteArray load();
bool save(const QByteArray &record);
bool clear();
}
