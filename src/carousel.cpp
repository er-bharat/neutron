#include "carousel.h"
#include "core.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFontMetricsF>
#include <QImageReader>
#include <QKeyEvent>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QScreen>
#include <QThreadPool>
#include <QWheelEvent>
#include <cmath>
#include <functional>

namespace {
// Scale to fill the area, cropping the overflow (CSS "cover").
void drawCover(QPainter &p, const QRectF &area, const QPixmap &pm)
{
    if (pm.isNull() || area.isEmpty())
        return;
    const QSizeF src = area.size().scaled(pm.size(), Qt::KeepAspectRatio);
    const QRectF from(QPointF((pm.width() - src.width()) / 2, (pm.height() - src.height()) / 2),
                      src);
    p.drawPixmap(area, pm, from);
}

// Runs work on the thread pool and hands the image back on the GUI thread,
// unless the receiving widget has gone away.
void runAsync(QObject *context, std::function<QImage()> work,
              std::function<void(const QImage &)> done)
{
    QPointer<QObject> guard(context);
    QThreadPool::globalInstance()->start([guard, work, done] {
        const QImage image = work();
        QMetaObject::invokeMethod(qApp, [guard, done, image] {
            if (guard)
                done(image);
        }, Qt::QueuedConnection);
    });
}

// Worker thread: decode at the needed size. "crop" fills the size exactly,
// otherwise the image is fitted inside it.
QImage readScaled(const QString &path, const QSize &size, bool crop)
{
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize original = reader.size();
    const auto mode = crop ? Qt::KeepAspectRatioByExpanding : Qt::KeepAspectRatio;
    if (original.isValid()) {
        const QSize wanted = original.scaled(size, mode);
        if (wanted.width() < original.width())
            reader.setScaledSize(wanted);
    }
    QImage image = reader.read();
    if (image.isNull())
        return image;
    if (image.size() != image.size().scaled(size, mode))
        image = image.scaled(size, mode, Qt::SmoothTransformation);
    if (crop)
        image = image.copy((image.width() - size.width()) / 2,
                           (image.height() - size.height()) / 2, size.width(), size.height());
    return image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

// Worker thread: a ready-to-blit background, shading included.
QImage renderBackdrop(const QString &path, const QSize &size)
{
    QImage out(size, QImage::Format_RGB32);
    out.fill(QColor(14, 20, 27));
    QPainter p(&out);
    if (!path.isEmpty()) {
        const QImage hero = readScaled(path, size, true);
        if (!hero.isNull())
            p.drawImage(0, 0, hero);
    }
    QLinearGradient shade(0, 0, 0, size.height());
    shade.setColorAt(0.0, QColor(10, 14, 20, 150));
    shade.setColorAt(0.45, QColor(10, 14, 20, 70));
    shade.setColorAt(1.0, QColor(10, 14, 20, 240));
    p.fillRect(out.rect(), shade);
    p.end();
    return out;
}

// A bar of keycaps with labels, right-aligned to the given corner.
void drawKeyHints(QPainter &p, const QPointF &bottomRight, qreal maxWidth, int textSize)
{
    static const QList<QPair<QString, QString>> hints = {
        {"Enter", "Play"}, {"Menu", "Options"}, {"/", "Search"}, {"O", "Sort"}, {"Q E", "Category"}, {"A", "Add"},
        {"S", "Settings"}, {"F11", "Window"}, {"Ctrl+Q", "Quit"}};

    p.save();
    QFont keyFont = p.font();
    keyFont.setPixelSize(textSize);
    keyFont.setBold(true);
    QFont labelFont = keyFont;
    labelFont.setBold(false);
    const QFontMetricsF keys(keyFont), labels(labelFont);

    const qreal cap = textSize * 1.8, pad = textSize * 0.6;
    const qreal inner = textSize * 0.5, between = textSize * 1.5;
    auto capWidth = [&](const QString &k) {
        return qMax(cap, keys.horizontalAdvance(k) + 2 * pad);
    };

    qreal total = between * (hints.size() - 1) + 2 * between;
    for (const auto &h : hints)
        total += capWidth(h.first) + inner + labels.horizontalAdvance(h.second);

    // Shrink on narrow windows instead of running off the edge.
    p.translate(bottomRight);
    const qreal scale = qMin(1.0, maxWidth / total);
    p.scale(scale, scale);

    const QRectF bar(-total, -cap - 2 * pad, total, cap + 2 * pad);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(10, 14, 20, 180));
    p.drawRoundedRect(bar, bar.height() / 2, bar.height() / 2);

    qreal x = bar.left() + between;
    for (const auto &h : hints) {
        const QRectF key(x, bar.top() + pad, capWidth(h.first), cap);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(120, 135, 155)); // lower edge gives the cap some depth
        p.drawRoundedRect(key.translated(0, 2), 6, 6);
        p.setBrush(QColor(232, 238, 245));
        p.drawRoundedRect(key, 6, 6);
        p.setFont(keyFont);
        p.setPen(QColor(14, 20, 27));
        p.drawText(key, Qt::AlignCenter, h.first);

        x = key.right() + inner;
        const qreal w = labels.horizontalAdvance(h.second);
        p.setFont(labelFont);
        p.setPen(QColor(210, 220, 232));
        p.drawText(QRectF(x, key.top(), w + 2, cap), Qt::AlignLeft | Qt::AlignVCenter, h.second);
        x += w + between;
    }
    p.restore();
}
} // namespace

Backdrop::Backdrop(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    // Skip decoding backgrounds that are only scrolled past.
    m_delay.setSingleShot(true);
    m_delay.setInterval(120);
    connect(&m_delay, &QTimer::timeout, this, [this] { load(); });

    m_fade.setDuration(450);
    m_fade.setStartValue(0.0);
    m_fade.setEndValue(1.0);
    m_fade.setEasingCurve(QEasingCurve::InOutSine);
    connect(&m_fade, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_mix = v.toReal();
        update();
    });
}

void Backdrop::setImage(const QString &path)
{
    if (path == m_path)
        return;
    m_path = path;
    ++m_token;
    m_delay.start();
}

void Backdrop::load()
{
    const QSize target = size() * devicePixelRatioF();
    if (target.isEmpty())
        return;
    const quint64 token = ++m_token;
    const QString path = m_path;
    runAsync(this, [path, target] { return renderBackdrop(path, target); },
             [this, token](const QImage &image) {
        if (token == m_token)
            fadeTo(QPixmap::fromImage(image));
    });
}

void Backdrop::fadeTo(const QPixmap &next)
{
    // Freeze what is on screen now, so interrupting a fade never pops.
    if (!m_to.isNull() && m_mix < 1.0 && !m_from.isNull()) {
        QPixmap now = m_from.scaled(m_to.size());
        QPainter p(&now);
        p.setOpacity(m_mix);
        p.drawPixmap(now.rect(), m_to);
        p.end();
        m_from = now;
    } else {
        m_from = m_to;
    }
    m_to = next;
    m_fade.stop();
    m_mix = 0.0;
    m_fade.start();
}

void Backdrop::resizeEvent(QResizeEvent *)
{
    m_delay.start();
}

void Backdrop::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(14, 20, 27));
    if (!m_from.isNull() && m_mix < 1.0)
        p.drawPixmap(rect(), m_from);
    if (!m_to.isNull()) {
        p.setOpacity(m_mix);
        p.drawPixmap(rect(), m_to);
    }
}

Carousel::Carousel(QWidget *parent) : QWidget(parent), m_cache(256 * 1024)
{
    setFocusPolicy(Qt::StrongFocus);
    m_frame.setTimerType(Qt::PreciseTimer);
    connect(&m_frame, &QTimer::timeout, this, [this] { step(); });
    m_logoFade.setDuration(300);
    m_logoFade.setStartValue(0.0);
    m_logoFade.setEndValue(1.0);
    m_logoFade.setEasingCurve(QEasingCurve::OutCubic);
    connect(&m_logoFade, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_intro = v.toReal();
        update();
    });
}

void Carousel::startSlide()
{
    if (m_frame.isActive())
        return; // keep the current speed and just head for the new target
    const qreal hz = screen() ? screen()->refreshRate() : 60.0;
    m_clock.start();
    m_frame.start(qMax(4, int(1000.0 / qMax(30.0, hz))));
}

// Critically damped spring: no overshoot, and independent of the frame rate.
void Carousel::step()
{
    const qreal dt = qMin(0.05, m_clock.nsecsElapsed() / 1e9);
    m_clock.restart();
    const qreal omega = 18.0; // higher is snappier
    const qreal offset = m_pos - m_current;
    const qreal temp = (m_velocity + omega * offset) * dt;
    const qreal decay = std::exp(-omega * dt);
    m_velocity = (m_velocity - omega * temp) * decay;
    m_pos = m_current + (offset + temp) * decay;

    if (std::abs(m_pos - m_current) < 0.001 && std::abs(m_velocity) < 0.01) {
        m_pos = m_current;
        m_velocity = 0.0;
        m_frame.stop();
    }
    update();
}

void Carousel::setGames(const QList<QJsonObject> &games, int select)
{
    m_games = games;
    m_frame.stop(); // cached images stay: imported art has unique file names
    m_velocity = 0.0;
    m_current = games.isEmpty() ? 0 : qBound(0, select, int(games.size()) - 1);
    m_pos = m_current;
    m_logoFade.stop();
    m_logoFade.start();
    preload();
    if (onSelected)
        onSelected(games.isEmpty() ? -1 : m_current);
    update();
}

void Carousel::select(int index)
{
    if (m_games.isEmpty())
        return;
    index = qBound(0, index, int(m_games.size()) - 1);
    if (index == m_current)
        return;
    m_current = index;
    startSlide();
    preload();
    m_logoFade.stop();
    m_intro = 0.0;
    m_logoFade.start();
    if (onSelected)
        onSelected(index);
}

QSizeF Carousel::portraitSize() const
{
    const qreal h = height() * 0.34;
    return QSizeF(h * 600.0 / 900.0, h);
}

QSizeF Carousel::landscapeSize() const
{
    const qreal h = height() * 0.34;
    return QSizeF(h * 920.0 / 430.0, h);
}

QSizeF Carousel::logoSize() const
{
    return QSizeF(width() * 0.34, height() * 0.28);
}

QRectF Carousel::cardRect(int index) const
{
    const QSizeF portrait = portraitSize();
    const qreal extra = landscapeSize().width() - portrait.width();
    const qreal gap = portrait.height() * 0.05;
    const int lo = int(std::floor(m_pos));
    const qreal t = m_pos - lo; // share of the wide card moved from lo to lo + 1

    auto focus = [&](int i) { return qMax(0.0, 1.0 - std::abs(i - m_pos)); };
    auto leftOf = [&](int i) {
        qreal x = i * (portrait.width() + gap);
        if (i > lo)
            x += extra * (1.0 - t);
        if (i > lo + 1)
            x += extra * t;
        return x;
    };
    const qreal anchor = leftOf(lo) + (leftOf(lo + 1) - leftOf(lo)) * t;
    return QRectF(width() * 0.06 + leftOf(index) - anchor, height() * 0.48,
                  portrait.width() + extra * focus(index), portrait.height());
}

QPixmap Carousel::art(const QString &path, const QSizeF &size, bool crop)
{
    const QSize target = (size * devicePixelRatioF()).toSize();
    if (path.isEmpty() || target.isEmpty())
        return {};
    const QString key = QString("%1|%2x%3").arg(path).arg(target.width()).arg(target.height());
    if (const QPixmap *cached = m_cache.object(key))
        return *cached;
    if (!m_pending.contains(key)) {
        m_pending.insert(key);
        runAsync(this, [path, target, crop] { return readScaled(path, target, crop); },
                 [this, key](const QImage &image) {
            m_pending.remove(key);
            // A failed load is cached too, so it is not retried every frame.
            m_cache.insert(key, new QPixmap(QPixmap::fromImage(image)),
                           int(image.sizeInBytes() / 1024) + 1);
            update();
        });
    }
    return {};
}

// Load the neighbours before they scroll into view.
void Carousel::preload()
{
    const int last = qMin(int(m_games.size()) - 1, m_current + 8);
    for (int i = qMax(0, m_current - 3); i <= last; ++i) {
        const QJsonObject &g = m_games.at(i);
        const QString tall = g.value("portrait").toString();
        const QString wide = g.value("landscape").toString();
        art(tall.isEmpty() ? wide : tall, portraitSize(), true);
        art(wide.isEmpty() ? tall : wide, landscapeSize(), true);
        if (std::abs(i - m_current) <= 2)
            art(g.value("logo").toString(), logoSize(), false);
    }
}

void Carousel::resizeEvent(QResizeEvent *)
{
    m_cache.clear();
    preload();
}

void Carousel::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform
                     | QPainter::TextAntialiasing);
    const qreal margin = width() * 0.06;
    QFont font = p.font();

    if (m_games.isEmpty()) {
        font.setPixelSize(qMax(18, height() / 30));
        p.setFont(font);
        p.setPen(Qt::white);
        p.drawText(rect(), Qt::AlignCenter, emptyText);
        return;
    }

    const QJsonObject &game = m_games.at(m_current);
    const QString name = game.value("name").toString();

    // Logo (or title) slides in from the left when the selection changes.
    const QRectF logoArea(QPointF(margin - (1.0 - m_intro) * 60, height() * 0.14), logoSize());
    p.setOpacity(m_intro);
    const QString logoPath = game.value("logo").toString();
    const QPixmap logo = art(logoPath, logoSize(), false);
    if (!logo.isNull()) {
        const QSizeF s = QSizeF(logo.size()).scaled(logoArea.size(), Qt::KeepAspectRatio);
        p.drawPixmap(QRectF(QPointF(logoArea.left(), logoArea.bottom() - s.height()), s),
                     logo, QRectF(logo.rect()));
    } else if (logoPath.isEmpty()) {
        font.setPixelSize(qMax(24, height() / 16));
        font.setBold(true);
        p.setFont(font);
        p.setPen(Qt::white);
        p.drawText(logoArea, Qt::AlignLeft | Qt::AlignBottom | Qt::TextWordWrap, name);
    }
    p.setOpacity(1.0);

    font.setPixelSize(qMax(14, height() / 45));
    font.setBold(true);
    p.setFont(font);

    for (int i = 0; i < m_games.size(); ++i) {
        const QRectF r = cardRect(i);
        if (r.right() < 0)
            continue;
        if (r.left() > width())
            break;

        const QJsonObject &g = m_games.at(i);
        const qreal focus = qMax(0.0, 1.0 - std::abs(i - m_pos));
        QPainterPath clip;
        clip.addRoundedRect(r, 8, 8);
        p.save();
        p.setClipPath(clip);
        p.fillRect(r, QColor(35, 46, 60));

        const QString tallPath = g.value("portrait").toString();
        const QString widePath = g.value("landscape").toString();
        const QPixmap tall =
            art(tallPath.isEmpty() ? widePath : tallPath, portraitSize(), true);
        const QPixmap wide =
            art(widePath.isEmpty() ? tallPath : widePath, landscapeSize(), true);
        const QPixmap &first = tall.isNull() ? wide : tall;
        const QPixmap &second = wide.isNull() ? tall : wide;
        drawCover(p, r, first);
        p.setOpacity(focus); // cross-fade portrait to landscape
        drawCover(p, r, second);
        p.setOpacity(1.0);

        if (tallPath.isEmpty() && widePath.isEmpty()) {
            p.setPen(Qt::white);
            p.drawText(r.adjusted(10, 10, -10, -10), Qt::AlignCenter | Qt::TextWordWrap,
                       g.value("name").toString());
        }
        p.restore();

        if (i == m_current) {
            p.setPen(QPen(Qt::white, 3));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r.adjusted(-3, -3, 3, 3), 10, 10);
        }
    }

    const QRectF sel = cardRect(m_current);
    p.setPen(Qt::white);
    const qreal lineHeight = QFontMetricsF(font).height();
    const QRectF nameLine(margin, sel.bottom() + 10, width() - 2 * margin, lineHeight);
    p.drawText(nameLine, Qt::AlignLeft | Qt::AlignTop, name);

    const qint64 total = PlayTime::total(game);
    QString played = "Not played yet";
    if (total > 0)
        played = "Played " + PlayTime::format(total) + "   |   Last 3 days "
            + PlayTime::format(PlayTime::recent(game, QDateTime::currentSecsSinceEpoch()));
    QFont small = font;
    small.setBold(false);
    small.setPixelSize(qMax(12, height() / 55));
    p.setFont(small);
    p.setPen(QColor(180, 195, 212));
    p.drawText(nameLine.translated(0, lineHeight + 2), Qt::AlignLeft | Qt::AlignTop, played);
    p.setFont(font);
    drawKeyHints(p, QPointF(width() - margin, height() - 20), width() - 2 * margin,
                 qMax(12, height() / 60));
}

int Carousel::hit(const QPointF &p) const
{
    for (int i = 0; i < m_games.size(); ++i)
        if (cardRect(i).contains(p))
            return i;
    return -1;
}

void Carousel::openMenu(int index, QPoint globalPos)
{
    if (onMenu && index >= 0 && index < m_games.size())
        onMenu(index, globalPos);
}

void Carousel::keyPressEvent(QKeyEvent *e)
{
    const bool menuKey = e->key() == Qt::Key_Menu
        || (e->key() == Qt::Key_F10 && (e->modifiers() & Qt::ShiftModifier));
    if (menuKey) {
        if (!m_games.isEmpty())
            openMenu(m_current, mapToGlobal(cardRect(m_current).center().toPoint()));
        return;
    }
    switch (e->key()) {
    case Qt::Key_PageUp:
    case Qt::Key_Q: if (onCategory) onCategory(-1); break;
    case Qt::Key_PageDown:
    case Qt::Key_E: if (onCategory) onCategory(1); break;
    case Qt::Key_Up: if (onSystem) onSystem(-1); break;
    case Qt::Key_Down: if (onSystem) onSystem(1); break;
    case Qt::Key_Left: select(m_current - 1); break;
    case Qt::Key_Right: select(m_current + 1); break;
    case Qt::Key_Home: select(0); break;
    case Qt::Key_End: select(int(m_games.size()) - 1); break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (!m_games.isEmpty() && !e->isAutoRepeat() && onActivated)
            onActivated(m_current);
        break;
    case Qt::Key_A: if (onAdd) onAdd(); break;
    case Qt::Key_S: if (onSettings) onSettings(); break;
    case Qt::Key_O: if (onSort) onSort(); break;
    case Qt::Key_Slash: if (onSearch) onSearch(); break;
    default: QWidget::keyPressEvent(e);
    }
}

void Carousel::mousePressEvent(QMouseEvent *e)
{
    setFocus();
    const int i = hit(e->position());
    if (i < 0)
        return;
    select(i);
    if (e->button() == Qt::RightButton)
        openMenu(i, e->globalPosition().toPoint());
}

void Carousel::mouseDoubleClickEvent(QMouseEvent *e)
{
    // The first click already moved the row, so launch the selected card.
    if (e->button() == Qt::LeftButton && !m_games.isEmpty() && onActivated)
        onActivated(m_current);
}

void Carousel::wheelEvent(QWheelEvent *e)
{
    const int d = e->angleDelta().y() ? e->angleDelta().y() : e->angleDelta().x();
    m_wheel += d;
    const int notches = int(m_wheel / 120);
    if (notches) {
        m_wheel -= notches * 120;
        select(m_current - notches);
    }
}
