#pragma once
#include <QJsonObject>
#include <QList>
#include <QString>

class QWidget;

// Non-umu game sources
namespace Sources {
QList<QJsonObject> installedSteamGames();
QList<QJsonObject> installedLinuxGames();
QJsonObject nativeProgram(const QString &path);
QJsonObject rom(const QString &path);
QJsonObject command(const QString &commandLine);

QList<QJsonObject> pick(QWidget *parent, const QString &title, const QList<QJsonObject> &found);
}
