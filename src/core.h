#pragma once
#include <QJsonObject>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

// Settings and games are plain JSON objects, so a new option only needs a form field.
struct Store {
    QJsonObject settings;
    QList<QJsonObject> games;

    void load();
    bool save() const;
    static QString configFile();
    static QString artDir(const QString &gameId);
    static QJsonObject newGame(const QString &exePath);
    static QString importArt(const QString &gameId, const QString &kind, const QString &source);
};

struct LaunchSpec {
    QString program;
    QStringList args;
    QProcessEnvironment env;
    QString workDir;
};

// Playtime is kept in each game: a total, plus the sessions of the last 3 days.
namespace PlayTime {
constexpr qint64 kRecentWindow = 3 * 24 * 60 * 60; // rolling 72 hours
// Safe to call repeatedly for one session; "seconds" is its length so far.
void record(QJsonObject &game, qint64 start, qint64 seconds, qint64 now);
qint64 total(const QJsonObject &game);
qint64 recent(const QJsonObject &game, qint64 now);
QString format(qint64 seconds);
// True while Steam is running the game with this App ID.
bool steamGameRunning(const QString &appId);
}

// Emulated consoles, used for categories and default emulators.
namespace Systems {
struct Info {
    const char *id;
    const char *label;
    const char *command; // used when Settings has no matching line
};
const QList<Info> &all();
QString label(const QString &id);
QString detect(const QString &romPath); // empty if unknown; may read the file
// The ROM a game refers to: its file, or the last argument of a custom command.
QString romPath(const QJsonObject &game);
QString of(const QJsonObject &game); // user's choice, else the detected value
}

namespace Launcher {
// "windows", "native", "rom" or "steam"
QString type(const QJsonObject &game);
LaunchSpec build(const QJsonObject &settings, const QJsonObject &game);
// Points umu's steamrt4 folder at the user's copy. Never deletes real data.
bool linkRuntime(const QString &runtimeDir, QString *error);
QString describe(const LaunchSpec &spec);
}
