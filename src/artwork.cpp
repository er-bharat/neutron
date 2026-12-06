#include "artwork.h"
#include "core.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUrl>

namespace {
const char *kApi = "https://www.steamgriddb.com/api/v2";

// Network request with timeout and user agent
QNetworkRequest request(const QUrl &url)
{
    QNetworkRequest r(url);
    r.setTransferTimeout(20000);
    r.setHeader(QNetworkRequest::UserAgentHeader, "neutron/0.2");
    return r;
}

// SteamGridDB query for one artwork kind
QString endpoint(const QString &kind, int id)
{
    const QString common = "&types=static&nsfw=false&humor=false";
    const QString both = "&mimes=image/png,image/jpeg" + common;
    const QString game = "/game/" + QString::number(id);
    if (kind == "portrait")
        return "/grids" + game + "?dimensions=600x900" + both;
    if (kind == "landscape")
        return "/grids" + game + "?dimensions=920x430,460x215" + both;
    if (kind == "hero")
        return "/heroes" + game + "?dimensions=1920x620,3840x1240" + both;
    return "/logos" + game + "?mimes=image/png" + common;
}
}

// Search title from a file name
QString cleanTitle(QString name)
{
    static const QRegularExpression brackets("[\\(\\[\\{].*?[\\)\\]\\}]");
    static const QRegularExpression version("\\bv\\d+(\\.\\d+)*\\b",
                                            QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression noise("\\b(x64|x86|win64|win32|shipping|dx11|dx12)\\b",
                                          QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression camel("(?<=[a-z])(?=[A-Z])");
    const QString original = name;
    name.remove(brackets);
    name.remove(version);
    name.replace('_', ' ').replace('.', ' ').replace('-', ' ');
    name.remove(noise);
    name.replace(camel, " ");
    name = name.simplified();
    return name.isEmpty() ? original : name;
}

// Downloader construction
ArtFetcher::ArtFetcher(QObject *parent) : QObject(parent) {}

// Authorized API call
void ArtFetcher::get(const QString &path, std::function<void(QJsonArray, QString)> done)
{
    QNetworkRequest r = request(QUrl(kApi + path));
    r.setRawHeader("Authorization", "Bearer " + m_key.toUtf8());
    r.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                   QNetworkRequest::SameOriginRedirectPolicy);
    QNetworkReply *reply = m_net.get(r);
    connect(reply, &QNetworkReply::finished, this, [reply, done] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonObject body = QJsonDocument::fromJson(reply->readAll()).object();
        QString error;
        if (status == 401 || status == 403)
            error = "SteamGridDB rejected the API key.";
        else if (reply->error() != QNetworkReply::NoError)
            error = reply->errorString();
        else if (!body.value("success").toBool())
            error = "Unexpected reply from SteamGridDB.";
        done(body.value("data").toArray(), error);
    });
}

// Game search
void ArtFetcher::search(const QString &term, std::function<void(Matches, QString)> done)
{
    const QString encoded = QString::fromLatin1(QUrl::toPercentEncoding(term));
    get("/search/autocomplete/" + encoded, [done](const QJsonArray &data, const QString &error) {
        Matches matches;
        for (const auto &v : data) {
            const QJsonObject o = v.toObject();
            matches.append({o.value("id").toInt(), o.value("name").toString()});
        }
        done(matches, error);
    });
}

// Job queueing
void ArtFetcher::enqueue(const Job &job)
{
    m_queue.enqueue(job);
    if (!m_busy)
        next();
}

// Next queued job
void ArtFetcher::next()
{
    if (m_queue.isEmpty()) {
        m_busy = false;
        return;
    }
    m_busy = true;
    m_job = m_queue.dequeue();
    m_saved = 0;
    m_error.clear();
    if (m_job.sgdbId > 0) {
        fetchKind(0);
        return;
    }
    search(m_job.term, [this](const Matches &matches, const QString &error) {
        if (!error.isEmpty())
            return finish(error);
        if (matches.isEmpty())
            return finish("No SteamGridDB match for \"" + m_job.term + "\".");
        m_job.sgdbId = matches.first().first;
        fetchKind(0);
    });
}

// Image download
void ArtFetcher::fetchKind(int index)
{
    if (index >= m_job.kinds.size())
        return finish(m_error);
    const QString kind = m_job.kinds.at(index);
    get(endpoint(kind, m_job.sgdbId),
        [this, index, kind](const QJsonArray &data, const QString &error) {
        if (!error.isEmpty())
            m_error = error;
        const QUrl url(data.isEmpty() ? QString()
                                      : data.first().toObject().value("url").toString());
        if (url.scheme() != "https")
            return fetchKind(index + 1);

        QNetworkReply *reply = m_net.get(request(url));
        connect(reply, &QNetworkReply::finished, this, [this, reply, index, kind, url] {
            reply->deleteLater();
            const QByteArray bytes = reply->readAll();
            if (reply->error() != QNetworkReply::NoError || QImage::fromData(bytes).isNull()) {
                m_error = "Could not download the " + kind + " image.";
            } else {
                const QString dir = Store::artDir(m_job.gameId);
                QDir().mkpath(dir);
                const QString file = QString("%1/%2-%3.%4").arg(dir, kind)
                                         .arg(QDateTime::currentMSecsSinceEpoch())
                                         .arg(QFileInfo(url.path()).suffix().toLower());
                QSaveFile out(file);
                if (out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size()
                    && out.commit()) {
                    Store::fitArt(file, kind); // keep only UI-sized pictures on disk
                    ++m_saved;
                    if (onArt)
                        onArt(m_job, kind, file);
                } else {
                    m_error = "Could not save " + file;
                }
            }
            fetchKind(index + 1);
        });
    });
}

// Job completion
void ArtFetcher::finish(const QString &message)
{
    if (onFinished)
        onFinished(m_job, !message.isEmpty() ? message
                       : QString("Downloaded %1 image(s) for %2.").arg(m_saved).arg(m_job.term));
    next();
}
