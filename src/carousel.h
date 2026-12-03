#pragma once
#include <QCache>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QPixmap>
#include <QSet>
#include <QTimer>
#include <QVariantAnimation>
#include <QWidget>
#include <functional>

// Full-window background that cross-fades between hero images.
// Images are decoded and scaled on a worker thread.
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
    quint64 m_token = 0; // discards results that are no longer wanted
    qreal m_mix = 1.0;
    QTimer m_delay;
    QVariantAnimation m_fade;
};

// Big Picture row: the selected card morphs from portrait to landscape.
class Carousel : public QWidget {
public:
    explicit Carousel(QWidget *parent = nullptr);
    void setGames(const QList<QJsonObject> &games, int select);
    int current() const { return m_current; }
    void select(int index);

    std::function<void(int)> onSelected;
    std::function<void(int)> onActivated;
    std::function<void(int, QPoint)> onMenu;
    std::function<void()> onAdd;
    std::function<void()> onSettings;
    std::function<void()> onSearch;
    std::function<void()> onSort;
    std::function<void(int)> onCategory; // -1 previous, +1 next
    std::function<void(int)> onSystem;
    QString emptyText; // shown when there are no cards

protected:
    void paintEvent(QPaintEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    QRectF cardRect(int index) const;
    int hit(const QPointF &p) const;
    void openMenu(int index, QPoint globalPos);
    // Returns the cached image, or a null pixmap while it loads in the background.
    QPixmap art(const QString &path, const QSizeF &size, bool crop);
    QSizeF portraitSize() const;
    QSizeF landscapeSize() const;
    QSizeF logoSize() const;
    void preload();
    void startSlide();
    void step();

    QList<QJsonObject> m_games;
    int m_current = 0;
    qreal m_pos = 0.0; // animated, fractional selection
    qreal m_velocity = 0.0;
    qreal m_intro = 1.0;
    qreal m_wheel = 0.0;
    QTimer m_frame;
    QElapsedTimer m_clock;
    QVariantAnimation m_logoFade;
    QCache<QString, QPixmap> m_cache; // cost in KiB
    QSet<QString> m_pending;
};
