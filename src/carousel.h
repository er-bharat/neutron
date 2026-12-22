#pragma once
#include <QCache>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QPointer>
#include <QPixmap>
#include <QSet>
#include <QTimer>
#include <QVariantAnimation>
#include <QWidget>
#include <functional>

// Full-window cross-fading background
class Backdrop : public QWidget {
public:
    explicit Backdrop(QWidget *parent = nullptr);
    void setImage(const QString &path);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    void load();
    void fadeTo(const QPixmap &next);

    QPixmap m_from, m_to;
    QString m_path;
    quint64 m_token = 0;
    qreal m_mix = 1.0;
    qreal m_drawnMix = 1.0;
    QTimer m_delay;
    QVariantAnimation m_fade;
};

// Big Picture game row
class Carousel : public QWidget {
public:
    explicit Carousel(QWidget *parent = nullptr);
    void setGames(const QList<QJsonObject> &games, int select);
    int current() const { return m_current; }
    void select(int index);
    QRect selectedCard() const;
    QPixmap selectedLogo();
    QRectF logoBox() const; // where the logo sits, in carousel coordinates
    QPixmap selectedImage();

    std::function<void(int)> onSelected;
    std::function<void()> onMove;
    std::function<void(int)> onActivated;
    std::function<void(int, QRect)> onMenu; // game, right half of its card (global)
    // Arrow, Enter keys offered first to the window (toolbar and tab rows); true = handled
    std::function<bool(int)> onNavKey;
    QString emptyText;

protected:
    void paintEvent(QPaintEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    void changeEvent(QEvent *) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QRectF cardRect(int index) const;
    void updateGlow();
    void updateRing();
    QRect cardStrip() const;
    QRect logoRect() const;
    const QPixmap &keyHints(qreal maxWidth, int textSize);
    int hit(const QPointF &p) const;
    void openMenu(int index, QPoint globalPos);
    QPixmap art(const QString &path, const QSizeF &size, bool crop, int priority = 0);
    QSizeF portraitSize() const;
    QSizeF landscapeSize() const;
    QSizeF logoSize() const;
    void preload();
    void startSlide();
    void step();

    QList<QJsonObject> m_games;
    QHash<qint64, QPixmap> m_gray;
    QPixmap m_hints;
    bool m_hintsOn = true;
    bool m_hintsStarted = false;
    QString m_hintsKey;
    QPixmap gray(const QPixmap &pm);
    int m_current = 0;
    qreal m_pos = 0.0;
    qreal m_from = 0.0;
    qreal m_intro = 1.0;
    qreal m_wheel = 0.0;
    QTimer m_frame;
    QElapsedTimer m_clock;
    QVariantAnimation m_logoFade;
    QVariantAnimation m_shineAnim;
    qreal m_shine = 1.0; // 1 = idle
    QVariantAnimation m_glow;
    QTimer m_glowTimer;
    QPointer<QWidget> m_watched;
    qreal m_glowAngle = 0.0;
    QElapsedTimer m_glowClock;
    qint64 m_lastGlowMs = 0;
    QCache<QString, QPixmap> m_cache;
    QSet<QString> m_pending;
};

// Game launch and exit transition: the interface slides away, the logo glides to the
// centre and a spinner appears. The full-screen backdrop stays put underneath.
class LaunchOverlay : public QWidget {
public:
    explicit LaunchOverlay(QWidget *parent);
    // homeShot: picture of the interface, drawn at shotOrigin; logoFrom: where the logo sits in it
    void start(const QPixmap &homeShot, const QPoint &shotOrigin, const QRectF &logoFrom,
               const QPixmap &logoPreview, const QString &artPath, const QString &logoPath,
               const QString &name);
    void finish(const QPixmap &homeShot, const QPoint &shotOrigin, const QRectF &logoFrom,
                const QPixmap &logoPreview);
    void markLaunched();

    std::function<void()> onClosed;
    std::function<void()> onEscape;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *) override;
    void keyPressEvent(QKeyEvent *) override;

private:
    void animateTo(qreal target);
    QRect wheelArea() const;

    QPixmap m_shot;
    QPoint m_shotOrigin;
    QRectF m_logoFrom;
    QPixmap m_art, m_logo;
    QString m_name;
    qreal m_progress = 0.0;
    qreal m_angle = 0.0;
    bool m_closing = false;
    bool m_launched = false;
    qreal m_wheelAlpha = 1.0;
    QElapsedTimer m_launchClock;
    quint64 m_token = 0;
    QVariantAnimation m_zoom;
    QTimer m_spin;
    qreal m_artIn = 0.0;
    qreal m_logoIn = 0.0;
    bool m_logoPending = false;
    QVariantAnimation m_artAnim;
    QVariantAnimation m_logoAnim;
};
