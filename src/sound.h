#pragma once
#include <QJsonObject>
#include <QElapsedTimer>
#include <QObject>
#include <QString>

class QSoundEffect;

// Interface sounds: button click, startup, close. Settings can replace each with a WAV file;
// otherwise short built-in tones (written to the data folder on first use) are played.
class Sounds : public QObject {
public:
    enum Kind { Click = 0, Start = 1, Close = 2 };

    explicit Sounds(QObject *parent = nullptr);
    ~Sounds() override;

    void configure(const QJsonObject &settings);
    void play(Kind kind);
    void playAndWait(Kind kind);
    void waitFinished(Kind kind, qint64 alreadyPlayedMs);
    double volume() const { return m_muted ? 0.0 : m_volume; }

private:
    int durationMs(Kind kind) const;
    QString defaultFile(Kind kind) const;

    QString m_files[3];
    double m_volume = 0.7;
    bool m_muted = false;
    qint64 m_lastSpawn = 0;
    QElapsedTimer m_clickClock;
    QSoundEffect *m_effects[3] = {nullptr, nullptr, nullptr};
};
