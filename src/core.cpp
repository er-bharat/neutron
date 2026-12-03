#include "core.h"
#include "discid.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

namespace PlayTime {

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
            kept.append(s); // older sessions only live on in the total
    }
    kept.append(QJsonObject{{"start", double(start)}, {"secs", double(seconds)}});
    game.insert("sessions", kept);
    game.insert("playSeconds", double(total(game) + seconds - already));
}

qint64 total(const QJsonObject &game)
{
    return qint64(game.value("playSeconds").toDouble());
}

qint64 recent(const QJsonObject &game, qint64 now)
{
    qint64 sum = 0;
    const QJsonArray sessions = game.value("sessions").toArray();
    for (const auto &v : sessions) {
        const QJsonObject s = v.toObject();
        const qint64 from = qint64(s.value("start").toDouble());
        const qint64 to = from + qint64(s.value("secs").toDouble());
        // Only the part of a session inside the window counts.
        sum += qMax<qint64>(0, qMin(to, now) - qMax(from, now - kRecentWindow));
    }
    return sum;
}

QString format(qint64 seconds)
{
    if (seconds < 60)
        return seconds > 0 ? QStringLiteral("under 1 min") : QStringLiteral("0 min");
    const qint64 minutes = seconds / 60;
    if (minutes < 60)
        return QString("%1 min").arg(minutes);
    return QString("%1 h %2 min").arg(minutes / 60).arg(minutes % 60);
}

bool steamGameRunning(const QString &appId)
{
    // Steam wraps every game in: reaper SteamLaunch AppId=<id> -- ...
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

} // namespace PlayTime

QString Store::configFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/library.json";
}

QString Store::artDir(const QString &gameId)
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/art/" + gameId;
}

void Store::load()
{
    settings = QJsonObject{{"umuRun", "umu-run"}, {"fullscreen", true}, {"gsWidth", "1920"},
                           {"gsHeight", "1080"}, {"gsFullscreen", true},
                           {"sgdbAuto", true}, {"steamCmd", "steam"},
                           {"emulators", "nes=fceux\nfds=fceux\nsfc=snes9x-gtk\nsmc=snes9x-gtk\n"
                                         "gb=mgba-qt\ngbc=mgba-qt\ngba=mgba-qt\n"
                                         "n64=mupen64plus\nz64=mupen64plus\n"}};
    games.clear();

    QFile f(configFile());
    if (!f.open(QIODevice::ReadOnly))
        return;
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError) {
        // Keep the unreadable file so the next save cannot destroy the library.
        QFile::copy(configFile(), configFile() + ".broken-"
                    + QString::number(QDateTime::currentSecsSinceEpoch()));
        return;
    }
    const QJsonObject root = doc.object();
    const QJsonObject saved = root.value("settings").toObject();
    for (auto it = saved.begin(); it != saved.end(); ++it)
        settings.insert(it.key(), it.value());
    const QJsonArray list = root.value("games").toArray();
    for (const auto &v : list)
        games.append(v.toObject());
}

bool Store::save() const
{
    QDir().mkpath(QFileInfo(configFile()).absolutePath());
    QJsonArray list;
    for (const QJsonObject &g : games)
        list.append(g);
    QSaveFile f(configFile());
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(QJsonObject{{"settings", settings}, {"games", list}}).toJson());
    if (!f.commit())
        return false;
    // The file holds the SteamGridDB key.
    return QFile::setPermissions(configFile(), QFile::ReadOwner | QFile::WriteOwner);
}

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
                       {"exe", info.absoluteFilePath()}};
}

QString Store::importArt(const QString &gameId, const QString &kind, const QString &source)
{
    if (source.isEmpty())
        return {};
    const QString dir = artDir(gameId);
    if (QFileInfo(source).absolutePath() == dir)
        return source; // already imported
    QDir().mkpath(dir);
    // A unique name means pixmap caches never show a stale image.
    const QString dest = QString("%1/%2-%3.%4").arg(dir, kind)
                             .arg(QDateTime::currentMSecsSinceEpoch())
                             .arg(QFileInfo(source).suffix().toLower());
    return QFile::copy(source, dest) ? dest : source;
}

namespace {

QString expand(QString path)
{
    path = path.trimmed();
    if (path == "~" || path.startsWith("~/"))
        path.replace(0, 1, QDir::homePath());
    return path;
}

// Per-game value if set, otherwise the global default.
QString pick(const QJsonObject &game, const QJsonObject &settings, const QString &key)
{
    const QString v = game.value(key).toString().trimmed();
    return v.isEmpty() ? settings.value(key).toString().trimmed() : v;
}

// Per-game values are "" (inherit), "on" or "off". Global values are booleans.
bool flag(const QJsonObject &game, const QJsonObject &settings, const QString &key)
{
    const QString v = game.value(key).toString();
    if (v == "on")
        return true;
    if (v == "off")
        return false;
    return settings.value(key).toBool();
}

// Accepts KEY=VALUE lines, with optional "export " and surrounding quotes.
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

// The command for a ROM: the game's own, else the one listed for its extension.
// "{rom}" marks where the file goes; without it the file is appended.
QStringList emulatorCommand(const QJsonObject &game, const QJsonObject &s, const QString &rom)
{
    QString line = game.value("emulator").toString().trimmed();
    if (line.isEmpty()) {
        const QString ext = QFileInfo(rom).suffix().toLower();
        const QStringList lines = s.value("emulators").toString().split('\n');
        for (const QString &l : lines) {
            const int eq = int(l.indexOf('='));
            if (eq > 0 && l.left(eq).trimmed().toLower() == ext)
                line = l.mid(eq + 1).trimmed();
        }
    }
    const QString system = Systems::of(game);
    if (line.isEmpty()) { // a line such as "ps2=pcsx2-qt" covers a whole system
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
        part = expand(part);
        part.replace("{rom}", rom);
    }
    if (!placed)
        cmd << rom;
    return cmd;
}

} // namespace

namespace Systems {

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
        {"other", "Other", ""}};
    return list;
}

QString label(const QString &id)
{
    for (const Info &s : all())
        if (id == s.id)
            return s.label;
    return id;
}

namespace {

// Extensions that belong to exactly one system.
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
        {"pce", "pce"}, {"a26", "atari"}};
    return map.value(ext);
}

bool isDiscImage(const QString &ext)
{
    static const QStringList list{"iso", "bin", "cue", "img", "chd", "mdf", "m3u", "rvz", "ciso"};
    return list.contains(ext);
}

// Looks for the markers each console writes into its discs.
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

// The data file named by a .cue sheet or .m3u playlist.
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

// Last resort: a parent folder named after the console, e.g. ~/roms/ps2/.
QString byFolder(const QString &path)
{
    static const QHash<QString, QString> aliases{
        {"psx", "ps1"}, {"playstation", "ps1"}, {"playstation2", "ps2"},
        {"gamecube", "gc"}, {"ngc", "gc"}, {"megadrive", "genesis"},
        {"mastersystem", "sms"}, {"gamegear", "gg"}, {"dc", "dreamcast"},
        {"famicom", "nes"}, {"superfamicom", "snes"}};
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

} // namespace

QString detect(const QString &romPath)
{
    QString path = expand(romPath);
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
    QString found = sniff(data); // compressed formats such as chd will not match
    if (found.isEmpty())
        found = byFolder(path);
    return found;
}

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

} // namespace Systems

QString Launcher::type(const QJsonObject &game)
{
    const QString t = game.value("type").toString();
    return t.isEmpty() ? QStringLiteral("windows") : t; // older libraries have no type
}

LaunchSpec Launcher::build(const QJsonObject &s, const QJsonObject &g)
{
    LaunchSpec spec;
    spec.env = QProcessEnvironment::systemEnvironment();
    auto &env = spec.env;

    const QString kind = type(g);
    const bool windows = kind == "windows";
    const QString exe = expand(g.value("exe").toString());
    spec.workDir = expand(g.value("workDir").toString());
    if (spec.workDir.isEmpty())
        spec.workDir = exe.contains('/') ? QFileInfo(exe).absolutePath() : QDir::homePath();

    // Steam starts the game itself, so wrappers and variables would not reach it.
    if (kind == "steam") {
        QStringList cmd = QProcess::splitCommand(s.value("steamCmd").toString());
        if (cmd.isEmpty())
            cmd << "steam";
        spec.program = expand(cmd.takeFirst());
        spec.args = cmd << "-applaunch" << g.value("appId").toString();
        return spec;
    }

    if (windows) {
        const QString proton = expand(pick(g, s, "protonPath"));
        if (!proton.isEmpty())
            env.insert("PROTONPATH", proton);

        QString prefix = expand(g.value("prefix").toString());
        const QString root = expand(s.value("prefixRoot").toString());
        if (prefix.isEmpty() && !root.isEmpty())
            prefix = root + "/" + g.value("id").toString();
        if (!prefix.isEmpty())
            env.insert("WINEPREFIX", prefix);

        const QString gameId = g.value("gameId").toString().trimmed();
        env.insert("GAMEID", gameId.isEmpty() ? QStringLiteral("umu-default") : gameId);
        const QString store = pick(g, s, "store");
        if (!store.isEmpty())
            env.insert("STORE", store);
        const QString verb = g.value("protonVerb").toString();
        if (!verb.isEmpty())
            env.insert("PROTON_VERB", verb);

        auto setIf = [&](const char *key, const char *var, const char *value) {
            if (flag(g, s, key))
                env.insert(var, value);
        };
        setIf("noRuntimeUpdate", "UMU_RUNTIME_UPDATE", "0");
        setIf("umuLog", "UMU_LOG", "1");
        setIf("noFixes", "PROTONFIXES_DISABLE", "1");
        setIf("protonLog", "PROTON_LOG", "1");
        setIf("noEsync", "PROTON_NO_ESYNC", "1");
        setIf("noFsync", "PROTON_NO_FSYNC", "1");
        setIf("wined3d", "PROTON_USE_WINED3D", "1");
        setIf("wayland", "PROTON_ENABLE_WAYLAND", "1");
    }

    // Global exports first so that per-game exports win.
    applyExports(env, s.value("env").toString());
    applyExports(env, g.value("env").toString());

    QStringList cmd;
    const bool gamescope = flag(g, s, "gamescope");
    const bool mangohud = flag(g, s, "mangohud");
    if (gamescope) {
        QString bin = expand(s.value("gamescopeBin").toString());
        cmd << (bin.isEmpty() ? QStringLiteral("gamescope") : bin) << gamescopeArgs(g, s) << "--";
    }

    // The mangohud command covers both Vulkan and OpenGL (WineD3D, many native games).
    // It goes after "--" so it applies to the game, not to gamescope.
    const QStringList wrapper = QProcess::splitCommand(pick(g, s, "wrapper"));
    if (mangohud && (wrapper.isEmpty() || QFileInfo(wrapper.first()).fileName() != "mangohud")) {
        if (!QStandardPaths::findExecutable("mangohud").isEmpty())
            cmd << "mangohud";
        else
            env.insert("MANGOHUD", "1");
    }
    if (flag(g, s, "gamemode"))
        cmd << "gamemoderun";
    cmd << wrapper;
    QStringList extra = QProcess::splitCommand(g.value("args").toString());
    if (windows) {
        const QString umu = expand(s.value("umuRun").toString());
        cmd << (umu.isEmpty() ? QStringLiteral("umu-run") : umu) << exe;
    } else {
        for (QString &a : extra)
            a = expand(a); // there is no shell to expand "~"
        if (kind == "rom") {
            const QStringList emulator = emulatorCommand(g, s, exe);
            if (emulator.isEmpty())
                return spec; // empty program: no emulator configured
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

bool Launcher::linkRuntime(const QString &runtimeDir, QString *error)
{
    const QString target = QDir::cleanPath(expand(runtimeDir));
    const QString base =
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/umu";
    const QString link = base + "/steamrt4";
    const QFileInfo current(link);

    if (runtimeDir.trimmed().isEmpty())
        return true; // leave whatever is there alone
    if (target == link)
        return true;
    if (!QFileInfo(target).isDir()) {
        *error = "steamrt4 folder does not exist: " + target;
        return false;
    }
    if (current.isSymLink()) {
        if (current.symLinkTarget() == target)
            return true;
        QFile::remove(link); // removes the link only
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

QString Launcher::describe(const LaunchSpec &spec)
{
    QStringList out;
    const QProcessEnvironment system = QProcessEnvironment::systemEnvironment();
    QStringList keys = spec.env.keys();
    keys.sort();
    for (const QString &k : keys)
        if (!system.contains(k) || system.value(k) != spec.env.value(k))
            out << k + "=" + spec.env.value(k);
    out << QString() << spec.program + " " + spec.args.join(' ');
    return out.join('\n');
}
