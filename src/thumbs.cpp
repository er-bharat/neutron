#include "thumbs.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QList>
#include <QMutex>
#include <QPointer>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QThread>
#include <QVariant>
#include <QWaitCondition>

#include <malloc.h>

namespace {

constexpr qint64 kCacheLimit = 160LL * 1024 * 1024; // trim above this
constexpr qint64 kRefreshAfter = 24 * 60 * 60;      // "last used" is written at most daily

// Decode at the wanted size; hasAlpha tells whether the source had transparency
QImage decodeRaw(const QString &path, const QSize &size, bool crop, bool *hasAlpha)
{
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize original = reader.size();
    const auto mode = crop ? Qt::KeepAspectRatioByExpanding : Qt::KeepAspectRatio;
    if (original.isValid()) {
        const QSize wanted = original.scaled(size, mode);
        if (wanted.width() < original.width())
            reader.setScaledSize(wanted); // decoders shrink while reading: low peak memory
    }
    QImage image = reader.read();
    if (image.isNull())
        return image;
    *hasAlpha = image.hasAlphaChannel();
    if (image.size() != image.size().scaled(size, mode))
        image = image.scaled(size, mode, Qt::SmoothTransformation);
    if (crop)
        image = image.copy((image.width() - size.width()) / 2,
                           (image.height() - size.height()) / 2, size.width(), size.height());
    return image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

// SQLite thumbnail cache, owned by the image thread
struct Cache {
    QSqlDatabase db;
    bool ok = false;
    int inserts = 0;

    void open()
    {
        if (!QSqlDatabase::isDriverAvailable("QSQLITE"))
            return;
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        QDir().mkpath(dir);
        db = QSqlDatabase::addDatabase("QSQLITE", "thumbs");
        db.setDatabaseName(dir + "/thumbs.sqlite");
        if (!db.open())
            return;
        QSqlQuery q(db);
        q.exec("PRAGMA auto_vacuum=INCREMENTAL"); // only takes effect on a new file
        q.exec("PRAGMA journal_mode=WAL");
        q.exec("PRAGMA synchronous=OFF"); // a cache: losing the last write is harmless
        q.exec("PRAGMA cache_size=-1024");  // 1 MB of SQLite page cache
        ok = q.exec("CREATE TABLE IF NOT EXISTS thumbs(key TEXT PRIMARY KEY, sig TEXT NOT NULL, "
                    "used INTEGER NOT NULL, data BLOB NOT NULL) WITHOUT ROWID");
    }

    ~Cache()
    {
        if (db.isOpen())
            db.close();
    }

    // Drop the least recently used quarter when the cache grew too big
    void trim()
    {
        QSqlQuery size(db);
        if (!size.exec("SELECT COALESCE(SUM(LENGTH(data)), 0) FROM thumbs") || !size.next()
            || size.value(0).toLongLong() <= kCacheLimit)
            return;
        QSqlQuery drop(db);
        drop.exec("DELETE FROM thumbs WHERE key IN (SELECT key FROM thumbs ORDER BY used LIMIT "
                  "(SELECT COUNT(*) / 4 + 1 FROM thumbs))");
        drop.exec("PRAGMA incremental_vacuum");
    }
};

Cache *g_cache = nullptr; // only touched by the image thread

struct Job {
    QPointer<QObject> guard;
    int priority = 0;
    quint64 order = 0;
    std::function<QImage()> work;
    std::function<void(const QImage &)> done;
};

// The one thread that decodes and caches images
class Worker : public QThread {
public:
    QMutex mutex;
    QWaitCondition wake;
    QList<Job> jobs;
    bool stopping = false;
    quint64 counter = 0;

    void run() override
    {
        {
            Cache cache;
            cache.open();
            g_cache = cache.ok ? &cache : nullptr;
            for (;;) {
                Job job;
                {
                    QMutexLocker lock(&mutex);
                    while (jobs.isEmpty() && !stopping)
                        wake.wait(&mutex);
                    if (stopping)
                        break;
                    int best = 0;
                    for (int i = 1; i < jobs.size(); ++i)
                        if (jobs.at(i).priority < jobs.at(best).priority
                            || (jobs.at(i).priority == jobs.at(best).priority
                                && jobs.at(i).order > jobs.at(best).order))
                            best = i;
                    job = jobs.takeAt(best);
                }
                if (!job.guard)
                    continue; // whoever asked is gone
                const QImage image = job.work();
                QMetaObject::invokeMethod(qApp, [job, image] {
                    if (job.guard)
                        job.done(image);
                }, Qt::QueuedConnection);
                // Queue empty: hand freed decoder memory back to the system
                bool idle = false;
                {
                    QMutexLocker lock(&mutex);
                    idle = jobs.isEmpty();
                }
                if (idle)
                    malloc_trim(0);
            }
            g_cache = nullptr;
        }
        QSqlDatabase::removeDatabase("thumbs");
    }
};

Worker *worker()
{
    static Worker *instance = [] {
        auto *w = new Worker;
        w->start(QThread::LowPriority);
        QObject::connect(qApp, &QCoreApplication::aboutToQuit, qApp, [w] {
            {
                QMutexLocker lock(&w->mutex);
                w->stopping = true;
            }
            w->wake.wakeAll();
            w->wait(5000);
        });
        return w;
    }();
    return instance;
}
}

QImage Thumbs::decode(const QString &path, const QSize &size, bool crop)
{
    bool alpha = false;
    return decodeRaw(path, size, crop, &alpha);
}

// Cached decode: a SQLite blob at UI size when there is one, else decode and store it
QImage Thumbs::load(const QString &path, const QSize &size, bool crop)
{
    const QFileInfo info(path);
    if (!g_cache || !info.exists())
        return decode(path, size, crop);

    const QString key = QString("%1|%2x%3|%4").arg(path).arg(size.width()).arg(size.height())
                            .arg(crop ? "c" : "f");
    const QString sig = QString::number(info.lastModified().toSecsSinceEpoch()) + ":"
                        + QString::number(info.size());
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    QSqlDatabase &db = g_cache->db;

    {
        QSqlQuery q(db);
        q.prepare("SELECT data, used FROM thumbs WHERE key = ? AND sig = ?");
        q.bindValue(0, key);
        q.bindValue(1, sig);
        if (q.exec() && q.next()) {
            const QImage cached = QImage::fromData(q.value(0).toByteArray());
            if (!cached.isNull()) {
                if (now - q.value(1).toLongLong() > kRefreshAfter) {
                    QSqlQuery touch(db);
                    touch.prepare("UPDATE thumbs SET used = ? WHERE key = ?");
                    touch.bindValue(0, now);
                    touch.bindValue(1, key);
                    touch.exec();
                }
                return cached.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            }
        }
    }

    bool alpha = false;
    const QImage image = decodeRaw(path, size, crop, &alpha);
    if (image.isNull())
        return image;

    // Covers are opaque: JPEG is small and decodes fast. Logos keep their transparency as PNG.
    const bool jpeg = crop && !alpha;
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    if (jpeg ? image.convertToFormat(QImage::Format_RGB32).save(&buffer, "JPG", 90)
             : image.save(&buffer, "PNG")) {
        QSqlQuery q(db);
        q.prepare("INSERT OR REPLACE INTO thumbs(key, sig, used, data) VALUES(?, ?, ?, ?)");
        q.bindValue(0, key);
        q.bindValue(1, sig);
        q.bindValue(2, now);
        q.bindValue(3, bytes);
        q.exec();
        if (++g_cache->inserts % 40 == 0)
            g_cache->trim();
    }
    return image;
}

void Thumbs::async(QObject *context, int priority, std::function<QImage()> work,
                   std::function<void(const QImage &)> done)
{
    Worker *w = worker();
    Job job;
    job.guard = context;
    job.priority = priority;
    job.work = std::move(work);
    job.done = std::move(done);
    {
        QMutexLocker lock(&w->mutex);
        job.order = ++w->counter;
        w->jobs.append(job);
    }
    w->wake.wakeOne();
}
