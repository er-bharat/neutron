#pragma once
#include <QImage>
#include <QObject>
#include <QSize>
#include <QString>

#include <functional>

// UI-sized images. Originals are decoded once at the size the interface needs and the small
// result is kept in a SQLite cache, so later loads read a few KB instead of a full picture.
namespace Thumbs {

// Decode a file scaled to `size`: fill and crop when `crop`, otherwise fit inside
QImage decode(const QString &path, const QSize &size, bool crop);

// Same through the cache. Only call it from a function given to async().
QImage load(const QString &path, const QSize &size, bool crop);

// Run `work` on the image thread; `done` gets the result on the GUI thread unless `context`
// was destroyed meanwhile. Lower priority numbers run first, newer requests first among equals.
void async(QObject *context, int priority, std::function<QImage()> work,
           std::function<void(const QImage &)> done);
}
