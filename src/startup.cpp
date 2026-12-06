#include "startup.h"

#include <QEvent>
#include <QFileInfo>
#include <QPalette>
#include <QUrl>
#include <QVBoxLayout>

#ifdef HAVE_QTVIDEO
#include <QAudioOutput>
#include <QGraphicsOpacityEffect>
#include <QMediaPlayer>
#include <QPropertyAnimation>
#include <QVideoWidget>

struct StartupVideo::Impl {
    QMediaPlayer player;
    QAudioOutput audio;
    QVideoWidget *video = nullptr;
};

// Black overlay covering the whole window
StartupVideo::StartupVideo(QWidget *parent) : QWidget(parent), d(new Impl)
{
    setAutoFillBackground(true);
    QPalette palette = this->palette();
    palette.setColor(QPalette::Window, Qt::black);
    setPalette(palette);
    setFocusPolicy(Qt::NoFocus);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    d->video = new QVideoWidget(this);
    d->video->setFocusPolicy(Qt::NoFocus);
    layout->addWidget(d->video);
    d->player.setAudioOutput(&d->audio);
    d->player.setVideoOutput(d->video);

    connect(&d->player, &QMediaPlayer::mediaStatusChanged, this,
            [this](QMediaPlayer::MediaStatus status) {
                if (status == QMediaPlayer::EndOfMedia || status == QMediaPlayer::InvalidMedia)
                    skip();
            });
    connect(&d->player, &QMediaPlayer::errorOccurred, this, [this] { skip(); });

    parent->installEventFilter(this);
    setGeometry(parent->rect());
    hide();
}

StartupVideo::~StartupVideo()
{
    delete d;
}

bool StartupVideo::load(const QString &file, double volume)
{
    if (!QFileInfo::exists(file))
        return false;
    d->audio.setVolume(float(volume));
    d->player.setSource(QUrl::fromLocalFile(file));
    return true;
}

void StartupVideo::start()
{
    if (m_done)
        return;
    setGeometry(parentWidget()->rect());
    show();
    raise();
    d->player.play();
}

// Stop the video and fade the black cover away
void StartupVideo::skip()
{
    if (m_done)
        return;
    m_done = true;
    d->player.stop();
    d->video->hide();
    if (m_hold) {
        if (onFinished)
            onFinished();
        return;
    }
    auto *effect = new QGraphicsOpacityEffect(this);
    setGraphicsEffect(effect);
    auto *fade = new QPropertyAnimation(effect, "opacity", this);
    fade->setDuration(350);
    fade->setStartValue(1.0);
    fade->setEndValue(0.0);
    connect(fade, &QPropertyAnimation::finished, this, [this] {
        hide();
        if (onFinished)
            onFinished();
        deleteLater();
    });
    fade->start(QAbstractAnimation::DeleteWhenStopped);
}

#else // built without Qt Multimedia widgets

struct StartupVideo::Impl {};
StartupVideo::StartupVideo(QWidget *parent) : QWidget(parent), d(new Impl) { hide(); }
StartupVideo::~StartupVideo() { delete d; }
bool StartupVideo::load(const QString &, double) { return false; }
void StartupVideo::start() {}
void StartupVideo::skip() {}

#endif

// Follow the window size
bool StartupVideo::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == parentWidget() && event->type() == QEvent::Resize)
        setGeometry(parentWidget()->rect());
    return QWidget::eventFilter(watched, event);
}
