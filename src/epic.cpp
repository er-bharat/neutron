#include "epic.h"
#include "core.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QCoreApplication>
#include <QJsonDocument>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

namespace {

const char *kMissing =
    "Legendary was not found. On Arch it is in the AUR (yay -S legendary), or install it "
    "with pipx install legendary-gl. If it is installed somewhere else, type its full path "
    "in Settings, Epic Games, Legendary command, then press Save.";

// Program name or path to something that can actually be started
QString resolveProgram(const QString &program)
{
    if (program.contains('/')) {
        QString path = program;
        // A folder: use the Legendary binary inside it
        if (QFileInfo(path).isDir()) {
            const QStringList found = QDir(path).entryList({"legendary*"}, QDir::Files, QDir::Name);
            if (!found.isEmpty())
                path = QDir(path).filePath(found.first());
        }
        // A downloaded binary is often not marked executable
        const QFileInfo info(path);
        if (info.isFile() && !info.isExecutable())
            QFile::setPermissions(path, info.permissions() | QFileDevice::ExeOwner);
        return path;
    }
    const QString found = QStandardPaths::findExecutable(program);
    if (!found.isEmpty())
        return found;

    // A launcher started from a compositor often lacks ~/.local/bin (pip, pipx) in PATH
    const QString home = QDir::homePath();
    QStringList dirs{home + "/.local/bin", "/usr/local/bin", "/usr/bin", home + "/.cargo/bin",
                     home + "/bin"};
    if (program == "legendary")
        dirs << home + "/.config/heroic/tools/legendary"
             << home + "/.var/app/com.heroicgameslauncher.hgl/config/heroic/tools/legendary";
    const QString alternative = QStandardPaths::findExecutable(program, dirs);
    return alternative.isEmpty() ? program : alternative;
}

// Why Legendary could not be started
QString missing(const QJsonObject &settings)
{
    const QString program = Epic::command(settings).first();
    if (program.contains('/'))
        return QString("Could not run %1. Check the path in Settings, Epic Games, Legendary "
                       "program, then press Save.").arg(program);
    return kMissing;
}

// Last meaningful line of Legendary's output
QString lastLine(const QByteArray &out, const QByteArray &err)
{
    const QStringList lines = QString::fromUtf8(err + "\n" + out).split('\n', Qt::SkipEmptyParts);
    return lines.isEmpty() ? QString() : lines.last().trimmed();
}

// Run Legendary without blocking the interface. The process belongs to the application, not to
// the settings page, so closing the page while it runs is safe: when it ends, the callback is
// skipped if the page is gone.
void run(const QJsonObject &settings, const QStringList &args, QObject *context,
         std::function<void(bool started, int code, const QByteArray &out, const QByteArray &err)>
             done)
{
    QStringList cmd = Epic::command(settings);
    const QPointer<QObject> alive(context);
    auto *process = new QProcess(QCoreApplication::instance());
    process->setProgram(cmd.takeFirst());
    process->setArguments(cmd + args);
    QObject::connect(process, &QProcess::errorOccurred, process,
                     [process, done, alive](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart)
            return;
        if (alive)
            done(false, -1, {}, {});
        process->deleteLater();
    });
    QObject::connect(process, &QProcess::finished, process,
                     [process, done, alive](int code, QProcess::ExitStatus) {
        if (alive)
            done(true, code, process->readAllStandardOutput(), process->readAllStandardError());
        process->deleteLater();
    });
    process->start();
}

// Authorization code from what the user pasted
QString cleanCode(QString input)
{
    input = input.trimmed();
    static const QRegularExpression json("\"authorizationCode\"\\s*:\\s*\"([^\"]+)\"");
    const QRegularExpressionMatch m = json.match(input);
    if (m.hasMatch())
        return m.captured(1);
    input.remove('"');
    return input.trimmed();
}

}

QStringList Epic::command(const QJsonObject &settings)
{
    const QString whole = Launcher::expandHome(settings.value("legendaryCmd").toString().trimmed());
    if (!whole.isEmpty() && QFileInfo::exists(whole))
        return {resolveProgram(whole)};
    QStringList cmd = QProcess::splitCommand(settings.value("legendaryCmd").toString());
    if (cmd.isEmpty())
        cmd << "legendary";
    cmd[0] = resolveProgram(Launcher::expandHome(cmd.first()));
    return cmd;
}

// Name from Legendary's saved login (user.json), nothing is run and no network is used
QString Epic::cachedAccount()
{
    QString dir = qEnvironmentVariable("LEGENDARY_CONFIG_PATH");
    if (dir.isEmpty()) {
        const QString base = qEnvironmentVariable("XDG_CONFIG_HOME");
        dir = (base.isEmpty() ? QDir::homePath() + "/.config" : base) + "/legendary";
    }
    QFile file(dir + "/user.json");
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object().value("displayName").toString();
}

// Login state
void Epic::status(const QJsonObject &settings, QObject *context,
                  std::function<void(const QString &, const QString &)> done)
{
    const QString notFound = missing(settings);
    run(settings, {"status", "--json"}, context,
        [done, notFound](bool started, int code, const QByteArray &out, const QByteArray &err) {
        if (!started) {
            done({}, notFound);
            return;
        }
        const QJsonObject o = QJsonDocument::fromJson(out).object();
        if (code != 0 || o.isEmpty()) {
            done({}, lastLine(out, err));
            return;
        }
        const QString account = o.value("account").toString().trimmed();
        done(account.startsWith('<') ? QString() : account, {});
    });
}

// Log in
void Epic::login(const QJsonObject &settings, QObject *context, const QString &code,
                 std::function<void(bool, const QString &)> done)
{
    const QString clean = cleanCode(code);
    if (clean.isEmpty()) {
        done(false, "Paste the authorization code first.");
        return;
    }
    const QString notFound = missing(settings);
    run(settings, {"auth", "--code", clean}, context,
        [done, notFound](bool started, int exitCode, const QByteArray &out, const QByteArray &err) {
        if (!started)
            done(false, notFound);
        else
            done(exitCode == 0, lastLine(out, err));
    });
}

// Log out
void Epic::logout(const QJsonObject &settings, QObject *context,
                  std::function<void(bool, const QString &)> done)
{
    const QString notFound = missing(settings);
    run(settings, {"auth", "--delete"}, context,
        [done, notFound](bool started, int exitCode, const QByteArray &out, const QByteArray &err) {
        if (!started)
            done(false, notFound);
        else
            done(exitCode == 0, lastLine(out, err));
    });
}

// Installed games (read from Legendary's local list, no login needed)
QList<QJsonObject> Epic::installedGames(const QJsonObject &settings, QString *error)
{
    QStringList cmd = command(settings);
    QProcess process;
    process.setProgram(cmd.takeFirst());
    process.setArguments(cmd + QStringList{"list-installed", "--json"});
    process.start();
    if (!process.waitForStarted(5000)) {
        *error = missing(settings);
        return {};
    }
    if (!process.waitForFinished(20000) || process.exitCode() != 0) {
        *error = lastLine(process.readAllStandardOutput(), process.readAllStandardError());
        if (error->isEmpty())
            *error = "Legendary did not answer.";
        return {};
    }

    QList<QJsonObject> games;
    const QJsonArray list = QJsonDocument::fromJson(process.readAllStandardOutput()).array();
    for (const QJsonValue &value : list) {
        const QJsonObject o = value.toObject();
        const QString app = o.value("app_name").toString();
        if (app.isEmpty() || o.value("is_dlc").toBool())
            continue;
        const QString dir = o.value("install_path").toString();
        const QString exe = o.value("executable").toString();
        const QString path = exe.isEmpty() ? dir : dir + "/" + exe;
        const QString title = o.value("title").toString().isEmpty() ? app
                                                                    : o.value("title").toString();
        QJsonObject game = Store::newGame(path);
        game.insert("type", "epic");
        game.insert("name", title);
        game.insert("exe", path);
        game.insert("appId", app);
        game.insert("workDir", dir);
        games.append(game);
    }
    return games;
}
