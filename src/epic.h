#pragma once
#include <QJsonObject>
#include <QList>
#include <QString>

#include <functional>

class QObject;

// Epic Games through Legendary (https://github.com/derrod/legendary)
namespace Epic {

constexpr const char *kLoginUrl = "https://legendary.gl/epiclogin";

// Legendary command line from the settings (default: legendary)
QStringList command(const QJsonObject &settings);

// Account name saved by Legendary's last login, read from its config file without running
// anything; empty if there is none
QString cachedAccount();

// Account name through done(), empty when nobody is logged in; error is set when Legendary
// could not be run
void status(const QJsonObject &settings, QObject *context,
            std::function<void(const QString &account, const QString &error)> done);

// Log in with the code from the Epic login page (the whole page text is fine too)
void login(const QJsonObject &settings, QObject *context, const QString &code,
           std::function<void(bool ok, const QString &message)> done);

void logout(const QJsonObject &settings, QObject *context,
            std::function<void(bool ok, const QString &message)> done);

// Installed games as library entries; error is set when Legendary failed
QList<QJsonObject> installedGames(const QJsonObject &settings, QString *error);
}
