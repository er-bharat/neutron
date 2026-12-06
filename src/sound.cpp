#include "sound.h"

#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVector>

#include <algorithm>
#include <cmath>
#include <cstring>

#ifdef HAVE_QTMULTIMEDIA
#include <QSoundEffect>
#endif

namespace {
constexpr int kRate = 44100;

struct Note {
    double freq;
    double start;
    double length;
    double amp;
    double decay;
};

// 16-bit mono WAV from a list of decaying tones
QByteArray renderWav(const QVector<Note> &notes)
{
    double total = 0.0;
    for (const Note &n : notes)
        total = std::max(total, n.start + n.length);
    const int frames = int(total * kRate) + 1;
    QVector<double> mix(frames, 0.0);
    for (const Note &n : notes) {
        const int first = int(n.start * kRate);
        const int count = int(n.length * kRate);
        for (int i = 0; i < count && first + i < frames; ++i) {
            const double t = double(i) / kRate;
            const double attack = std::min(1.0, t / 0.004);
            const double release = std::min(1.0, (n.length - t) / 0.006);
            const double env = attack * std::max(0.0, release) * std::exp(-t / n.decay);
            const double phase = 2.0 * M_PI * n.freq * t;
            mix[first + i] += n.amp * env * (std::sin(phase) + 0.25 * std::sin(2.0 * phase));
        }
    }

    QByteArray pcm;
    pcm.resize(frames * 2);
    auto *out = reinterpret_cast<qint16 *>(pcm.data());
    for (int i = 0; i < frames; ++i)
        out[i] = qint16(std::clamp(mix[i], -1.0, 1.0) * 32000.0);

    auto le32 = [](quint32 v) {
        return QByteArray(reinterpret_cast<const char *>(&v), 4);
    };
    auto le16 = [](quint16 v) {
        return QByteArray(reinterpret_cast<const char *>(&v), 2);
    };
    QByteArray wav;
    wav += "RIFF" + le32(36 + quint32(pcm.size())) + "WAVEfmt " + le32(16) + le16(1) + le16(1)
        + le32(kRate) + le32(kRate * 2) + le16(2) + le16(16) + "data" + le32(quint32(pcm.size()));
    wav += pcm;
    return wav;
}

QByteArray builtIn(int kind)
{
    switch (kind) {
    case 1: // startup: rising chime
        return renderWav({{523.25, 0.00, 0.30, 0.30, 0.10}, {659.25, 0.11, 0.30, 0.30, 0.10},
                          {783.99, 0.22, 0.30, 0.30, 0.10}, {1046.5, 0.33, 0.75, 0.32, 0.20}});
    case 2: // close: falling chime
        return renderWav({{783.99, 0.00, 0.25, 0.30, 0.08}, {659.25, 0.10, 0.25, 0.30, 0.08},
                          {523.25, 0.20, 0.55, 0.32, 0.15}});
    default: // click: soft tick
        return renderWav({{1300.0, 0.0, 0.05, 0.40, 0.010}, {650.0, 0.0, 0.05, 0.22, 0.012}});
    }
}

// Length of a WAV file in milliseconds, 0 if unreadable
int wavLength(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return 0;
    if (file.read(12).size() < 12)
        return 0;
    quint32 byteRate = 0;
    while (!file.atEnd()) {
        const QByteArray id = file.read(4);
        const QByteArray sizeBytes = file.read(4);
        if (id.size() < 4 || sizeBytes.size() < 4)
            return 0;
        quint32 size = 0;
        memcpy(&size, sizeBytes.constData(), 4);
        if (id == "fmt ") {
            const QByteArray fmt = file.read(size);
            if (fmt.size() >= 12)
                memcpy(&byteRate, fmt.constData() + 8, 4);
        } else if (id == "data") {
            return byteRate ? int(quint64(size) * 1000 / byteRate) : 0;
        } else {
            file.seek(file.pos() + size + (size & 1));
        }
    }
    return 0;
}

const char *kNames[3] = {"click", "start", "close"};
const char *kKeys[3] = {"soundClick", "soundStart", "soundClose"};
}

Sounds::Sounds(QObject *parent) : QObject(parent) {}

Sounds::~Sounds() = default;

// Built-in sound file, created on first use
QString Sounds::defaultFile(Kind kind) const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/sounds";
    QDir().mkpath(dir);
    const QString path = dir + "/" + kNames[kind] + ".wav";
    if (!QFileInfo::exists(path)) {
        QFile file(path);
        if (file.open(QIODevice::WriteOnly))
            file.write(builtIn(kind));
    }
    return path;
}

// Apply the sound settings
void Sounds::configure(const QJsonObject &settings)
{
    m_muted = settings.value("noSounds").toBool();
    const QString volume = settings.value("soundVolume").toString().trimmed();
    m_volume = std::clamp(volume.isEmpty() ? 70 : volume.toInt(), 0, 100) / 100.0;
    for (int i = 0; i < 3; ++i) {
        const QString custom = settings.value(kKeys[i]).toString().trimmed();
        m_files[i] = (!custom.isEmpty() && QFileInfo::exists(custom)) ? custom
                                                                      : defaultFile(Kind(i));
#ifdef HAVE_QTMULTIMEDIA
        // Created on first use: when muted, the audio backend is never loaded
        if (m_effects[i]) {
            m_effects[i]->setSource(QUrl::fromLocalFile(m_files[i]));
            m_effects[i]->setVolume(float(m_volume));
        }
#endif
    }
}

// Play one sound
void Sounds::play(Kind kind)
{
    if (m_muted || m_volume <= 0.0 || m_files[kind].isEmpty())
        return;
    // One click per input: a key press can reach several handlers that each ask for a click
    if (kind == Click) {
        if (m_clickClock.isValid() && m_clickClock.elapsed() < 45)
            return;
        m_clickClock.start();
    }
#ifdef HAVE_QTMULTIMEDIA
    if (!m_effects[kind]) {
        m_effects[kind] = new QSoundEffect(this);
        m_effects[kind]->setSource(QUrl::fromLocalFile(m_files[kind]));
        m_effects[kind]->setVolume(float(m_volume));
    }
    m_effects[kind]->play();
#else
    // No Qt Multimedia: use whichever command line player is installed
    static QElapsedTimer clock;
    if (!clock.isValid())
        clock.start();
    if (clock.elapsed() - m_lastSpawn < 60)
        return;
    m_lastSpawn = clock.elapsed();
    const QString file = m_files[kind];
    if (const QString pw = QStandardPaths::findExecutable("pw-play"); !pw.isEmpty())
        QProcess::startDetached(pw, {"--volume=" + QString::number(m_volume), file});
    else if (const QString pa = QStandardPaths::findExecutable("paplay"); !pa.isEmpty())
        QProcess::startDetached(pa, {"--volume=" + QString::number(int(m_volume * 65536)), file});
    else if (const QString aplay = QStandardPaths::findExecutable("aplay"); !aplay.isEmpty())
        QProcess::startDetached(aplay, {"-q", file});
#endif
}

int Sounds::durationMs(Kind kind) const
{
    const int length = wavLength(m_files[kind]);
    return length > 0 ? length + 80 : 0;
}

// Play to the very end (for exit): never cut off, however long the file is
void Sounds::playAndWait(Kind kind)
{
    if (m_muted || m_volume <= 0.0 || m_files[kind].isEmpty())
        return;
    play(kind);
    waitFinished(kind, 0);
}

// Keep the event loop running until a sound that started alreadyPlayedMs ago has finished
void Sounds::waitFinished(Kind kind, qint64 alreadyPlayedMs)
{
    if (m_muted || m_volume <= 0.0 || m_files[kind].isEmpty())
        return;
    const int expected = std::max<qint64>(0, durationMs(kind) - alreadyPlayedMs);

    QElapsedTimer clock;
    clock.start();
    bool started = false;
    QEventLoop loop;
    QTimer poll;
    poll.setInterval(30);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        const qint64 ms = clock.elapsed();
        if (ms > 10 * 60 * 1000) { // safety net: ten minutes
            loop.quit();
            return;
        }
#ifdef HAVE_QTMULTIMEDIA
        const bool playing = m_effects[kind] && m_effects[kind]->isPlaying();
        started = started || playing;
        // Done once the length is reached and the player reports it has stopped
        // (or never started, e.g. a file the player cannot decode)
        if (ms >= expected && !playing && (started || ms > expected + 1500))
            loop.quit();
#else
        Q_UNUSED(started)
        if (ms >= (expected > 0 ? expected : 800))
            loop.quit();
#endif
    });
    poll.start();
    loop.exec();
}
