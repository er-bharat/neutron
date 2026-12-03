#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QQueue>
#include <QStringList>
#include <functional>

class QNetworkReply;

// Downloads artwork from SteamGridDB, one game at a time.
class ArtFetcher : public QObject {
public:
    struct Job {
        QString gameId;
        QString term;            // search text
        int sgdbId = 0;          // known match; 0 means take the first search result
        QStringList kinds;       // portrait, landscape, logo, hero
        bool overwrite = false;  // replace art the game already has
    };
    using Matches = QList<QPair<int, QString>>;

    explicit ArtFetcher(QObject *parent = nullptr);
    void setApiKey(const QString &key) { m_key = key.trimmed(); }
    bool hasKey() const { return !m_key.isEmpty(); }

    void search(const QString &term, std::function<void(Matches, QString error)> done);
    void enqueue(const Job &job);

    // kind -> saved file
    std::function<void(const Job &, const QString &kind, const QString &file)> onArt;
    std::function<void(const Job &, const QString &message)> onFinished;

private:
    void get(const QString &path, std::function<void(QJsonArray, QString error)> done);
    void next();
    void fetchKind(int index);
    void finish(const QString &message);

    QNetworkAccessManager m_net;
    QString m_key;
    QQueue<Job> m_queue;
    Job m_job;
    bool m_busy = false;
    int m_saved = 0;
    QString m_error;
};

// "Hollow.Knight_v1.5 (x64)" -> "Hollow Knight"
QString cleanTitle(QString name);
