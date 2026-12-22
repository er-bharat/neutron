#include "carousel.h"
#include "core.h"
#include "thumbs.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFontMetricsF>
#include <QImageReader>
#include <QKeyEvent>
#include <QConicalGradient>
#include <QLinearGradient>
#include <QRegion>
#include <QMouseEvent>
#include <QEasingCurve>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QScreen>
#include <QThreadPool>
#include <QWheelEvent>
#include <cmath>
#include <functional>

namespace {

// Crop-to-fill drawing
void drawCover(QPainter &p, const QRectF &area, const QPixmap &pm)
{
    if (pm.isNull() || area.isEmpty())
        return;
    const QSizeF src = area.size().scaled(pm.size(), Qt::KeepAspectRatio);
    const QRectF from(QPointF((pm.width() - src.width()) / 2, (pm.height() - src.height()) / 2),
                      src);
    p.drawPixmap(area, pm, from);
}

// Card artwork at a constant scale: only the visible window changes while a card
// resizes, so nothing is re-scaled (and nothing shimmers) during the slide.
void drawStable(QPainter &p, const QRectF &area, const QPixmap &pm, qreal dpr)
{
    if (pm.isNull() || area.isEmpty())
        return;
    const qreal scale = area.height() * dpr / pm.height();
    const qreal w = pm.width() * scale / dpr;
    const qreal x = std::round((area.center().x() - w / 2.0) * dpr) / dpr;
    p.drawPixmap(QRectF(x, area.top(), w, area.height()), pm, QRectF(pm.rect()));
}

// Shaded background rendering
QImage renderBackdrop(const QString &path, const QSize &size)
{
    QImage out(size, QImage::Format_RGB32);
    out.fill(QColor(14, 20, 27));
    QPainter p(&out);
    if (!path.isEmpty()) {
        const QImage hero = Thumbs::load(path, size, true);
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

// Keycap hint bar (anchored at its bottom center)
void drawKeyHints(QPainter &p, const QPointF &bottomCenter, qreal maxWidth, int textSize)
{
    static const QList<QPair<QString, QString>> hints = {
        {"Arrows", "Move"}, {"Enter", "Select"}, {"Space", "Options"}, {"Esc", "Back"}};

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

    p.translate(bottomCenter);
    const qreal scale = qMin(1.0, maxWidth / total);
    p.scale(scale, scale);

    const QRectF bar(-total / 2, -cap - 2 * pad, total, cap + 2 * pad);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(10, 14, 20, 180));
    p.drawRoundedRect(bar, bar.height() / 2, bar.height() / 2);

    qreal x = bar.left() + between;
    for (const auto &h : hints) {
        const QRectF key(x, bar.top() + pad, capWidth(h.first), cap);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(120, 135, 155));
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
}

// Background setup
Backdrop::Backdrop(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    m_delay.setSingleShot(true);
    m_delay.setInterval(120);
    connect(&m_delay, &QTimer::timeout, this, [this] { load(); });

    m_fade.setDuration(450);
    m_fade.setStartValue(0.0);
    m_fade.setEndValue(1.0);
    m_fade.setEasingCurve(QEasingCurve::InOutSine);
    connect(&m_fade, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_mix = v.toReal();
        if (m_mix >= 1.0) {
            m_from = QPixmap(); // fully faded in, the old picture is not needed any more
        } else if (m_mix - m_drawnMix < 1.0 / 16) {
            return; // a full-window blend per animation tick is costly: ~16 steps is plenty
        }
        m_drawnMix = m_mix;
        update();
    });
}

// Background change
void Backdrop::setImage(const QString &path)
{
    if (path == m_path)
        return;
    m_path = path;
    ++m_token;
    m_delay.start();
}

// Background loading
void Backdrop::load()
{
    const QSize target = size() * devicePixelRatioF();
    if (target.isEmpty())
        return;
    const quint64 token = ++m_token;
    const QString path = m_path;
    Thumbs::async(this, 0, [path, target] { return renderBackdrop(path, target); },
                  [this, token](const QImage &image) {
        if (token == m_token)
            fadeTo(QPixmap::fromImage(image));
    });
}

// Background cross-fade
void Backdrop::fadeTo(const QPixmap &next)
{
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
    m_drawnMix = 0.0;
    m_fade.start();
}

// Background resize
void Backdrop::resizeEvent(QResizeEvent *)
{
    m_delay.start();
}

// Background painting
void Backdrop::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    // The pictures are opaque and cover the window, so the fill is only needed when
    // nothing opaque is drawn first (saves a full-window pass per frame)
    const bool fading = m_mix < 1.0;
    const bool fromOpaque = fading && !m_from.isNull();
    const bool toOpaque = !m_to.isNull() && !fading;
    if (!fromOpaque && !toOpaque)
        p.fillRect(rect(), QColor(14, 20, 27));
    if (fromOpaque)
        p.drawPixmap(rect(), m_from);
    if (!m_to.isNull()) {
        p.setOpacity(m_mix);
        p.drawPixmap(rect(), m_to);
    }

    // Soft shadow along the left edge so the logo, tabs and cards stay readable on bright art
    p.setOpacity(1.0);
    QLinearGradient shade(0, 0, width() * 0.55, 0);
    shade.setColorAt(0.0, QColor(0, 0, 0, 150));
    shade.setColorAt(0.45, QColor(0, 0, 0, 70));
    shade.setColorAt(1.0, QColor(0, 0, 0, 0));
    p.fillRect(rect(), shade);
}

// Carousel setup
Carousel::Carousel(QWidget *parent) : QWidget(parent), m_cache(64 * 1024) // KB: 64 MB of artwork
{
    setFocusPolicy(Qt::StrongFocus);
    m_frame.setTimerType(Qt::PreciseTimer);
    connect(&m_frame, &QTimer::timeout, this, [this] { step(); });
    m_logoFade.setDuration(220);
    m_logoFade.setStartValue(0.0);
    m_logoFade.setEndValue(1.0);
    m_logoFade.setEasingCurve(QEasingCurve::OutCubic);
    connect(&m_logoFade, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_intro = v.toReal();
        update(logoRect());
    });

    // Shine across the selected card: holds while the slide settles, then sweeps once
    m_shineAnim.setDuration(950);
    m_shineAnim.setEasingCurve(QEasingCurve::Linear);
    m_shineAnim.setKeyValueAt(0.0, 0.0);
    m_shineAnim.setKeyValueAt(0.25, 0.0);
    m_shineAnim.setKeyValueAt(1.0, 1.0);
    connect(&m_shineAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_shine = v.toReal();
        if (!m_games.isEmpty())
            update(cardRect(m_current).toAlignedRect().adjusted(-6, -6, 6, 6));
    });
    // Rotating glow around the selected card (runs only while visible and in front)
    // One quick lap, repeated every 5 s. Between laps nothing runs at all (no timer ticks).
    m_glow.setDuration(1200);
    m_glow.setStartValue(0.0);
    m_glow.setEndValue(360.0);
    m_glow.setEasingCurve(QEasingCurve::InOutCubic);
    m_glowTimer.setInterval(5000);
    connect(&m_glowTimer, &QTimer::timeout, this, [this] { m_glow.start(); });
    connect(&m_glow, &QVariantAnimation::finished, this, [this] { updateRing(); });
    connect(&m_glow, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_glowAngle = v.toReal();
        // Safety net: never keep ticking while hidden, minimized or in the background
        if (!isVisible() || window()->isMinimized() || !window()->isActiveWindow()) {
            m_glowTimer.stop();
            m_glow.stop();
            updateRing();
            return;
        }
        if (m_games.isEmpty())
            return;
        // ~30 updates a second is plenty for a slow glow
        const qint64 now = m_glowClock.elapsed();
        if (now - m_lastGlowMs < 30)
            return;
        m_lastGlowMs = now;

        updateRing();
    });
    connect(&m_shineAnim, &QVariantAnimation::finished, this, [this] {
        m_shine = 1.0;
        update(cardStrip());
    });
}

// Glow runs only while the home screen is visible and its window is in front
void Carousel::updateGlow()
{
    const bool wanted = isVisible() && !window()->isMinimized() && window()->isActiveWindow();
    if (wanted && !m_glowTimer.isActive()) {
        m_glowClock.start();
        m_lastGlowMs = 0;
        m_glow.start(); // first lap straight away
        m_glowTimer.start();
    } else if (!wanted && m_glowTimer.isActive()) {
        m_glowTimer.stop();
        m_glow.stop();
        updateRing();
    }
}

// Repaint only the band around the selected card, not the card inside it
void Carousel::updateRing()
{
    if (m_games.isEmpty())
        return;
    const QRect card = cardRect(m_current).toAlignedRect();
    if (m_glow.state() == QAbstractAnimation::Running || (m_glowAngle > 0.0 && m_glowAngle < 360.0)) {
        update(card.adjusted(-16, -16, 16, 16)); // the card itself pulses during a lap
        return;
    }
    update(QRegion(card.adjusted(-16, -16, 16, 16)) - QRegion(card.adjusted(3, 3, -3, -3)));
}

// Activation events reach the top-level window, not its children, so watch the window itself
void Carousel::showEvent(QShowEvent *)
{
    if (!m_hintsStarted) {
        m_hintsStarted = true;
        QTimer::singleShot(10000, this, [this] {
            m_hintsOn = false;
            m_hints = QPixmap();
            update();
        });
    }
    if (window() != m_watched) {
        if (m_watched)
            m_watched->removeEventFilter(this);
        m_watched = window();
        m_watched->installEventFilter(this);
    }
    updateGlow();
}

bool Carousel::eventFilter(QObject *watched, QEvent *e)
{
    if (watched == m_watched) {
        switch (e->type()) {
        case QEvent::WindowActivate:
        case QEvent::WindowDeactivate:
        case QEvent::WindowStateChange:
        case QEvent::Show:
        case QEvent::Hide:
            // Let the window finish handling the event first, then look at its state
            QTimer::singleShot(0, this, [this] { updateGlow(); });
            break;
        default:
            break;
        }
    }
    return QWidget::eventFilter(watched, e);
}
void Carousel::hideEvent(QHideEvent *) { updateGlow(); }

void Carousel::changeEvent(QEvent *e)
{
    QWidget::changeEvent(e);
    if (e->type() == QEvent::ActivationChange || e->type() == QEvent::WindowStateChange)
        updateGlow();
}

// Slide start: restart the timed move from wherever the row currently is
void Carousel::startSlide()
{
    m_from = m_pos;
    m_clock.start();
    if (m_frame.isActive())
        return;
    const qreal hz = screen() ? screen()->refreshRate() : 60.0;
    m_frame.start(qMax(4, int(1000.0 / qMax(30.0, hz))));
}

// Timed slide frame: fixed duration, smooth ease-out, no overshoot
void Carousel::step()
{
    static constexpr qreal kSlideMs = 260.0;
    static const QEasingCurve curve(QEasingCurve::OutCubic);
    const qreal t = qMin(1.0, m_clock.nsecsElapsed() / 1e6 / kSlideMs);
    m_pos = m_from + (m_current - m_from) * curve.valueForProgress(t);
    if (t >= 1.0) {
        m_pos = m_current;
        m_frame.stop();
    }
    update(cardStrip());
}

// Card list update
void Carousel::setGames(const QList<QJsonObject> &games, int select)
{
    m_games = games;
    m_frame.stop();
    m_current = games.isEmpty() ? 0 : qBound(0, select, int(games.size()) - 1);
    m_pos = m_current;
    m_logoFade.stop();
    m_logoFade.start();
    preload();
    if (onSelected)
        onSelected(games.isEmpty() ? -1 : m_current);
    update();
}

// Card selection
void Carousel::select(int index)
{
    if (m_games.isEmpty())
        return;
    index = qBound(0, index, int(m_games.size()) - 1);
    if (index == m_current)
        return;
    m_current = index;
    update(); // name and play time change immediately; the slide itself repaints only the strip
    if (onMove)
        onMove();
    startSlide();
    preload();
    m_logoFade.stop();
    m_intro = 0.0;
    m_logoFade.start();
    m_shineAnim.stop();
    m_shine = 0.0;
    m_shineAnim.start();
    // Border lap right away on a new selection; the 5 s cycle restarts from here
    if (m_glowTimer.isActive()) {
        m_glow.stop();
        m_glow.start();
        m_glowTimer.start();
    }
    if (onSelected)
        onSelected(index);
}

// Highlighted card area
QRect Carousel::selectedCard() const
{
    return m_games.isEmpty() ? QRect(rect().center(), QSize(1, 1))
                             : cardRect(m_current).toRect();
}

// Highlighted card artwork
QPixmap Carousel::selectedImage()
{
    if (m_games.isEmpty())
        return {};
    const QJsonObject &g = m_games.at(m_current);
    const QString wide = g.value("landscape").toString();
    return art(wide.isEmpty() ? g.value("portrait").toString() : wide, landscapeSize(), true);
}

// Portrait card size
QSizeF Carousel::portraitSize() const
{
    const qreal h = height() * 0.26;
    return QSizeF(h * 600.0 / 900.0, h);
}

// Landscape card size
QSizeF Carousel::landscapeSize() const
{
    const qreal h = height() * 0.26;
    return QSizeF(h * 920.0 / 430.0, h);
}

// Logo area size
QSizeF Carousel::logoSize() const
{
    return QSizeF(width() * 0.28, height() * 0.22);
}

// Everything that moves during a slide: the cards, their selection ring, the name and
// play-time lines. Repainting only this band keeps the backdrop behind the logo and the key
// hints from being redrawn on every frame.
QRect Carousel::cardStrip() const
{
    const int top = int(height() * 0.60) - 8;
    const int bottom = int(height() * 0.60 + portraitSize().height() + height() * 0.12);
    return QRect(0, top, width(), bottom - top).intersected(rect());
}

// Logo band (the logo fade is the only thing animating there)
QPixmap Carousel::selectedLogo()
{
    if (m_current < 0 || m_current >= m_games.size())
        return QPixmap();
    return art(m_games.at(m_current).value("logo").toString(), logoSize(), false);
}

QRectF Carousel::logoBox() const
{
    return QRectF(QPointF(width() * 0.06, height() * 0.25), logoSize());
}

QRect Carousel::logoRect() const
{
    return QRectF(QPointF(width() * 0.06, height() * 0.25), logoSize())
        .toAlignedRect().adjusted(-2, -2, 2, 2);
}

// Key hint bar, rendered once per size instead of on every frame
const QPixmap &Carousel::keyHints(qreal maxWidth, int textSize)
{
    const qreal dpr = devicePixelRatioF();
    const QSize logical(int(std::ceil(maxWidth)), int(std::ceil(textSize * 3.0)) + 4);
    const QString key = QString("%1x%2@%3/%4").arg(logical.width()).arg(logical.height())
                            .arg(dpr).arg(textSize);
    if (key != m_hintsKey || m_hints.isNull()) {
        QPixmap pm((QSizeF(logical) * dpr).toSize());
        pm.setDevicePixelRatio(dpr);
        pm.fill(Qt::transparent);
        QPainter q(&pm);
        q.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
        q.setFont(font());
        drawKeyHints(q, QPointF(logical.width() / 2.0, logical.height() - 1), maxWidth, textSize);
        q.end();
        m_hints = pm;
        m_hintsKey = key;
    }
    return m_hints;
}

// Card position
QRectF Carousel::cardRect(int index) const
{
    const QSizeF portrait = portraitSize();
    const qreal extra = landscapeSize().width() - portrait.width();
    const qreal gap = portrait.height() * 0.05;
    const int lo = int(std::floor(m_pos));
    const qreal t = m_pos - lo;
    const qreal step = portrait.width() + gap;

    // Cards are laid out by cumulative width (the focused card is wider by `extra`).
    // The scroll anchor is purely linear in m_pos, so every card moves monotonically
    // while the focus widens/narrows - no cards drifting back and forth.
    auto leftOf = [&](int i) {
        qreal x = i * step;
        if (i > lo)
            x += extra * (1.0 - t);
        if (i > lo + 1)
            x += extra * t;
        return x;
    };
    const qreal focus = qMax(0.0, 1.0 - std::abs(index - m_pos));
    const qreal dpr = devicePixelRatioF();
    auto snap = [dpr](qreal v) { return std::round(v * dpr) / dpr; };
    const qreal left = width() * 0.06 + leftOf(index) - m_pos * step;
    const qreal right = left + portrait.width() + extra * focus;
    const qreal top = snap(height() * 0.60);
    return QRectF(QPointF(snap(left), top),
                  QPointF(snap(right), top + snap(portrait.height())));
}

// Cached artwork lookup
QPixmap Carousel::art(const QString &path, const QSizeF &size, bool crop, int priority)
{
    const QSize target = (size * devicePixelRatioF()).toSize();
    if (path.isEmpty() || target.isEmpty())
        return {};
    const QString key = QString("%1|%2x%3").arg(path).arg(target.width()).arg(target.height());
    if (const QPixmap *cached = m_cache.object(key))
        return *cached;
    if (!m_pending.contains(key)) {
        m_pending.insert(key);
        Thumbs::async(this, priority,
                      [path, target, crop] { return Thumbs::load(path, target, crop); },
                      [this, key](const QImage &image) {
            m_pending.remove(key);
            m_cache.insert(key, new QPixmap(QPixmap::fromImage(image)),
                           int(image.sizeInBytes() / 1024) + 1);
            update();
        });
    }
    return {};
}

// Neighbour artwork preload
void Carousel::preload()
{
    const int last = qMin(int(m_games.size()) - 1, m_current + 5);
    for (int i = qMax(0, m_current - 2); i <= last; ++i) {
        const QJsonObject &g = m_games.at(i);
        const QString tall = g.value("portrait").toString();
        const QString wide = g.value("landscape").toString();
        const int distance = std::abs(i - m_current); // nearest cards are decoded first
        art(tall.isEmpty() ? wide : tall, portraitSize(), true, distance);
        art(wide.isEmpty() ? tall : wide, landscapeSize(), true, distance);
        if (distance <= 2)
            art(g.value("logo").toString(), logoSize(), false, distance);
    }
}

// Carousel resize
void Carousel::resizeEvent(QResizeEvent *)
{
    m_cache.clear();
    m_gray.clear();
    m_hints = QPixmap();
    preload();
}

// Home screen painting
// Gray copy of artwork, for games whose file is gone
QPixmap Carousel::gray(const QPixmap &pm)
{
    if (pm.isNull())
        return pm;
    const auto found = m_gray.constFind(pm.cacheKey());
    if (found != m_gray.constEnd())
        return found.value();
    if (m_gray.size() > 16)
        m_gray.clear();
    QPixmap out = QPixmap::fromImage(pm.toImage().convertToFormat(QImage::Format_Grayscale8));
    out.setDevicePixelRatio(pm.devicePixelRatio());
    m_gray.insert(pm.cacheKey(), out);
    return out;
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

    const QRectF logoArea(QPointF(margin, height() * 0.25), logoSize());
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

    // Pulse: while the border arc travels round, the focused card dips in size and returns
    const bool lapping = m_glow.state() == QAbstractAnimation::Running;
    const qreal pulse = lapping ? std::sin(M_PI * qBound(0.0, m_glowAngle / 360.0, 1.0)) : 0.0;
    const qreal cardScale = 1.0 - 0.05 * pulse;
    auto pulsed = [cardScale](const QRectF &q) {
        const QPointF mid = q.center();
        const QSizeF s = q.size() * cardScale;
        return QRectF(QPointF(mid.x() - s.width() / 2.0, mid.y() - s.height() / 2.0), s);
    };

    for (int i = 0; i < m_games.size(); ++i) {
        QRectF r = cardRect(i);
        if (r.right() < 0)
            continue;
        if (r.left() > width())
            break;
        if (i == m_current)
            r = pulsed(r);

        const QJsonObject &g = m_games.at(i);
        const qreal focus = qMax(0.0, 1.0 - std::abs(i - m_pos));
        QPainterPath clip;
        clip.addRoundedRect(r, 8, 8);
        // Cards fade out progressively towards the right edge
        const qreal fadeFrom = width() * 0.45;
        const qreal x = qBound(0.0, (r.center().x() - fadeFrom) / (width() - fadeFrom), 1.0);
        const qreal fade = 1.0 - 0.85 * x * x * (3.0 - 2.0 * x); // smoothstep
        p.save();
        p.setClipPath(clip);
        p.setOpacity(fade);
        p.fillRect(r, QColor(35, 46, 60));

        const QString tallPath = g.value("portrait").toString();
        const QString widePath = g.value("landscape").toString();
        const QPixmap tall =
            art(tallPath.isEmpty() ? widePath : tallPath, portraitSize(), true);
        const QPixmap wide =
            art(widePath.isEmpty() ? tallPath : widePath, landscapeSize(), true);
        const bool gone = g.value("missing").toBool();
        const QPixmap first = gone ? gray(tall.isNull() ? wide : tall) : (tall.isNull() ? wide : tall);
        const QPixmap second = gone ? gray(wide.isNull() ? tall : wide) : (wide.isNull() ? tall : wide);
        const qreal dpr = devicePixelRatioF();
        if (focus < 1.0)
            drawStable(p, r, first, dpr);
        if (focus > 0.0) {
            p.setOpacity(fade * focus);
            drawStable(p, r, second, dpr);
            p.setOpacity(fade);
        }

        if (tallPath.isEmpty() && widePath.isEmpty()) {
            p.setPen(Qt::white);
            p.drawText(r.adjusted(10, 10, -10, -10), Qt::AlignCenter | Qt::TextWordWrap,
                       g.value("name").toString());
        }
        if (gone) {
            // Dim the card and mark it
            p.fillRect(r, QColor(20, 20, 24, 120));
            const qreal strip = QFontMetricsF(font).height() * 1.7;
            const QRectF badge(r.left(), r.bottom() - strip, r.width(), strip);
            p.fillRect(badge, QColor(0, 0, 0, 180));
            p.setPen(QColor(255, 200, 90));
            p.drawText(badge, Qt::AlignCenter, "File moved");
        }
        if (i == m_current && m_shine > 0.0 && m_shine < 1.0) {
            // Soft diagonal band of light travelling from the top left to the bottom right
            const qreal v = 1.0 - (1.0 - m_shine) * (1.0 - m_shine); // ease out
            const qreal half = 0.16;
            const qreal centre = -half + (1.0 + 2.0 * half) * v;
            const QPointF a = r.topLeft();
            const QPointF d = r.bottomRight() - a;
            QLinearGradient shine(a + d * (centre - half), a + d * (centre + half));
            shine.setColorAt(0.0, QColor(255, 255, 255, 0));
            shine.setColorAt(0.5, QColor(255, 255, 255, 95));
            shine.setColorAt(1.0, QColor(255, 255, 255, 0));
            p.fillRect(r, shine);
        }
        p.restore();
    }

    // Selection ring, drawn after all cards so neighbours never cover its glow: a white
    // base ring with a bright arc travelling round it. The arc spans two heights plus one
    // width of the border, fading out behind its head.
    const QRectF sel = cardRect(m_current);
    {
        const QRectF ring = pulsed(sel).adjusted(-3, -3, 3, 3);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Qt::white, 3));
        p.drawRoundedRect(ring, 10, 10);

        const qreal tail = qBound(0.1, (2.0 * ring.height() + ring.width())
                                           / (2.0 * ring.height() + 2.0 * ring.width()), 0.95);
        auto arc = [&](int peak) {
            QConicalGradient g(ring.center(), -m_glowAngle); // clockwise as the angle grows
            g.setColorAt(0.0, QColor(110, 200, 255, peak));
            g.setColorAt(tail * 0.4, QColor(40, 160, 255, peak * 6 / 10));
            g.setColorAt(tail, QColor(26, 159, 255, 0));
            g.setColorAt(1.0, QColor(26, 159, 255, 0));
            return g;
        };
        const struct { qreal width; int peak; } layers[] = {{16, 40}, {9, 90}, {3, 255}};
        // The arc is only there during a lap; the rest of the time just the plain ring shows
        for (const auto &layer : layers) {
            if (m_glow.state() != QAbstractAnimation::Running)
                break;
            p.setPen(QPen(QBrush(arc(layer.peak)), layer.width, Qt::SolidLine, Qt::FlatCap));
            p.drawRoundedRect(ring, 10, 10);
        }
    }
    p.setPen(Qt::white);
    const qreal lineHeight = QFontMetricsF(font).height();
    const QRectF nameLine(margin, sel.bottom() + 10, width() - 2 * margin, lineHeight);
    p.drawText(nameLine, Qt::AlignLeft | Qt::AlignTop,
               game.value("missing").toBool() ? name + "   (file moved or deleted)" : name);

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
    // Key hints: top center, shown for the first 10 seconds only
    if (m_hintsOn) {
        const qreal hintsWidth = width() - 2 * margin;
        const QPixmap &hints = keyHints(hintsWidth, qMax(12, height() / 60));
        p.drawPixmap(QPointF((width() - hints.width() / hints.devicePixelRatio()) / 2.0, 8),
                     hints);
    }
}

// Card under pointer
int Carousel::hit(const QPointF &p) const
{
    for (int i = 0; i < m_games.size(); ++i)
        if (cardRect(i).contains(p))
            return i;
    return -1;
}

// Card menu request
void Carousel::openMenu(int index, QPoint globalPos)
{
    Q_UNUSED(globalPos); // the menu always covers the right half of the card
    if (onMenu && index >= 0 && index < m_games.size()) {
        const QRect r = cardRect(index).toAlignedRect();
        const QRect half(r.center().x(), r.top(), r.width() - (r.center().x() - r.left()),
                         r.height());
        onMenu(index, QRect(mapToGlobal(half.topLeft()), half.size()));
    }
}

// Home screen keys: arrows, Enter (Esc is handled by the window)
void Carousel::keyPressEvent(QKeyEvent *e)
{
    const int key = e->key();
    const bool enter = key == Qt::Key_Return || key == Qt::Key_Enter;
    const bool arrow = key == Qt::Key_Left || key == Qt::Key_Right || key == Qt::Key_Up
        || key == Qt::Key_Down;
    const bool space = key == Qt::Key_Space;
    if ((arrow || ((enter || space) && !e->isAutoRepeat())) && onNavKey
        && onNavKey(enter ? Qt::Key_Return : key))
        return;
    switch (key) {
    case Qt::Key_Left: select(m_current - 1); break;
    case Qt::Key_Right: select(m_current + 1); break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (!m_games.isEmpty() && !e->isAutoRepeat() && onActivated)
            onActivated(m_current);
        break;
    case Qt::Key_Space:
        // Options menu of the selected game
        if (!m_games.isEmpty() && !e->isAutoRepeat())
            openMenu(m_current, mapToGlobal(cardRect(m_current).center().toPoint()));
        break;
    default: QWidget::keyPressEvent(e);
    }
}

// Mouse selection
void Carousel::mousePressEvent(QMouseEvent *e)
{
    setFocus();
    const int i = hit(e->position());
    if (i < 0)
        return;
    // Right click only opens the menu on the focused card; on any other card it just focuses
    // it, because the menu would otherwise open while the cards are still sliding
    const bool focused = i == m_current;
    select(i);
    if (e->button() == Qt::RightButton && focused)
        openMenu(i, e->globalPosition().toPoint());
}

// Double-click launch
void Carousel::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton && !m_games.isEmpty() && onActivated)
        onActivated(m_current);
}

// Wheel scrolling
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

// Transition setup
LaunchOverlay::LaunchOverlay(QWidget *parent) : QWidget(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    parent->installEventFilter(this);
    hide();

    m_zoom.setDuration(520);
    m_zoom.setEasingCurve(QEasingCurve::OutCubic);
    connect(&m_zoom, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_progress = v.toReal();
        update();
    });
    for (auto *a : {&m_artAnim, &m_logoAnim}) {
        a->setStartValue(0.0);
        a->setEndValue(1.0);
        a->setEasingCurve(QEasingCurve::OutCubic);
        a->setDuration(450);
    }
    connect(&m_artAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_artIn = v.toReal();
        update();
    });
    connect(&m_logoAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_logoIn = v.toReal();
        update();
    });
    connect(&m_zoom, &QVariantAnimation::finished, this, [this] {
        if (!m_closing) {
            m_spin.start(); // the wheel only turns once the logo has settled
            return;
        }
        m_spin.stop();
        hide();
        // Pictures are only needed while the overlay is shown
        ++m_token;
        m_art = QPixmap();
        m_logo = QPixmap();
        m_shot = QPixmap();
        if (onClosed)
            onClosed();
    });

    m_spin.setInterval(16);
    connect(&m_spin, &QTimer::timeout, this, [this] {
        const bool active = window()->isActiveWindow();
        // The game's own window taking focus means it has launched
        if (!m_launched && !m_closing && m_launchClock.elapsed() > 600 && !active)
            m_launched = true;
        if (m_launched) {
            m_wheelAlpha -= 0.08;
            if (m_wheelAlpha <= 0.0) {
                m_wheelAlpha = 0.0;
                m_spin.stop();
            }
            update(wheelArea());
            return;
        }
        // Not in front: no need to animate at full rate
        const int wanted = active ? 16 : 250;
        if (m_spin.interval() != wanted)
            m_spin.setInterval(wanted);
        if (!active)
            return;
        m_angle = std::fmod(m_angle + 6.0, 360.0);
        update(wheelArea());
    });
}

// Region taken by the loading wheel
QRect LaunchOverlay::wheelArea() const
{
    const qreal radius = qMax(18.0, height() / 28.0);
    const QPointF centre(width() / 2.0, height() * 5.0 / 6.0);
    return QRectF(centre.x() - radius, centre.y() - radius, 2 * radius, 2 * radius)
        .toAlignedRect().adjusted(-6, -6, 6, 6);
}

// Game is up: fade the loading wheel away
void LaunchOverlay::markLaunched()
{
    if (!isVisible() || m_closing)
        return;
    m_launched = true;
    if (!m_spin.isActive()) {
        m_wheelAlpha = 0.0;
        update();
    }
}

// Interface slides away, logo glides to the centre
void LaunchOverlay::start(const QPixmap &homeShot, const QPoint &shotOrigin,
                          const QRectF &logoFrom, const QPixmap &logoPreview,
                          const QString &artPath, const QString &logoPath, const QString &name)
{
    m_shot = homeShot;
    m_shotOrigin = shotOrigin;
    m_logoFrom = logoFrom;
    m_art = QPixmap();
    m_logo = logoPreview;
    m_name = name;
    m_closing = false;
    m_launched = false;
    m_wheelAlpha = 1.0;
    m_launchClock.start();
    m_progress = 0.0;
    m_artAnim.stop();
    m_logoAnim.stop();
    m_artIn = 0.0;
    // The carousel's own logo picture is used right away so nothing pops in
    m_logoPending = !logoPath.isEmpty() && m_logo.isNull();
    m_logoIn = m_logoPending ? 0.0 : 1.0;
    setGeometry(parentWidget()->rect());
    show();
    raise();
    setFocus();
    animateTo(1.0);

    const quint64 token = ++m_token;
    const QSize target = size() * devicePixelRatioF();
    if (target.isEmpty())
        return;
    // Only needed when the backdrop has no picture of its own
    if (!artPath.isEmpty()) {
        Thumbs::async(this, -1, [artPath, target] { return Thumbs::load(artPath, target, true); },
                      [this, token](const QImage &image) {
            if (token == m_token) {
                m_art = QPixmap::fromImage(image);
                m_artAnim.start();
            }
        });
    }
    if (!logoPath.isEmpty()) {
        const QSize logoBox(int(width() * 0.34 * devicePixelRatioF()),
                            int(height() * 0.28 * devicePixelRatioF()));
        Thumbs::async(this, -1,
                      [logoPath, logoBox] { return Thumbs::load(logoPath, logoBox, false); },
                      [this, token](const QImage &image) {
            if (token != m_token)
                return;
            const bool had = !m_logo.isNull();
            if (!image.isNull())
                m_logo = QPixmap::fromImage(image); // sharper copy, same shape
            m_logoPending = false;
            if (had || m_logo.isNull()) {
                m_logoIn = 1.0;
                update();
            } else {
                m_logoAnim.start();
            }
        });
    }
}

// Interface slides back in, logo returns to its place
void LaunchOverlay::finish(const QPixmap &homeShot, const QPoint &shotOrigin,
                           const QRectF &logoFrom, const QPixmap &logoPreview)
{
    if (!isVisible() || m_closing)
        return;
    if (!homeShot.isNull()) {
        m_shot = homeShot;
        m_shotOrigin = shotOrigin;
    }
    if (!logoFrom.isEmpty())
        m_logoFrom = logoFrom;
    if (m_logo.isNull() && !logoPreview.isNull())
        m_logo = logoPreview;
    m_closing = true;
    animateTo(0.0);
}

// Transition from the current position
void LaunchOverlay::animateTo(qreal target)
{
    m_zoom.stop();
    if (target < m_progress) {
        // Closing: shorter if cancelled mid-open
        m_zoom.setDuration(int(480 * qBound(0.5, m_progress, 1.0)));
        m_zoom.setEasingCurve(QEasingCurve::OutCubic);
    } else {
        m_zoom.setDuration(520);
        m_zoom.setEasingCurve(QEasingCurve::OutCubic);
    }
    m_zoom.setStartValue(m_progress);
    m_zoom.setEndValue(target);
    m_zoom.start();
}

// Follow window size
bool LaunchOverlay::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == parentWidget() && event->type() == QEvent::Resize)
        setGeometry(parentWidget()->rect());
    return QWidget::eventFilter(watched, event);
}

// Sliding interface, gliding logo and loading wheel
void LaunchOverlay::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const qreal t = m_progress;

    // Backdrop picture, only when the backdrop has none of its own
    if (!m_art.isNull() && m_artIn > 0.0) {
        p.setOpacity(m_artIn * t);
        drawCover(p, rect(), m_art);
        p.setOpacity(1.0);
    }
    // Slight dimming as the interface leaves, so the logo reads clearly
    p.fillRect(rect(), QColor(0, 0, 0, int(80 * t)));

    // The interface: everything above the logo slides up, everything below slides down
    const QRectF band = m_logoFrom.isEmpty() ? QRectF(0, height() * 0.4, width(), height() * 0.2)
                                             : m_logoFrom.adjusted(-4, -4, 4, 4);
    if (!m_shot.isNull()) {
        const QPointF origin(m_shotOrigin);
        const QRectF top(0, 0, width(), band.top());
        const QRectF bottom(0, band.bottom(), width(), height() - band.bottom());
        const qreal dyTop = -(top.height() + 2) * t;
        const qreal dyBottom = (bottom.height() + 2) * t;
        p.save();
        p.setClipRect(top.translated(0, dyTop));
        p.drawPixmap(origin + QPointF(0, dyTop), m_shot);
        p.restore();
        p.save();
        p.setClipRect(bottom.translated(0, dyBottom));
        p.drawPixmap(origin + QPointF(0, dyBottom), m_shot);
        p.restore();
    }

    // Logo: glides from its place in the carousel to the screen centre
    const QRectF box(width() / 2.0 - width() * 0.17, height() / 2.0 - height() * 0.14,
                     width() * 0.34, height() * 0.28);
    const QRectF start = m_logoFrom.isEmpty() ? box : m_logoFrom;
    if (!m_logo.isNull()) {
        const QSizeF px = QSizeF(m_logo.size()) / m_logo.devicePixelRatioF();
        const QSizeF s0 = px.scaled(start.size(), Qt::KeepAspectRatio);
        const QSizeF s1 = px.scaled(box.size(), Qt::KeepAspectRatio);
        const QRectF r0(QPointF(start.left(), start.bottom() - s0.height()), s0);
        const QRectF r1(QPointF(box.center().x() - s1.width() / 2.0,
                                box.center().y() - s1.height() / 2.0), s1);
        const QRectF r(r0.topLeft() + (r1.topLeft() - r0.topLeft()) * t,
                       r0.size() + (r1.size() - r0.size()) * t);
        p.setOpacity(m_logoIn);
        p.drawPixmap(r, m_logo, QRectF(m_logo.rect()));
        p.setOpacity(1.0);
    } else if (!m_name.isEmpty() && !m_logoPending) {
        // No logo picture: the game name makes the same trip
        QFont f = p.font();
        f.setBold(true);
        f.setPixelSize(qMax(24, height() / 16));
        p.setFont(f);
        p.setPen(Qt::white);
        const QRectF r(start.topLeft() + (box.topLeft() - start.topLeft()) * t,
                       start.size() + (box.size() - start.size()) * t);
        p.drawText(r, Qt::AlignHCenter | Qt::AlignVCenter | Qt::TextWordWrap, m_name);
    }

    // Loading wheel arrives once the logo is nearly in place
    if (m_closing || m_wheelAlpha <= 0.0 || t < 0.7)
        return;
    p.setOpacity(m_wheelAlpha * qBound(0.0, (t - 0.7) / 0.3, 1.0));
    const qreal radius = qMax(18.0, height() / 28.0);
    const QPointF centre(width() / 2.0, height() * 5.0 / 6.0);
    const QRectF wheel(centre.x() - radius, centre.y() - radius, 2 * radius, 2 * radius);
    p.setPen(QPen(QColor(255, 255, 255, 50), radius / 5));
    p.drawEllipse(wheel);
    p.setPen(QPen(Qt::white, radius / 5, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(wheel, int(-m_angle * 16), 100 * 16);
}

// Esc returns to the library
void LaunchOverlay::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape && onEscape)
        onEscape();
}
