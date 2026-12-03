#include "sources.h"
#include "core.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QLabel>
#include <QListWidget>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <algorithm>

namespace {

QString readText(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

// First "key" "value" pair in Steam's VDF/ACF text.
QString vdfValue(const QString &text, const QString &key)
{
    const QRegularExpression re("\"" + key + "\"\\s+\"([^\"]*)\"");
    return re.match(text).captured(1);
}

// Joins arguments so that QProcess::splitCommand gives them back unchanged.
QString joinArgs(const QStringList &args)
{
    QStringList out;
    for (QString a : args) {
        a.replace("\"", "\"\"\"");
        out << (a.isEmpty() || a.contains(' ') ? "\"" + a + "\"" : a);
    }
    return out.join(' ');
}

void sortByName(QList<QJsonObject> &list)
{
    std::sort(list.begin(), list.end(), [](const QJsonObject &a, const QJsonObject &b) {
        return a.value("name").toString().localeAwareCompare(b.value("name").toString()) < 0;
    });
}

QJsonObject entry(const QString &type, const QString &name, const QString &exe)
{
    QJsonObject game = Store::newGame(exe);
    game.insert("type", type);
    game.insert("name", name);
    game.insert("exe", exe); // keep bare command names as typed
    return game;
}

} // namespace

QList<QJsonObject> Sources::installedSteamGames()
{
    const QString home = QDir::homePath();
    const QStringList roots{home + "/.steam/steam", home + "/.local/share/Steam",
                            home + "/.var/app/com.valvesoftware.Steam/.local/share/Steam"};
    QSet<QString> libraries;
    static const QRegularExpression pathLine("\"path\"\\s+\"([^\"]+)\"");
    for (const QString &root : roots) {
        if (!QFileInfo(root + "/steamapps").isDir())
            continue;
        libraries.insert(QFileInfo(root + "/steamapps").canonicalFilePath());
        auto it = pathLine.globalMatch(readText(root + "/steamapps/libraryfolders.vdf"));
        while (it.hasNext()) {
            const QString dir =
                QFileInfo(it.next().captured(1) + "/steamapps").canonicalFilePath();
            if (!dir.isEmpty())
                libraries.insert(dir);
        }
    }

    QList<QJsonObject> games;
    QSet<QString> seen;
    static const QRegularExpression tool("^(Proton|Steam Linux Runtime|Steamworks)");
    for (const QString &library : std::as_const(libraries)) {
        const QDir dir(library);
        const QStringList manifests = dir.entryList({"appmanifest_*.acf"}, QDir::Files);
        for (const QString &file : manifests) {
            const QString text = readText(dir.filePath(file));
            const QString id = vdfValue(text, "appid");
            const QString name = vdfValue(text, "name");
            if (id.isEmpty() || name.isEmpty() || seen.contains(id) || tool.match(name).hasMatch())
                continue;
            seen.insert(id);
            QJsonObject game = entry("steam", name, QString());
            game.insert("appId", id);
            games.append(game);
        }
    }
    sortByName(games);
    return games;
}

QList<QJsonObject> Sources::installedLinuxGames()
{
    QStringList dirs =
        QStandardPaths::standardLocations(QStandardPaths::ApplicationsLocation);
    dirs << "/var/lib/flatpak/exports/share/applications"
         << QDir::homePath() + "/.local/share/flatpak/exports/share/applications"
         << "/var/lib/snapd/desktop/applications";
    dirs.removeDuplicates();

    QList<QJsonObject> games;
    QSet<QString> seen; // earlier folders override later ones
    for (const QString &path : std::as_const(dirs)) {
        const QDir dir(path);
        const QStringList files = dir.entryList({"*.desktop"}, QDir::Files);
        for (const QString &file : files) {
            if (seen.contains(file))
                continue;
            seen.insert(file);

            QHash<QString, QString> keys;
            bool inEntry = false;
            const QStringList lines = readText(dir.filePath(file)).split('\n');
            for (const QString &line : lines) {
                if (line.startsWith('[')) {
                    inEntry = line.trimmed() == "[Desktop Entry]";
                    continue;
                }
                const int eq = int(line.indexOf('='));
                if (inEntry && eq > 0)
                    keys.insert(line.left(eq).trimmed(), line.mid(eq + 1).trimmed());
            }
            const QString exec = keys.value("Exec");
            if (!keys.value("Categories").split(';').contains("Game")
                || keys.value("NoDisplay") == "true" || keys.value("Hidden") == "true"
                || exec.contains("steam://"))
                continue;

            QStringList parts = QProcess::splitCommand(exec);
            // Drop field codes such as %U and flatpak's @@ markers.
            parts.erase(std::remove_if(parts.begin(), parts.end(), [](const QString &p) {
                return (p.size() == 2 && p.startsWith('%')) || p.startsWith("@@");
            }), parts.end());
            if (parts.isEmpty())
                continue;
            QJsonObject game = entry("native", keys.value("Name"), parts.takeFirst());
            game.insert("args", joinArgs(parts));
            game.insert("workDir", keys.value("Path"));
            games.append(game);
        }
    }
    sortByName(games);
    return games;
}

QJsonObject Sources::nativeProgram(const QString &path)
{
    return entry("native", QFileInfo(path).completeBaseName(), path);
}

QJsonObject Sources::rom(const QString &path)
{
    return entry("rom", QFileInfo(path).completeBaseName(), path);
}

QJsonObject Sources::command(const QString &commandLine)
{
    QStringList parts = QProcess::splitCommand(commandLine);
    if (parts.isEmpty())
        return {};
    const QString program = parts.takeFirst();
    // "fceux ~/Games/smb.nes" is better named after the file than the emulator.
    QString name = QFileInfo(program).completeBaseName();
    if (!parts.isEmpty() && parts.last().contains('/'))
        name = QFileInfo(parts.last()).completeBaseName();
    QJsonObject game = entry("native", name, program);
    game.insert("args", joinArgs(parts));
    return game;
}

QList<QJsonObject> Sources::pick(QWidget *parent, const QString &title,
                                 const QList<QJsonObject> &found)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    dialog.resize(600, 600);
    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel("Space ticks a game, Enter adds the ticked games."));
    auto *list = new QListWidget;
    for (const QJsonObject &game : found) {
        auto *item = new QListWidgetItem(game.value("name").toString(), list);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Unchecked);
    }
    list->setCurrentRow(0);
    layout->addWidget(list);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QPushButton *all = buttons->addButton("Tick all", QDialogButtonBox::ActionRole);
    all->setAutoDefault(false);
    layout->addWidget(buttons);
    QObject::connect(all, &QPushButton::clicked, list, [list] {
        for (int i = 0; i < list->count(); ++i)
            list->item(i)->setCheckState(Qt::Checked);
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    list->setFocus();

    QList<QJsonObject> chosen;
    if (dialog.exec() != QDialog::Accepted)
        return chosen;
    for (int i = 0; i < list->count(); ++i)
        if (list->item(i)->checkState() == Qt::Checked)
            chosen.append(found.at(i));
    return chosen;
}
