#pragma once
#include <QByteArray>
#include <QDate>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

// Settings and library storage
struct Store {
    QJsonObject settings;
    QList<QJsonObject> games;

    void load();
    bool save() const;
    static QString configFile();
    static QString artDir(const QString &gameId);
    static QJsonObject newGame(const QString &exePath);
    static QString importArt(const QString &gameId, const QString &kind, const QString &source);
    // Downscale a stored picture to the largest size the interface uses for its kind
    static void fitArt(const QString &file, const QString &kind);

    // What the database already holds, so saving writes only the rows that changed
    mutable QHash<QString, QByteArray> savedSettings;
    mutable QHash<QString, QByteArray> savedGames;
};

// Prepared launch
struct LaunchSpec {
    QString program;
    QStringList args;
    QProcessEnvironment env;
    QString workDir;
};

// Playtime tracking
namespace PlayTime {
constexpr qint64 kRecentWindow = 3 * 24 * 60 * 60;
void record(QJsonObject &game, qint64 start, qint64 seconds, qint64 now);
qint64 total(const QJsonObject &game);
qint64 recent(const QJsonObject &game, qint64 now);
QString format(qint64 seconds);
bool steamGameRunning(const QString &appId);
// Processes (native or Wine/Proton) started from a game folder
bool folderGameRunning(const QString &dir);
int stopFolderGame(const QString &dir);
}

// Console detection
namespace Systems {
// One console
struct Info {
    const char *id;
    const char *label;
    const char *command;
};
const QList<Info> &all();
QString label(const QString &id);
QString detect(const QString &romPath);
QString romPath(const QJsonObject &game);
QString of(const QJsonObject &game);
}

// One Proton / umu / Wine setting that the interface offers instead of a hand-written export.
// Toggle: env holds NAME=value pairs set when it is on. Text: env holds variable names that
// receive the typed value. Choice: each choice carries its own NAME=value pairs.
struct ProtonOption {
    enum Kind { Toggle, Text, Choice };
    struct ChoiceItem {
        QString label;
        QString value;
        QStringList env;
    };
    Kind kind;
    QString key;
    QString label;
    QString group;
    QString hint;
    QStringList env;
    QList<ChoiceItem> choices;
};

// Game launching
namespace Launcher {
const QList<ProtonOption> &protonOptions();
QString type(const QJsonObject &game);
// The game's file or folder was moved or deleted
bool missingFile(const QJsonObject &game);
QString expandHome(QString path);
// Folder name of a game's Wine prefix: "<game name>-<YYYY-MM-DD>"
QString defaultPrefixName(const QString &gameName, const QDate &date);
// Existing prefix folders (names only) inside the prefix root, for switching a game's prefix
QStringList prefixNames(const QJsonObject &settings);
LaunchSpec build(const QJsonObject &settings, const QJsonObject &game);
bool linkRuntime(const QString &runtimeDir, QString *error);
QString describe(const LaunchSpec &spec);
}
