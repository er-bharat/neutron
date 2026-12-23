#include "core.h"
#include "epic.h"
#include "discid.h"

#include <csignal>
#include <sys/types.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QImageWriter>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QVariant>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

// Home directory expansion
QString Launcher::expandHome(QString path)
{
    path = path.trimmed();
    // A path pasted with its quotes ("/games/My Game/game.exe") is still just the path
    if (path.size() >= 2 && (path.front() == '"' || path.front() == '\'')
        && path.back() == path.front())
        path = path.mid(1, path.size() - 2).trimmed();
    if (path == "~" || path.startsWith("~/"))
        path.replace(0, 1, QDir::homePath());
    return path;
}

namespace PlayTime {

// Session recording
void record(QJsonObject &game, qint64 start, qint64 seconds, qint64 now)
{
    QJsonArray kept;
    qint64 already = 0;
    const QJsonArray sessions = game.value("sessions").toArray();
    for (const auto &v : sessions) {
        const QJsonObject s = v.toObject();
        const qint64 from = qint64(s.value("start").toDouble());
        const qint64 length = qint64(s.value("secs").toDouble());
        if (from == start)
            already = length;
        else if (from + length > now - kRecentWindow)
            kept.append(s);
    }
    kept.append(QJsonObject{{"start", double(start)}, {"secs", double(seconds)}});
    game.insert("sessions", kept);
    game.insert("playSeconds", double(total(game) + seconds - already));
}

// All-time playtime
qint64 total(const QJsonObject &game)
{
    return qint64(game.value("playSeconds").toDouble());
}

// Last 3 days playtime
qint64 recent(const QJsonObject &game, qint64 now)
{
    qint64 sum = 0;
    const QJsonArray sessions = game.value("sessions").toArray();
    for (const auto &v : sessions) {
        const QJsonObject s = v.toObject();
        const qint64 from = qint64(s.value("start").toDouble());
        const qint64 to = from + qint64(s.value("secs").toDouble());
        sum += qMax<qint64>(0, qMin(to, now) - qMax(from, now - kRecentWindow));
    }
    return sum;
}

// Playtime text
QString format(qint64 seconds)
{
    if (seconds < 60)
        return seconds > 0 ? QStringLiteral("under 1 min") : QStringLiteral("0 min");
    const qint64 minutes = seconds / 60;
    if (minutes < 60)
        return QString("%1 min").arg(minutes);
    return QString("%1 h %2 min").arg(minutes / 60).arg(minutes % 60);
}

namespace {
// Process ids whose command line points into a folder, as a Linux path or as the
// Windows path (Z:\\home\\...) that Wine and Proton processes show
QList<qint64> folderProcesses(const QString &dir, bool firstOnly = false)
{
    QString clean = dir;
    while (clean.size() > 1 && clean.endsWith('/'))
        clean.chop(1);
    const QByteArray unixDir = (clean + "/").toUtf8();
    QString windows = clean;
    windows.replace('/', '\\');
    const QByteArray win = (windows + "\\").toLower().toUtf8();

    QList<qint64> found;
    const qint64 self = QCoreApplication::applicationPid();
    const QStringList entries = QDir("/proc").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &pid : entries) {
        if (pid.isEmpty() || !pid.at(0).isDigit() || pid.toLongLong() == self)
            continue;
        QFile f("/proc/" + pid + "/cmdline");
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QByteArray cmd = f.readAll();
        if (cmd.contains(unixDir) || cmd.toLower().contains(win)) {
            found.append(pid.toLongLong());
            if (firstOnly)
                break;
        }
    }
    return found;
}
}

// Game started from a folder is running
bool folderGameRunning(const QString &dir)
{
    return !dir.isEmpty() && !folderProcesses(dir, true).isEmpty();
}

// Ask every process of a folder's game to quit
int stopFolderGame(const QString &dir)
{
    int count = 0;
    if (dir.isEmpty())
        return count;
    for (qint64 pid : folderProcesses(dir))
        if (::kill(static_cast<pid_t>(pid), SIGTERM) == 0)
            ++count;
    return count;
}

// Steam game process check
bool steamGameRunning(const QString &appId)
{
    const QByteArray wanted = "AppId=" + appId.toUtf8();
    const QStringList entries = QDir("/proc").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &pid : entries) {
        if (pid.isEmpty() || !pid.at(0).isDigit())
            continue;
        QFile f("/proc/" + pid + "/cmdline");
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QList<QByteArray> args = f.readAll().split('\0');
        if (args.contains(QByteArray("SteamLaunch")) && args.contains(wanted))
            return true;
    }
    return false;
}

}

namespace {

const QString kConnection = QStringLiteral("library");

bool sqlAvailable()
{
    return QSqlDatabase::isDriverAvailable("QSQLITE");
}

// Library file of older versions
QString legacyJsonFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/library.json";
}

QString jsonOf(const QJsonObject &o)
{
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

// Settings values are stored as JSON so booleans and numbers keep their type
QString encodeValue(const QJsonValue &v)
{
    return QString::fromUtf8(QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact));
}

QJsonValue decodeValue(const QByteArray &raw)
{
    const QJsonArray a = QJsonDocument::fromJson(raw).array();
    return a.isEmpty() ? QJsonValue(QJsonValue::Null) : a.at(0);
}

// Open (and create) the library database
QSqlDatabase openLibrary(bool *ok)
{
    *ok = false;
    if (!sqlAvailable())
        return {};
    QSqlDatabase db;
    if (QSqlDatabase::contains(kConnection)) {
        db = QSqlDatabase::database(kConnection, false);
    } else {
        QDir().mkpath(QFileInfo(Store::configFile()).absolutePath());
        db = QSqlDatabase::addDatabase("QSQLITE", kConnection);
        db.setDatabaseName(Store::configFile());
    }
    if (!db.isOpen() && !db.open())
        return db;
    QSqlQuery q(db);
    q.exec("PRAGMA journal_mode=WAL");
    q.exec("PRAGMA synchronous=NORMAL");
    q.exec("PRAGMA busy_timeout=3000");
    q.exec("CREATE TABLE IF NOT EXISTS settings(key TEXT PRIMARY KEY, value TEXT NOT NULL) "
           "WITHOUT ROWID");
    q.exec("CREATE TABLE IF NOT EXISTS games(id TEXT PRIMARY KEY, pos INTEGER NOT NULL, "
           "data TEXT NOT NULL) WITHOUT ROWID");
    q.exec("CREATE INDEX IF NOT EXISTS games_pos ON games(pos)");
    // Settings can hold an API key: readable by this user only
    QFile::setPermissions(Store::configFile(), QFile::ReadOwner | QFile::WriteOwner);
    *ok = true;
    return db;
}

// Old "extension = command" emulator list becomes one setting per console
void migrateEmulators(QJsonObject &settings)
{
    if (settings.contains("emulators")) {
        QStringList keep;
        const QStringList lines = settings.value("emulators").toString().split('\n');
        for (const QString &raw : lines) {
            const QString line = raw.trimmed();
            const int eq = int(line.indexOf('='));
            if (eq <= 0)
                continue;
            const QString left = line.left(eq).trimmed().toLower();
            const QString command = line.mid(eq + 1).trimmed();
            QString system;
            for (const Systems::Info &info : Systems::all())
                if (left == info.id)
                    system = info.id;
            if (system.isEmpty())
                system = Systems::detect("rom." + left);
            if (system.isEmpty() || system == "other") {
                keep << line;
                continue;
            }
            bool isDefault = false;
            for (const Systems::Info &info : Systems::all())
                if (system == info.id && command == info.command)
                    isDefault = true;
            const QString key = "emu_" + system;
            if (!isDefault && settings.value(key).toString().isEmpty())
                settings.insert(key, command);
        }
        if (keep.isEmpty())
            settings.remove("emulators");
        else
            settings.insert("emulators", keep.join('\n'));
    }
}

// Id of a game for the database; entries without one get a stable stand-in
QString rowId(const QJsonObject &g, int index, const QSet<QString> &taken)
{
    QString id = g.value("id").toString();
    if (id.isEmpty())
        id = QString("noid-%1").arg(index);
    while (taken.contains(id))
        id += "+";
    return id;
}

}

// Library file path: the SQLite database, or the old JSON file if SQLite is missing
QString Store::configFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)
           + (sqlAvailable() ? "/library.sqlite" : "/library.json");
}

// Artwork folder
QString Store::artDir(const QString &gameId)
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/art/" + gameId;
}

// Wine prefix folder name
QString Launcher::defaultPrefixName(const QString &gameName, const QDate &date)
{
    static const QRegularExpression unsafe("[^A-Za-z0-9]+");
    QString slug = gameName.toLower();
    slug.replace(unsafe, "-");
    while (slug.startsWith('-'))
        slug.remove(0, 1);
    while (slug.endsWith('-'))
        slug.chop(1);
    if (slug.isEmpty())
        slug = "game";
    return slug + "-" + date.toString("yyyy-MM-dd");
}

// Prefix folders that exist in the prefix root
QStringList Launcher::prefixNames(const QJsonObject &settings)
{
    const QString root = Launcher::expandHome(settings.value("prefixRoot").toString());
    if (root.isEmpty())
        return {};
    return QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase);
}

namespace {

// Old libraries named every prefix after the game's random id and kept the runtime folder
// under "steamrt4". Give each prefix a readable "<game>-<date>" name (renaming the folder on
// disk) and move the runtime folder to the "steamrt" setting. Returns true when anything changed.
bool migratePrefixes(QJsonObject &settings, QList<QJsonObject> &games)
{
    bool changed = false;
    if (settings.contains("steamrt4")) {
        if (!settings.contains("steamrt"))
            settings.insert("steamrt", settings.value("steamrt4"));
        settings.remove("steamrt4");
        changed = true;
    }

    const QString root = Launcher::expandHome(settings.value("prefixRoot").toString());
    QSet<QString> used;
    for (const QJsonObject &g : games)
        if (!g.value("prefixName").toString().isEmpty())
            used.insert(g.value("prefixName").toString());

    for (QJsonObject &g : games) {
        if (!g.value("prefixName").toString().isEmpty())
            continue;
        const QString kind = Launcher::type(g);
        if (kind != "windows" && kind != "epic")
            continue;
        if (!g.value("prefix").toString().trimmed().isEmpty())
            continue; // a hand-picked path stays as it is

        const QString legacy = root.isEmpty() ? QString() : root + "/" + g.value("id").toString();
        const QFileInfo old(legacy);
        const bool hasOld = !legacy.isEmpty() && old.isDir();
        QDateTime when = QDateTime::currentDateTime();
        if (hasOld) {
            // The date in the name is when the prefix was created
            const QDateTime born = old.birthTime().isValid() ? old.birthTime() : old.lastModified();
            if (born.isValid())
                when = born;
        }

        const QString base = Launcher::defaultPrefixName(g.value("name").toString(), when.date());
        if (!hasOld && !root.isEmpty()) {
            // The folder may already carry its new name (renamed by an earlier start whose
            // result was not saved): take the oldest unclaimed "<game>-<date>" folder
            const QString slug = base.left(base.size() - 11);
            const QRegularExpression made("^" + QRegularExpression::escape(slug)
                                          + "-\\d{4}-\\d{2}-\\d{2}(-\\d+)?$");
            for (const QString &dir : Launcher::prefixNames(settings)) {
                if (made.match(dir).hasMatch() && !used.contains(dir)) {
                    used.insert(dir);
                    g.insert("prefixName", dir);
                    changed = true;
                    break;
                }
            }
            if (!g.value("prefixName").toString().isEmpty())
                continue;
        }
        QString name = base;
        for (int n = 2; used.contains(name) || (!root.isEmpty() && QFileInfo::exists(root + "/" + name)); ++n)
            name = base + "-" + QString::number(n);

        // If the folder cannot be renamed the game keeps using it under the old name (see
        // Launcher::build) and the move is tried again at the next start
        if (hasOld && !QDir().rename(legacy, root + "/" + name))
            continue;
        used.insert(name);
        g.insert("prefixName", name);
        changed = true;
    }
    return changed;
}

} // namespace

// Library loading
void Store::load()
{
    settings = QJsonObject{{"umuRun", "umu-run"}, {"fullscreen", true}, {"gsWidth", "1920"},
                           {"gsHeight", "1080"}, {"gsFullscreen", true},
                           {"sgdbAuto", true}, {"steamCmd", "steam"}};
    games.clear();
    savedSettings.clear();
    savedGames.clear();

    QJsonObject saved;
    QList<QJsonObject> list;
    bool loaded = false;
    bool importLegacy = false;

    bool dbOk = false;
    QSqlDatabase db = openLibrary(&dbOk);
    if (dbOk) {
        QSqlQuery q(db);
        if (q.exec("SELECT key, value FROM settings")) {
            while (q.next())
                saved.insert(q.value(0).toString(), decodeValue(q.value(1).toByteArray()));
        }
        if (q.exec("SELECT data FROM games ORDER BY pos")) {
            while (q.next())
                list.append(QJsonDocument::fromJson(q.value(0).toByteArray()).object());
        }
        loaded = !saved.isEmpty() || !list.isEmpty();
    }

    if (!loaded) {
        // First start with the database (or no SQLite): read the old JSON file
        QFile f(legacyJsonFile());
        if (!f.open(QIODevice::ReadOnly))
            return;
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
        if (err.error != QJsonParseError::NoError) {
            QFile::copy(legacyJsonFile(), legacyJsonFile() + ".broken-"
                        + QString::number(QDateTime::currentSecsSinceEpoch()));
            return;
        }
        const QJsonObject root = doc.object();
        saved = root.value("settings").toObject();
        for (const auto &v : root.value("games").toArray())
            list.append(v.toObject());
        importLegacy = dbOk;
    }

    for (auto it = saved.begin(); it != saved.end(); ++it)
        settings.insert(it.key(), it.value());
    migrateEmulators(settings);
    games = list;
    const bool migrated = migratePrefixes(settings, games);

    if (dbOk) {
        // Remember what the database holds so saving writes only what changed
        if (!importLegacy) {
            for (auto it = saved.begin(); it != saved.end(); ++it)
                savedSettings.insert(it.key(), encodeValue(it.value()).toUtf8());
            // What the database holds is the list as loaded, before migrations changed it,
            // so that save() sees the migrated games as changed and writes them
            QSet<QString> taken;
            for (int i = 0; i < list.size(); ++i) {
                const QString id = rowId(list.at(i), i, taken);
                taken.insert(id);
                savedGames.insert(id, QByteArray::number(i) + ':' + jsonOf(list.at(i)).toUtf8());
            }
        } else if (save()) {
            // Moved into the database: keep the old file as a backup
            QFile::rename(legacyJsonFile(), legacyJsonFile() + ".migrated");
        }
    }
    if (migrated && !importLegacy)
        save();
}

// Library saving: only rows that changed are written
bool Store::save() const
{
    bool ok = false;
    QSqlDatabase db = openLibrary(&ok);
    if (!ok) {
        // No SQLite: write the JSON file as older versions did
        QDir().mkpath(QFileInfo(legacyJsonFile()).absolutePath());
        QJsonArray list;
        for (const QJsonObject &g : games)
            list.append(g);
        QSaveFile f(legacyJsonFile());
        if (!f.open(QIODevice::WriteOnly))
            return false;
        f.write(QJsonDocument(QJsonObject{{"settings", settings}, {"games", list}}).toJson());
        if (!f.commit())
            return false;
        return QFile::setPermissions(legacyJsonFile(), QFile::ReadOwner | QFile::WriteOwner);
    }

    if (!db.transaction())
        return false;
    bool good = true;
    QHash<QString, QByteArray> nowSettings;
    QHash<QString, QByteArray> nowGames;

    QSqlQuery putSetting(db);
    putSetting.prepare("INSERT OR REPLACE INTO settings(key, value) VALUES(?, ?)");
    for (auto it = settings.begin(); it != settings.end(); ++it) {
        const QByteArray raw = encodeValue(it.value()).toUtf8();
        nowSettings.insert(it.key(), raw);
        if (savedSettings.value(it.key()) == raw && savedSettings.contains(it.key()))
            continue;
        putSetting.bindValue(0, it.key());
        putSetting.bindValue(1, QString::fromUtf8(raw));
        good = putSetting.exec() && good;
    }
    QSqlQuery dropSetting(db);
    dropSetting.prepare("DELETE FROM settings WHERE key = ?");
    for (auto it = savedSettings.begin(); it != savedSettings.end(); ++it) {
        if (nowSettings.contains(it.key()))
            continue;
        dropSetting.bindValue(0, it.key());
        good = dropSetting.exec() && good;
    }

    QSqlQuery putGame(db);
    putGame.prepare("INSERT OR REPLACE INTO games(id, pos, data) VALUES(?, ?, ?)");
    QSet<QString> taken;
    for (int i = 0; i < games.size(); ++i) {
        const QString id = rowId(games.at(i), i, taken);
        taken.insert(id);
        const QString json = jsonOf(games.at(i));
        const QByteArray tag = QByteArray::number(i) + ':' + json.toUtf8();
        nowGames.insert(id, tag);
        if (savedGames.value(id) == tag && savedGames.contains(id))
            continue;
        putGame.bindValue(0, id);
        putGame.bindValue(1, i);
        putGame.bindValue(2, json);
        good = putGame.exec() && good;
    }
    QSqlQuery dropGame(db);
    dropGame.prepare("DELETE FROM games WHERE id = ?");
    for (auto it = savedGames.begin(); it != savedGames.end(); ++it) {
        if (nowGames.contains(it.key()))
            continue;
        dropGame.bindValue(0, it.key());
        good = dropGame.exec() && good;
    }

    if (!good || !db.commit()) {
        db.rollback();
        return false;
    }
    savedSettings = nowSettings;
    savedGames = nowGames;
    return true;
}

// Shrink artwork to what the interface can show, so originals are never kept at full size
void Store::fitArt(const QString &file, const QString &kind)
{
    QImageReader reader(file);
    reader.setAutoTransform(true);
    const QSize size = reader.size();
    if (!size.isValid())
        return;
    QSize limit(1920, 1080);
    if (kind == "portrait")
        limit = QSize(800, 1200);
    else if (kind == "hero")
        limit = QSize(2560, 1440);
    else if (kind == "logo")
        limit = QSize(1000, 500);
    if (size.width() <= limit.width() && size.height() <= limit.height())
        return;
    reader.setScaledSize(size.scaled(limit, Qt::KeepAspectRatio));
    const QImage image = reader.read();
    if (image.isNull())
        return;
    const QByteArray suffix = QFileInfo(file).suffix().toLower().toLatin1();
    const QString temp = file + ".new";
    QImageWriter writer(temp, suffix);
    if (suffix == "jpg" || suffix == "jpeg")
        writer.setQuality(92);
    if (writer.write(image)) {
        QFile::remove(file);
        QFile::rename(temp, file);
    } else {
        QFile::remove(temp);
    }
}

// New game entry
QJsonObject Store::newGame(const QString &exePath)
{
    const QFileInfo info(exePath);
    QString name = info.completeBaseName();
    static const QRegularExpression generic("^(game|launcher|start|play|run)$",
                                            QRegularExpression::CaseInsensitiveOption);
    if (generic.match(name).hasMatch())
        name = info.dir().dirName();
    return QJsonObject{{"id", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                       {"name", name},
                       {"prefixName", Launcher::defaultPrefixName(name, QDate::currentDate())},
                       {"exe", info.absoluteFilePath()}};
}

// Artwork import
QString Store::importArt(const QString &gameId, const QString &kind, const QString &source)
{
    if (source.isEmpty())
        return {};
    const QString dir = artDir(gameId);
    if (QFileInfo(source).absolutePath() == dir)
        return source;
    QDir().mkpath(dir);
    const QString dest = QString("%1/%2-%3.%4").arg(dir, kind)
                             .arg(QDateTime::currentMSecsSinceEpoch())
                             .arg(QFileInfo(source).suffix().toLower());
    if (!QFile::copy(source, dest))
        return source;
    fitArt(dest, kind);
    return dest;
}

namespace {

// Per-game or default value
QString pick(const QJsonObject &game, const QJsonObject &settings, const QString &key)
{
    const QString v = game.value(key).toString().trimmed();
    return v.isEmpty() ? settings.value(key).toString().trimmed() : v;
}

// Per-game or default switch
bool flag(const QJsonObject &game, const QJsonObject &settings, const QString &key)
{
    const QString v = game.value(key).toString();
    if (v == "on")
        return true;
    if (v == "off")
        return false;
    return settings.value(key).toBool();
}

// Environment exports
void applyExports(QProcessEnvironment &env, const QString &text)
{
    static const QRegularExpression line(
        "^\\s*(?:export\\s+)?([A-Za-z_][A-Za-z0-9_]*)=(.*?)\\s*$");
    const QStringList lines = text.split('\n');
    for (const QString &l : lines) {
        const auto m = line.match(l);
        if (!m.hasMatch())
            continue;
        QString value = m.captured(2);
        if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'')
            && value.back() == value.front())
            value = value.mid(1, value.size() - 2);
        env.insert(m.captured(1), value);
    }
}

// Gamescope arguments
QStringList gamescopeArgs(const QJsonObject &game, const QJsonObject &s)
{
    const QString custom = game.value("gamescopeArgs").toString().trimmed();
    if (!custom.isEmpty())
        return QProcess::splitCommand(custom);

    QStringList a;
    auto value = [&](const char *key, const QString &opt) {
        const QString v = s.value(key).toString().trimmed();
        if (!v.isEmpty())
            a << opt << v;
    };
    value("gsWidth", "-W");
    value("gsHeight", "-H");
    value("gsGameWidth", "-w");
    value("gsGameHeight", "-h");
    value("gsRefresh", "-r");
    value("gsFilter", "-F");
    value("gsSharpness", "--sharpness");
    if (s.value("gsFullscreen").toBool()) a << "-f";
    if (s.value("gsBorderless").toBool()) a << "-b";
    if (s.value("gsVrr").toBool()) a << "--adaptive-sync";
    if (s.value("gsHdr").toBool()) a << "--hdr-enabled";
    if (s.value("gsGrab").toBool()) a << "--force-grab-cursor";
    a << QProcess::splitCommand(s.value("gsExtra").toString());
    return a;
}

// Emulator command
QStringList emulatorCommand(const QJsonObject &game, const QJsonObject &s, const QString &rom)
{
    QString line = game.value("emulator").toString().trimmed();
    const QString system = Systems::of(game);
    if (line.isEmpty() && !system.isEmpty())
        line = s.value("emu_" + system).toString().trimmed();
    if (line.isEmpty()) {
        const QString ext = QFileInfo(rom).suffix().toLower();
        const QStringList lines = s.value("emulators").toString().split('\n');
        for (const QString &l : lines) {
            const int eq = int(l.indexOf('='));
            if (eq > 0 && l.left(eq).trimmed().toLower() == ext)
                line = l.mid(eq + 1).trimmed();
        }
    }
    if (line.isEmpty()) {
        const QStringList lines = s.value("emulators").toString().split('\n');
        for (const QString &l : lines) {
            const int eq = int(l.indexOf('='));
            if (eq > 0 && l.left(eq).trimmed().toLower() == system)
                line = l.mid(eq + 1).trimmed();
        }
    }
    if (line.isEmpty()) {
        for (const Systems::Info &info : Systems::all())
            if (system == info.id)
                line = info.command;
    }
    QStringList cmd = QProcess::splitCommand(line);
    if (cmd.isEmpty())
        return cmd;
    bool placed = false;
    for (QString &part : cmd) {
        placed = placed || part.contains("{rom}");
        part = Launcher::expandHome(part);
        part.replace("{rom}", rom);
    }
    if (!placed) {
        // DOSBox config files are passed with -conf, programs are passed directly
        if (system == "dos" && QFileInfo(rom).suffix().toLower() == "conf")
            cmd << "-conf";
        cmd << rom;
    }
    return cmd;
}

}

namespace Systems {

// Console table
const QList<Info> &all()
{
    static const QList<Info> list{
        {"nes", "NES", "fceux"},
        {"snes", "SNES", "snes9x-gtk"},
        {"n64", "Nintendo 64", "mupen64plus"},
        {"gc", "GameCube", "dolphin-emu -e {rom}"},
        {"wii", "Wii", "dolphin-emu -e {rom}"},
        {"gb", "Game Boy", "mgba-qt"},
        {"gbc", "Game Boy Color", "mgba-qt"},
        {"gba", "Game Boy Advance", "mgba-qt"},
        {"nds", "Nintendo DS", "melonDS"},
        {"3ds", "Nintendo 3DS", ""},
        {"ps1", "PS1", "duckstation-qt"},
        {"ps2", "PS2", "pcsx2-qt"},
        {"psp", "PSP", "PPSSPPQt"},
        {"genesis", "Mega Drive", "blastem"},
        {"sms", "Master System", ""},
        {"gg", "Game Gear", ""},
        {"segacd", "Sega CD", ""},
        {"saturn", "Saturn", ""},
        {"dreamcast", "Dreamcast", "flycast"},
        {"pce", "PC Engine", ""},
        {"atari", "Atari 2600", "stella"},
        {"dos", "DOS", "dosbox -exit"},
        {"other", "Other", ""}};
    return list;
}

// Console name
QString label(const QString &id)
{
    for (const Info &s : all())
        if (id == s.id)
            return s.label;
    return id;
}

namespace {

// Console by extension
QString byExtension(const QString &ext)
{
    static const QHash<QString, QString> map{
        {"nes", "nes"}, {"fds", "nes"}, {"unf", "nes"},
        {"sfc", "snes"}, {"smc", "snes"},
        {"n64", "n64"}, {"z64", "n64"}, {"v64", "n64"},
        {"gcm", "gc"}, {"gcz", "gc"}, {"wbfs", "wii"}, {"wad", "wii"},
        {"gb", "gb"}, {"gbc", "gbc"}, {"gba", "gba"}, {"nds", "nds"},
        {"3ds", "3ds"}, {"cci", "3ds"}, {"cia", "3ds"},
        {"cso", "psp"}, {"pbp", "psp"},
        {"md", "genesis"}, {"gen", "genesis"}, {"smd", "genesis"},
        {"sms", "sms"}, {"gg", "gg"}, {"gdi", "dreamcast"}, {"cdi", "dreamcast"},
        {"pce", "pce"}, {"a26", "atari"}, {"com", "dos"}, {"bat", "dos"}};
    return map.value(ext);
}

// Disc image formats
bool isDiscImage(const QString &ext)
{
    static const QStringList list{"iso", "bin", "cue", "img", "chd", "mdf", "m3u", "rvz", "ciso"};
    return list.contains(ext);
}

// Console by file header
QString sniff(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray head = f.peek(0x200);
    if (head.mid(0x1c, 4) == QByteArray::fromHex("c2339f3d"))
        return "gc";
    if (head.mid(0x18, 4) == QByteArray::fromHex("5d1c9ea3"))
        return "wii";
    if (head.contains("SEGADISCSYSTEM"))
        return "segacd";
    if (head.contains("SEGA SEGASATURN"))
        return "saturn";
    if (head.contains("SEGA SEGAKATANA"))
        return "dreamcast";
    if (head.mid(0x100, 4) == "SEGA")
        return "genesis";

    f.close();
    return QString::fromStdString(discid::playstation(QFile::encodeName(path).toStdString()));
}

// First file of a cue or playlist
QString firstReferenced(const QString &path, const QString &ext)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    static const QRegularExpression cueFile("FILE\\s+\"([^\"]+)\"");
    const QString text = QString::fromUtf8(f.read(64 * 1024));
    QString name;
    if (ext == "cue") {
        name = cueFile.match(text).captured(1);
    } else {
        const QStringList lines = text.split('\n');
        for (const QString &line : lines)
            if (name.isEmpty() && !line.trimmed().startsWith('#'))
                name = line.trimmed();
    }
    return name.isEmpty() ? name : QDir(QFileInfo(path).absolutePath()).absoluteFilePath(name);
}

// Console by folder name
QString byFolder(const QString &path)
{
    static const QHash<QString, QString> aliases{
        {"psx", "ps1"}, {"playstation", "ps1"}, {"playstation2", "ps2"},
        {"gamecube", "gc"}, {"ngc", "gc"}, {"megadrive", "genesis"},
        {"mastersystem", "sms"}, {"gamegear", "gg"}, {"dc", "dreamcast"},
        {"famicom", "nes"}, {"superfamicom", "snes"}, {"dosbox", "dos"}, {"msdos", "dos"},
        {"dosgames", "dos"}};
    QStringList parts = QFileInfo(path).absolutePath().toLower().split('/', Qt::SkipEmptyParts);
    for (int i = int(parts.size()) - 1; i >= 0; --i) {
        const QString part = QString(parts.at(i)).remove(' ');
        if (aliases.contains(part))
            return aliases.value(part);
        for (const Info &s : all())
            if (part == s.id && part != "other")
                return part;
    }
    return {};
}

}

// Console detection
QString detect(const QString &romPath)
{
    QString path = Launcher::expandHome(romPath);
    QString ext = QFileInfo(path).suffix().toLower();
    const QString direct = byExtension(ext);
    if (!direct.isEmpty())
        return direct;
    if (!isDiscImage(ext))
        return byFolder(path);

    QString data = path;
    for (int depth = 0; depth < 2 && (ext == "cue" || ext == "m3u"); ++depth) {
        data = firstReferenced(data, ext);
        ext = QFileInfo(data).suffix().toLower();
    }
    QString found = sniff(data);
    if (found.isEmpty())
        found = byFolder(path);
    return found;
}

// ROM used by an entry
QString romPath(const QJsonObject &game)
{
    const QString type = Launcher::type(game);
    if (type == "rom")
        return game.value("exe").toString();
    if (type != "native")
        return {};
    const QStringList args = QProcess::splitCommand(game.value("args").toString());
    if (args.isEmpty())
        return {};
    const QString ext = QFileInfo(args.last()).suffix().toLower();
    return !byExtension(ext).isEmpty() || isDiscImage(ext) ? args.last() : QString();
}

// Effective console
QString of(const QJsonObject &game)
{
    const QString chosen = game.value("system").toString();
    if (chosen == "none")
        return {};
    if (!chosen.isEmpty())
        return chosen;
    const QString found = game.value("detected").toString();
    if (found.isEmpty() && Launcher::type(game) == "rom")
        return "other";
    return found;
}

}

// Entry type
QString Launcher::type(const QJsonObject &game)
{
    const QString t = game.value("type").toString();
    return t.isEmpty() ? QStringLiteral("windows") : t;
}

// File of an entry no longer exists
bool Launcher::missingFile(const QJsonObject &g)
{
    const QString kind = type(g);
    if (kind == "steam")
        return false;
    const QString exe = expandHome(g.value("exe").toString().trimmed());
    if (kind == "epic" && exe.isEmpty()) {
        const QString dir = expandHome(g.value("workDir").toString().trimmed());
        return !dir.isEmpty() && !QFileInfo::exists(dir);
    }
    // Plain command names (looked up in PATH) cannot be checked
    if (!exe.isEmpty() && (kind != "native" || exe.contains('/')) && !QFileInfo::exists(exe))
        return true;
    // Custom commands that open a ROM
    const QString rom = Systems::romPath(g);
    return !rom.isEmpty() && !QFileInfo::exists(expandHome(rom));
}

// Launch command and environment
// Proton, umu, Wine, DXVK, vkd3d and driver options shown in the interface
const QList<ProtonOption> &Launcher::protonOptions()
{
    static const QList<ProtonOption> list = [] {
        using K = ProtonOption;
        QList<ProtonOption> o;
        auto toggle = [&](const char *group, const char *key, const char *label,
                          const QStringList &env) {
            o.append(K{K::Toggle, key, label, group, {}, env, {}});
        };
        auto text = [&](const char *group, const char *key, const char *label, const char *var,
                        const char *hint = "") {
            o.append(K{K::Text, key, label, group, hint, {var}, {}});
        };
        auto choice = [&](const char *group, const char *key, const char *label,
                          const QList<K::ChoiceItem> &choices) {
            o.append(K{K::Choice, key, label, group, {}, {}, choices});
        };

        // umu
        const char *runtime = "Runtime";
        toggle(runtime, "noRuntimeUpdate", "No runtime updates", {"UMU_RUNTIME_UPDATE=0"});
        toggle(runtime, "noFixes", "Disable protonfixes", {"PROTONFIXES_DISABLE=1"});
        toggle(runtime, "umuLog", "umu debug log", {"UMU_LOG=1"});
        text(runtime, "umuHttpTimeout", "Download timeout (seconds)", "UMU_HTTP_TIMEOUT", "5");
        text(runtime, "umuHttpRetries", "Download retries", "UMU_HTTP_RETRIES", "3");
        text(runtime, "hostLocale", "Game locale", "HOST_LC_ALL", "en_US.UTF-8");

        // Compatibility and synchronisation
        const char *compat = "Compatibility";
        toggle(compat, "noFsync", "Disable fsync", {"PROTON_NO_FSYNC=1"});
        toggle(compat, "noEsync", "Disable esync", {"PROTON_NO_ESYNC=1"});
        toggle(compat, "noNtsync", "Disable ntsync", {"PROTON_NO_NTSYNC=1"});
        toggle(compat, "forceLgAdd", "Force large address aware", {"PROTON_FORCE_LARGE_ADDRESS_AWARE=1"});
        toggle(compat, "heapDelayFree", "Delay freeing memory", {"PROTON_HEAP_DELAY_FREE=1"});
        toggle(compat, "noWriteWatch", "Disable write watch (unsafe)", {"PROTON_NO_WRITE_WATCH=1"});
        toggle(compat, "gameDrive", "S: drive for the game's library", {"PROTON_SET_GAME_DRIVE=1"});
        toggle(compat, "oldGlString", "Short OpenGL extension string", {"PROTON_OLD_GL_STRING=1"});
        toggle(compat, "noSteamFfmpeg", "Ignore Steam's ffmpeg", {"PROTON_NO_STEAM_FFMPEG=1"});
        toggle(compat, "noMfDxgi", "Video playback workaround", {"WINE_DO_NOT_CREATE_DXGI_DEVICE_MANAGER=1"});
        toggle(compat, "kwinHacks", "KDE window hacks", {"WINE_USE_KWIN_HACKS=1"});
        text(compat, "dllOverrides", "DLL overrides", "WINEDLLOVERRIDES", "dinput8=n,b");

        // Graphics
        const char *graphics = "Graphics";
        toggle(graphics, "wined3d", "Use WineD3D instead of DXVK", {"PROTON_USE_WINED3D=1"});
        toggle(graphics, "noD3d11", "Disable Direct3D 11", {"PROTON_NO_D3D11=1"});
        toggle(graphics, "noD3d10", "Disable Direct3D 10", {"PROTON_NO_D3D10=1"});
        toggle(graphics, "dxvkD3d8", "DXVK for Direct3D 8", {"PROTON_DXVK_D3D8=1"});
        toggle(graphics, "dxvkAsync", "DXVK async shaders", {"DXVK_ASYNC=1"});
        toggle(graphics, "vkd3dFl12", "Force Direct3D 12 feature level 12", {"VKD3D_FEATURE_LEVEL=12_0"});
        toggle(graphics, "noOpwr", "Disable Vulkan other-process rendering", {"WINE_DISABLE_VULKAN_OPWR=1"});
        toggle(graphics, "integerScaling", "Integer scaling", {"WINE_FULLSCREEN_INTEGER_SCALING=1"});
        toggle(graphics, "fsr", "Fullscreen FSR", {"WINE_FULLSCREEN_FSR=1"});
        choice(graphics, "fsrStrength", "FSR sharpness",
               {{"Default", "", {}}, {"0 (sharpest)", "0", {"WINE_FULLSCREEN_FSR_STRENGTH=0"}},
                {"1", "1", {"WINE_FULLSCREEN_FSR_STRENGTH=1"}},
                {"2", "2", {"WINE_FULLSCREEN_FSR_STRENGTH=2"}},
                {"3", "3", {"WINE_FULLSCREEN_FSR_STRENGTH=3"}},
                {"4", "4", {"WINE_FULLSCREEN_FSR_STRENGTH=4"}},
                {"5 (softest)", "5", {"WINE_FULLSCREEN_FSR_STRENGTH=5"}}});
        toggle(graphics, "wayland", "Proton native Wayland", {"PROTON_ENABLE_WAYLAND=1"});
        toggle(graphics, "hdr", "HDR", {"PROTON_ENABLE_HDR=1", "ENABLE_HDR_WSI=1", "DXVK_HDR=1"});
        toggle(graphics, "fnaD3d11", "FNA games use Direct3D 11", {"FNA3D_FORCE_DRIVER=D3D11"});
        toggle(graphics, "hideNvGpu", "Report NVIDIA GPU as AMD", {"PROTON_HIDE_NVIDIA_GPU=1"});
        toggle(graphics, "enableNvapi", "Enable NVAPI", {"PROTON_ENABLE_NVAPI=1"});
        toggle(graphics, "disableNvapi", "Disable NVAPI", {"PROTON_DISABLE_NVAPI=1"});
        toggle(graphics, "mesaGlthread", "Mesa threaded OpenGL", {"MESA_GLTHREAD=true"});
        toggle(graphics, "nvThreaded", "NVIDIA threaded OpenGL", {"__GL_THREADED_OPTIMIZATIONS=1"});
        choice(graphics, "gpu", "Graphics card",
               {{"Default", "", {}}, {"Secondary GPU (AMD, Intel)", "dri", {"DRI_PRIME=1"}},
                {"NVIDIA GPU", "nvidia",
                 {"__NV_PRIME_RENDER_OFFLOAD=1", "__VK_LAYER_NV_optimus=NVIDIA_only",
                  "__GLX_VENDOR_LIBRARY_NAME=nvidia"}}});
        text(graphics, "dxvkHud", "DXVK overlay", "DXVK_HUD", "fps,frametimes");
        text(graphics, "dxvkFrameRate", "DXVK frame limit", "DXVK_FRAME_RATE", "60");
        text(graphics, "vkd3dConfig", "vkd3d options", "VKD3D_CONFIG", "force_bindless_texel_buffer");

        // Input and audio
        const char *input = "Input and audio";
        choice(input, "xalia", "Xalia gamepad interface",
               {{"Default", "", {}}, {"On", "on", {"PROTON_USE_XALIA=1"}},
                {"Off", "off", {"PROTON_USE_XALIA=0"}}});
        toggle(input, "noXim", "Disable XIM input", {"PROTON_NO_XIM=1"});
        text(input, "pulseLatency", "Audio latency (ms)", "PULSE_LATENCY_MSEC", "60");

        // Debugging
        const char *debug = "Debug";
        toggle(debug, "protonLog", "Proton log", {"PROTON_LOG=1"});
        text(debug, "protonLogDir", "Log folder", "PROTON_LOG_DIR");
        choice(debug, "wineDebug", "Wine messages",
               {{"Default", "", {}}, {"None", "none", {"WINEDEBUG=-all"}},
                {"Hide fixme", "fixme", {"WINEDEBUG=fixme-all"}},
                {"Errors only", "err", {"WINEDEBUG=-all,err+all"}}});
        toggle(debug, "dumpDebug", "Write debug scripts", {"PROTON_DUMP_DEBUG_COMMANDS=1"});
        text(debug, "crashReportDir", "Crash report folder", "PROTON_CRASH_REPORT_DIR");
        toggle(debug, "waitAttach", "Wait for a debugger", {"PROTON_WAIT_ATTACH=1"});
        return o;
    }();
    return list;
}

LaunchSpec Launcher::build(const QJsonObject &s, const QJsonObject &g)
{
    LaunchSpec spec;
    spec.env = QProcessEnvironment::systemEnvironment();
    auto &env = spec.env;

    const QString kind = type(g);
    const bool epic = kind == "epic"; // launched by Legendary, run through umu like a Windows game
    const bool windows = kind == "windows";
    const QString exe = Launcher::expandHome(g.value("exe").toString());
    spec.workDir = Launcher::expandHome(g.value("workDir").toString());
    if (spec.workDir.isEmpty())
        spec.workDir = exe.contains('/') ? QFileInfo(exe).absolutePath() : QDir::homePath();

    if (kind == "steam") {
        QStringList cmd = QProcess::splitCommand(s.value("steamCmd").toString());
        if (cmd.isEmpty())
            cmd << "steam";
        spec.program = Launcher::expandHome(cmd.takeFirst());
        spec.args = cmd << "-applaunch" << g.value("appId").toString();
        return spec;
    }

    if (windows || epic) {
        const QString proton = Launcher::expandHome(pick(g, s, "protonPath"));
        if (!proton.isEmpty())
            env.insert("PROTONPATH", proton);

        QString prefix = Launcher::expandHome(g.value("prefix").toString());
        const QString root = Launcher::expandHome(s.value("prefixRoot").toString());
        if (prefix.isEmpty() && !root.isEmpty()) {
            const QString id = g.value("id").toString();
            const QString name = g.value("prefixName").toString().trimmed();
            prefix = root + "/" + (name.isEmpty() ? id : name);
            // Not renamed yet (see migratePrefixes): keep using the folder under its old name
            if (!name.isEmpty() && !QFileInfo::exists(prefix) && QFileInfo(root + "/" + id).isDir())
                prefix = root + "/" + id;
        }
        if (!prefix.isEmpty())
            env.insert("WINEPREFIX", prefix);

        const QString gameId = g.value("gameId").toString().trimmed();
        env.insert("GAMEID", gameId.isEmpty() ? QStringLiteral("umu-default") : gameId);
        QString store = pick(g, s, "store");
        if (store.isEmpty() && epic)
            store = "egs";
        if (!store.isEmpty())
            env.insert("STORE", store);
        const QString verb = g.value("protonVerb").toString();
        if (!verb.isEmpty())
            env.insert("PROTON_VERB", verb);

        auto setPairs = [&env](const QStringList &pairs) {
            for (const QString &pair : pairs) {
                const int eq = int(pair.indexOf('='));
                if (eq > 0)
                    env.insert(pair.left(eq), pair.mid(eq + 1));
            }
        };
        for (const ProtonOption &option : Launcher::protonOptions()) {
            switch (option.kind) {
            case ProtonOption::Toggle:
                if (flag(g, s, option.key))
                    setPairs(option.env);
                break;
            case ProtonOption::Text: {
                const QString value = pick(g, s, option.key);
                if (!value.isEmpty())
                    for (const QString &name : option.env)
                        env.insert(name, value);
                break;
            }
            case ProtonOption::Choice: {
                const QString value = pick(g, s, option.key);
                for (const ProtonOption::ChoiceItem &choice : option.choices)
                    if (!value.isEmpty() && choice.value == value)
                        setPairs(choice.env);
                break;
            }
            }
        }
    }

    applyExports(env, s.value("env").toString());
    applyExports(env, g.value("env").toString());

    QStringList cmd;
    const bool gamescope = flag(g, s, "gamescope");
    const bool mangohud = flag(g, s, "mangohud");
    if (gamescope) {
        QString bin = Launcher::expandHome(s.value("gamescopeBin").toString());
        cmd << (bin.isEmpty() ? QStringLiteral("gamescope") : bin) << gamescopeArgs(g, s) << "--";
    }

    if (mangohud)
        cmd << "mangohud";
    if (flag(g, s, "gamemode"))
        cmd << "gamemoderun";
    cmd << QProcess::splitCommand(pick(g, s, "wrapper"));
    QStringList extra = QProcess::splitCommand(g.value("args").toString());
    if (epic) {
        // legendary launch <app> --no-wine --wrapper umu-run
        const QStringList legendary = Epic::command(s);
        const QString umu = Launcher::expandHome(s.value("umuRun").toString());
        cmd << legendary << "launch" << g.value("appId").toString() << "--no-wine" << "--wrapper"
            << (umu.isEmpty() ? QStringLiteral("umu-run") : umu);
    } else if (windows) {
        const QString umu = Launcher::expandHome(s.value("umuRun").toString());
        cmd << (umu.isEmpty() ? QStringLiteral("umu-run") : umu) << exe;
    } else {
        for (QString &a : extra)
            a = Launcher::expandHome(a);
        if (kind == "rom") {
            const QStringList emulator = emulatorCommand(g, s, exe);
            if (emulator.isEmpty())
                return spec;
            cmd << emulator;
        } else {
            cmd << exe;
        }
    }
    cmd << extra;

    spec.program = cmd.takeFirst();
    spec.args = cmd;
    return spec;
}

// umu looks for its runtime as ~/.local/share/umu/steamrt<N>. The link name is taken from the
// chosen folder ("steamrt3", "SteamLinuxRuntime_4", "SteamLinuxRuntime_sniper" ...)
static QString runtimeLinkName(const QString &folder)
{
    static const QRegularExpression numbered("^(?:steamrt|SteamLinuxRuntime_?)(\\d+)$",
                                             QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch m = numbered.match(folder);
    if (m.hasMatch())
        return "steamrt" + m.captured(1);
    if (folder.compare("SteamLinuxRuntime_sniper", Qt::CaseInsensitive) == 0)
        return "steamrt3";
    return "steamrt4";
}

// Steam Linux Runtime folder link
bool Launcher::linkRuntime(const QString &runtimeDir, QString *error)
{
    if (runtimeDir.trimmed().isEmpty())
        return true;
    const QString target = QDir::cleanPath(Launcher::expandHome(runtimeDir));
    const QString base =
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/umu";
    const QString link = base + "/" + runtimeLinkName(QFileInfo(target).fileName());
    const QFileInfo current(link);

    if (target == link)
        return true;
    if (!QFileInfo(target).isDir()) {
        *error = "Steam Linux Runtime folder does not exist: " + target;
        return false;
    }
    if (current.isSymLink()) {
        if (current.symLinkTarget() == target)
            return true;
        QFile::remove(link);
    } else if (current.exists()) {
        *error = link + " is a real folder. Move or rename it first, then save again.";
        return false;
    }
    if (!QDir().mkpath(base) || !QFile::link(target, link)) {
        *error = "Could not create the link " + link;
        return false;
    }
    return true;
}

// Quote for a POSIX shell only when needed, so the preview can be pasted into a terminal
static QString shellQuote(const QString &s)
{
    static const QRegularExpression safe("^[A-Za-z0-9_@%+=:,./-]+$");
    if (safe.match(s).hasMatch())
        return s;
    QString q = s;
    q.replace('\'', "'\\''");
    return '\'' + q + '\'';
}

// Launch preview text
QString Launcher::describe(const LaunchSpec &spec)
{
    QStringList out;
    const QProcessEnvironment system = QProcessEnvironment::systemEnvironment();
    QStringList keys = spec.env.keys();
    keys.sort();
    for (const QString &k : keys)
        if (!system.contains(k) || system.value(k) != spec.env.value(k))
            out << k + "=" + shellQuote(spec.env.value(k));
    QStringList words{shellQuote(spec.program)};
    for (const QString &a : spec.args)
        words << shellQuote(a);
    out << QString() << words.join(' ');
    return out.join('\n');
}
