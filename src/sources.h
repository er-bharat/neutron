#pragma once
#include <QJsonObject>
#include <QList>
#include <QString>

class QWidget;

// Finding and creating entries that do not go through umu.
namespace Sources {
QList<QJsonObject> installedSteamGames();
QList<QJsonObject> installedLinuxGames(); // from .desktop files in the Game category
QJsonObject nativeProgram(const QString &path);
QJsonObject rom(const QString &path);
QJsonObject command(const QString &commandLine); // empty object if the line is empty

// Checklist dialog; returns the ticked entries.
QList<QJsonObject> pick(QWidget *parent, const QString &title, const QList<QJsonObject> &found);
}
