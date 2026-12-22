#include "mainwindow.h"
#include "epic.h"
#include "carousel.h"
#include "pages.h"
#include "startup.h"
#include "sources.h"

#include <QApplication>
#include <QCloseEvent>
#include <QCollator>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QLineEdit>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QScreen>
#include <QMessageBox>
#include <QAbstractButton>
#include <QPainter>
#include <QProcess>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QShortcut>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyle>
#include <functional>
#include <QVariantAnimation>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QTime>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <csignal>
#include <unistd.h>

namespace {
enum class Glyph { Sort, Search, Add, Settings, Power };

// Toolbar icons
QIcon glyphIcon(Glyph glyph)
{
    QPixmap pm(96, 96);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QPen pen(QColor(232, 238, 245), 9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.translate(48, 48);

    switch (glyph) {
    case Glyph::Sort:
        p.drawLine(-28, -22, 28, -22);
        p.drawLine(-28, 0, 12, 0);
        p.drawLine(-28, 22, -6, 22);
        break;
    case Glyph::Search:
        p.drawEllipse(QPointF(-7, -7), 22, 22);
        p.drawLine(10, 10, 29, 29);
        break;
    case Glyph::Add:
        p.drawLine(-28, 0, 28, 0);
        p.drawLine(0, -28, 0, 28);
        break;
    case Glyph::Settings:
        p.drawEllipse(QPointF(0, 0), 25, 25);
        p.drawEllipse(QPointF(0, 0), 9, 9);
        pen.setWidth(13);
        p.setPen(pen);
        for (int i = 0; i < 8; ++i) {
            p.drawLine(0, -29, 0, -37);
            p.rotate(45);
        }
        break;
    case Glyph::Power:
        p.drawArc(QRectF(-31, -28, 62, 62), 125 * 16, 290 * 16);
        p.drawLine(0, -37, 0, -3);
        break;
    }
    p.end();
    return QIcon(pm);
}

// Round toolbar button
QPushButton *iconButton(Glyph glyph, const QString &tip)
{
    auto *button = new QPushButton;
    button->setIcon(glyphIcon(glyph));
    button->setIconSize(QSize(26, 26));
    button->setFixedSize(52, 52);
    button->setToolTip(tip);
    button->setAccessibleName(tip);
    button->setCursor(Qt::PointingHandCursor);
    button->setFocusPolicy(Qt::NoFocus);
    button->setStyleSheet(
        "QPushButton { background: rgba(14,20,27,170); border: 2px solid transparent;"
        " border-radius: 26px; padding: 0; }"
        "QPushButton:hover { background: #1a9fff; border-color: #66c0ff; }"
        "QPushButton:pressed { background: #1478c4; }"
        "QPushButton[pad=\"true\"] { background: #1a9fff; border-color: #ffffff; }");
    return button;
}

// Entry category
QString categoryOf(const QJsonObject &game)
{
    const QString type = Launcher::type(game);
    if (type == "steam")
        return "steam";
    if (type == "epic")
        return "epic";
    if (type == "windows")
        return "umu";
    if (type == "rom" || !Systems::of(game).isEmpty())
        return "emu";
    return "linux";
}

// Category name
QString categoryLabel(const QString &id)
{
    if (id == "umu") return "UMU";
    if (id == "steam") return "Steam";
    if (id == "epic") return "Epic";
    if (id == "linux") return "Linux";
    if (id == "emu") return "Emulators";
    return "All";
}

// Category tab row
void fillTabs(QHBoxLayout *bar, const QStringList &ids, const QString &current,
              std::function<QString(const QString &)> label,
              std::function<void(const QString &)> choose)
{
    while (QLayoutItem *item = bar->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    for (const QString &id : ids) {
        auto *tab = new QPushButton(label(id));
        tab->setCheckable(true);
        tab->setChecked(id == current);
        tab->setFocusPolicy(Qt::NoFocus);
        tab->setCursor(Qt::PointingHandCursor);
        tab->setStyleSheet(
            "QPushButton { background: rgba(14,20,27,160); border: 2px solid transparent;"
            " border-radius: 17px; padding: 5px 18px; }"
            "QPushButton:hover { border-color: #66c0ff; }"
            "QPushButton:checked { background: #1a9fff; color: white; }"
            "QPushButton[pad=\"true\"] { border-color: #ffffff; background: #1478c4; }");
        QObject::connect(tab, &QPushButton::clicked, bar->parentWidget(),
                         [choose, id] { choose(id); });
        bar->addWidget(tab);
    }
    bar->addStretch();
}

// Sort options
const QList<QPair<QString, QString>> &sortModes()
{
    static const QList<QPair<QString, QString>> modes{
        {"name", "Name (A to Z)"}, {"nameDesc", "Name (Z to A)"},
        {"type", "Type"}, {"console", "Console"},
        {"added", "Recently added"}, {"played", "Recently played"},
        {"most", "Most played (all time)"}, {"most3", "Most played (last 3 days)"}};
    return modes;
}
}

// Home screen construction
// Status message that slides in from the right, stays a few seconds, then slides away
class Toast : public QLabel {
public:
    explicit Toast(QWidget *parent) : QLabel(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAlignment(Qt::AlignCenter);
        setWordWrap(true);
        setStyleSheet("background: rgba(20, 24, 30, 230); color: white;"
                      "border: 1px solid rgba(255, 255, 255, 40); border-radius: 18px;"
                      "padding: 8px 22px; font-size: 15px;");
        hide();
        parent->installEventFilter(this);
        connect(&m_slide, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
            m_t = v.toReal();
            place();
        });
        connect(&m_slide, &QVariantAnimation::finished, this, [this] {
            if (m_out) {
                hide();
                QLabel::clear();
            }
        });
        m_timer.setSingleShot(true);
        m_timer.setInterval(4500);
        connect(&m_timer, &QTimer::timeout, this, [this] { slide(false); });
    }

    // Same names as QLabel, so callers need no changes
    void setText(const QString &text)
    {
        if (text.isEmpty()) {
            clear();
            return;
        }
        QLabel::setText(text);
        m_timer.start();
        if (!isVisible() || m_out)
            slide(true);
        else
            place();
        raise();
    }
    void clear()
    {
        if (isVisible() && !m_out) {
            m_timer.stop();
            slide(false);
        }
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == parentWidget() && event->type() == QEvent::Resize && isVisible())
            place();
        return QLabel::eventFilter(watched, event);
    }

private:
    void slide(bool in)
    {
        m_out = !in;
        m_slide.stop();
        if (in) {
            place();
            show();
            raise();
        }
        m_slide.setEasingCurve(in ? QEasingCurve::OutBack : QEasingCurve::InCubic);
        m_slide.setDuration(in ? 420 : 260);
        m_slide.setStartValue(m_t);
        m_slide.setEndValue(in ? 1.0 : 0.0);
        m_slide.start();
    }
    void place()
    {
        const QWidget *host = parentWidget();
        setMaximumWidth(int(host->width() * 0.4));
        adjustSize();
        // Slides in from the right edge and rests at the bottom right
        const int rest = host->width() - width() - 40;
        const int hidden = host->width() + 4;
        move(int(hidden + (rest - hidden) * m_t), host->height() - height() - 28);
    }

    QVariantAnimation m_slide;
    QTimer m_timer;
    qreal m_t = 0.0;
    bool m_out = true;
};

MainWindow::MainWindow()
{
    setWindowTitle("umu Big Picture");
    resize(1280, 720);
    m_store.load();
    m_sounds = new Sounds(this);
    m_sounds->configure(m_store.settings);

    m_backdrop = new Backdrop;
    m_status = new Toast(m_backdrop);
    setCentralWidget(m_backdrop);
    auto *outer = new QVBoxLayout(m_backdrop);
    outer->setContentsMargins(0, 0, 0, 0);
    m_stack = new QStackedWidget;
    outer->addWidget(m_stack);

    m_home = new QWidget;
    auto *layout = new QVBoxLayout(m_home);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(40, 24, 40, 0);
    auto *clock = new QLabel(QTime::currentTime().toString("HH:mm"));
    clock->setStyleSheet("font-weight: bold; font-size: 26px;");
    auto *search = iconButton(Glyph::Search, "Search");
    auto *add = iconButton(Glyph::Add, "Add games");
    auto *settings = iconButton(Glyph::Settings, "Settings");
    auto *quit = iconButton(Glyph::Power, "Power");
    bar->setSpacing(14);
    m_search = new QLineEdit;
    m_search->setPlaceholderText("Search games");
    m_search->setClearButtonEnabled(true);
    m_search->setFixedHeight(52);
    m_search->setStyleSheet(
        "QLineEdit { background: rgba(14,20,27,220); border: 2px solid #1a9fff;"
        " border-radius: 26px; padding: 0 18px; }");
    m_search->hide();
    m_search->installEventFilter(this);
    bar->addWidget(m_search);
    bar->addWidget(search);
    m_sortButton = iconButton(Glyph::Sort, "Sort");
    bar->addWidget(m_sortButton);
    connect(m_sortButton, &QPushButton::clicked, this, [this] { openSortMenu(); });
    for (QPushButton *b : {add, settings, quit})
        bar->addWidget(b);
    bar->addWidget(clock);
    layout->addLayout(bar);
    for (QHBoxLayout **row : {&m_categoryBar, &m_systemBar}) {
        const bool top = row == &m_categoryBar;
        auto *holder = new QWidget;
        holder->setFixedHeight(top ? 52 : 42);
        *row = new QHBoxLayout(holder);
        (*row)->setContentsMargins(top ? 0 : 40, top ? 0 : 4, top ? 0 : 40, 0);
        (*row)->setSpacing(8);
        if (top)
            bar->insertWidget(0, holder, 1); // category tabs: top left, level with the toolbar
        else
            layout->addWidget(holder);
    }
    m_carousel = new Carousel;
    layout->addWidget(m_carousel, 1);
    m_stack->addWidget(m_home);

    m_searchSlide = new QVariantAnimation(this);
    m_searchSlide->setDuration(220);
    m_searchSlide->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_searchSlide, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &v) { m_search->setFixedWidth(v.toInt()); });
    connect(m_searchSlide, &QVariantAnimation::finished, this, [this] {
        if (m_searchSlide->endValue().toInt() == 0)
            m_search->hide();
    });
    connect(search, &QPushButton::clicked, this, [this] {
        const bool open = m_search->isVisible() && m_searchSlide->endValue().toInt() > 0;
        open ? closeSearch() : openSearch();
    });
    // Filter after a short pause in typing, not after every keystroke
    auto *searchDelay = new QTimer(this);
    searchDelay->setSingleShot(true);
    searchDelay->setInterval(90);
    connect(searchDelay, &QTimer::timeout, this, [this] { refresh(selectedIndex()); });
    connect(m_search, &QLineEdit::textChanged, searchDelay, qOverload<>(&QTimer::start));
    connect(m_search, &QLineEdit::returnPressed, this, [this] { m_carousel->setFocus(); });
    m_carousel->onNavKey = [this](int key) { return navKey(key); };

    auto *esc = new QShortcut(QKeySequence(Qt::Key_Escape), m_home);
    esc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(esc, &QShortcut::activated, this, [this] { escapePressed(); });

    // The clock only changes once a minute, so wake up exactly then
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, clock, [clock, timer] {
        const QTime now = QTime::currentTime();
        clock->setText(now.toString("HH:mm"));
        timer->start((60 - now.second()) * 1000 - now.msec() + 50);
    });
    timer->start(0);

    connect(add, &QPushButton::clicked, this, [this] { addGames(); });
    connect(settings, &QPushButton::clicked, this, [this] { openSettings(); });
    connect(quit, &QPushButton::clicked, this, [this, quit] { openPowerMenu(quit); });
    m_toolButtons = {search, m_sortButton, add, settings, quit};

    // Controller: events are queued so menus opened from a press get their own event loop
    m_carousel->onMove = [this] { m_sounds->play(Sounds::Click); };
    qApp->installEventFilter(this);

    // Startup animation (the startup sound plays with it only if the user chose that)
    const QString video = m_store.settings.value("startupVideo").toString().trimmed();
    if (!video.isEmpty()) {
        auto *intro = new StartupVideo(this);
        if (intro->load(video, m_sounds->volume())) {
            m_startup = intro;
            intro->onFinished = [this] {
                m_startup = nullptr;
                m_carousel->setFocus();
            };
            QTimer::singleShot(150, intro, [intro] { intro->start(); });
        } else {
            delete intro;
        }
    }
    if (!m_startup || m_store.settings.value("videoWithSound").toBool())
        QTimer::singleShot(250, this, [this] { m_sounds->play(Sounds::Start); });

    m_pad = new Gamepad(this);
    m_pad->onPressed = [this](PadButton button) {
        QTimer::singleShot(0, this, [this, button] { padPressed(button); });
    };
    m_carousel->onActivated = [this](int i) { play(m_visible.at(i)); };
    m_carousel->onMenu = [this](int i, QRect area) { showMenu(m_visible.at(i), area); };
    m_carousel->onSelected = [this](int i) {
        m_backdrop->setImage(
            i < 0 ? QString() : m_store.games.at(m_visible.at(i)).value("hero").toString());
    };

    m_overlay = new LaunchOverlay(m_backdrop);
    m_overlay->onClosed = [this] {
        m_stack->show();
        m_carousel->setFocus();
    };
    m_overlay->onEscape = [this] { closeOverlay(); };

    m_playTimer.setInterval(5000);
    connect(&m_playTimer, &QTimer::timeout, this, [this] { trackingTick(); });

    m_art.setApiKey(m_store.settings.value("sgdbKey").toString());
    m_art.onArt = [this](const ArtFetcher::Job &job, const QString &kind, const QString &file) {
        applyArt(job, kind, file);
    };
    m_art.onFinished = [this](const ArtFetcher::Job &, const QString &message) {
        m_status->setText(message);
    };

    detectSystems();
    refresh(-1);
    m_carousel->setFocus();
}

// Running game check
bool MainWindow::running() const
{
    // Epic games: Legendary exits after starting the game, which is then followed by its folder
    return (m_process && m_process->state() != QProcess::NotRunning)
        || (!m_playId.isEmpty() && !m_playDir.isEmpty());
}

// Filtered and sorted list
void MainWindow::refresh(int select)
{
    buildTabs();
    const QString term = m_search->text().trimmed();
    const int previous = m_carousel->current();
    m_visible.clear();
    for (int i = 0; i < m_store.games.size(); ++i) {
        const QJsonObject &game = m_store.games.at(i);
        if ((!m_category.isEmpty() && categoryOf(game) != m_category)
            || (!m_system.isEmpty() && Systems::of(game) != m_system)
            || !game.value("name").toString().contains(term, Qt::CaseInsensitive))
            continue;
        m_visible.append(i);
    }
    sortVisible();

    if (!m_missingReady)
        updateMissing();
    QList<QJsonObject> shown;
    for (int i : std::as_const(m_visible)) {
        QJsonObject game = m_store.games.at(i);
        if (m_missing.contains(game.value("id").toString()))
            game.insert("missing", true);
        shown.append(game);
    }
    int position = int(m_visible.indexOf(select));
    if (position < 0)
        position = select < 0 ? 0 : qMin(previous, qMax(0, int(shown.size()) - 1));
    m_carousel->emptyText = m_store.games.isEmpty()
        ? QStringLiteral("No games yet.\nPress A to add games.")
        : "No games match \"" + term + "\".\nPress Esc to clear the search.";
    m_carousel->setGames(shown, position);
}

// Console detection for new entries
void MainWindow::detectSystems()
{
    bool changed = false;
    for (QJsonObject &game : m_store.games) {
        if (game.contains("detected"))
            continue;
        const QString rom = Systems::romPath(game);
        if (!rom.isEmpty() && !QFileInfo::exists(Launcher::expandHome(rom)))
            continue;
        game.insert("detected", rom.isEmpty() ? QString() : Systems::detect(rom));
        changed = true;
    }
    if (changed)
        persist();
}

// Category and console tabs
void MainWindow::buildTabs()
{
    QStringList categories, systems;
    for (const QJsonObject &game : std::as_const(m_store.games)) {
        categories << categoryOf(game);
        if (categoryOf(game) == "emu")
            systems << Systems::of(game);
    }
    m_categories = QStringList{""};
    for (const char *id : {"umu", "steam", "epic", "linux", "emu"})
        if (categories.contains(id))
            m_categories << id;
    if (!m_categories.contains(m_category))
        m_category.clear();

    m_systems.clear();
    if (m_category == "emu") {
        m_systems << "";
        for (const Systems::Info &s : Systems::all())
            if (systems.contains(s.id))
                m_systems << s.id;
    }
    if (!m_systems.contains(m_system))
        m_system.clear();

    fillTabs(m_categoryBar, m_categories, m_category, categoryLabel, [this](const QString &id) {
        m_category = id;
        m_system.clear();
        refresh(-1);
    });
    fillTabs(m_systemBar, m_systems, m_system,
             [](const QString &id) { return id.isEmpty() ? QString("All consoles")
                                                         : Systems::label(id); },
             [this](const QString &id) {
        m_system = id;
        refresh(-1);
    });
    applyNavFocus(); // the tab buttons were just recreated
}

// Sorting
void MainWindow::sortVisible()
{
    const QString mode = m_store.settings.value("sort").toString("name");
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);

    auto typeRank = [](const QJsonObject &g) {
        return QStringList{"umu", "steam", "epic", "linux", "emu"}.indexOf(categoryOf(g));
    };
    auto consoleRank = [](const QJsonObject &g) {
        const QString id = Systems::of(g);
        const auto &all = Systems::all();
        for (int i = 0; i < all.size(); ++i)
            if (id == all.at(i).id)
                return i;
        return int(all.size());
    };

    const qint64 now = QDateTime::currentSecsSinceEpoch();
    std::stable_sort(m_visible.begin(), m_visible.end(), [&](int a, int b) {
        const QJsonObject &x = m_store.games.at(a);
        const QJsonObject &y = m_store.games.at(b);
        const int byName =
            collator.compare(x.value("name").toString(), y.value("name").toString());
        if (mode == "nameDesc")
            return byName > 0;
        if (mode == "added")
            return a > b;
        if (mode == "most" || mode == "most3") {
            const bool all = mode == "most";
            const qint64 px = all ? PlayTime::total(x) : PlayTime::recent(x, now);
            const qint64 py = all ? PlayTime::total(y) : PlayTime::recent(y, now);
            if (px != py)
                return px > py;
        } else if (mode == "played") {
            const double px = x.value("lastPlayed").toDouble();
            const double py = y.value("lastPlayed").toDouble();
            if (px != py)
                return px > py;
        } else if (mode == "type") {
            if (typeRank(x) != typeRank(y))
                return typeRank(x) < typeRank(y);
            if (consoleRank(x) != consoleRank(y))
                return consoleRank(x) < consoleRank(y);
        } else if (mode == "console") {
            if (consoleRank(x) != consoleRank(y))
                return consoleRank(x) < consoleRank(y);
        }
        return byName < 0;
    });
}

// Playtime start
void MainWindow::startTracking(const QString &gameId, const QString &steamApp,
                               const QString &watchDir)
{
    stopTracking();
    m_playId = gameId;
    m_playSteamApp = steamApp;
    m_playDir = watchDir;
    m_playStart = QDateTime::currentSecsSinceEpoch();
    m_lastSaved = 0;
    m_playClock.invalidate();
    if (steamApp.isEmpty() && watchDir.isEmpty())
        m_playClock.start();
    m_waitClock.start();
    m_playTimer.start();
}

// Playtime polling
void MainWindow::trackingTick()
{
    if (!m_playSteamApp.isEmpty() || !m_playDir.isEmpty()) {
        const bool up = !m_playSteamApp.isEmpty() ? PlayTime::steamGameRunning(m_playSteamApp)
                                                  : PlayTime::folderGameRunning(m_playDir);
        if (!m_playClock.isValid()) {
            if (up) {
                m_playStart = QDateTime::currentSecsSinceEpoch();
                m_playClock.start();
                m_overlay->markLaunched();
            } else if (m_waitClock.elapsed() > 10 * 60 * 1000) {
                stopTracking();
                closeOverlay();
            }
            return;
        }
        if (!up) {
            stopTracking();
            closeOverlay();
            return;
        }
    }
    if (m_playClock.elapsed() - m_lastSaved >= 60000)
        saveSession();
}

// Playtime saving
void MainWindow::saveSession()
{
    if (m_playId.isEmpty() || !m_playClock.isValid())
        return;
    m_lastSaved = m_playClock.elapsed();
    const qint64 seconds = m_lastSaved / 1000;
    const int i = indexOf(m_playId);
    if (i < 0 || seconds < 1)
        return;
    PlayTime::record(m_store.games[i], m_playStart, seconds,
                     QDateTime::currentSecsSinceEpoch());
    persist();
}

// Playtime stop
void MainWindow::stopTracking()
{
    if (m_playId.isEmpty())
        return;
    m_playTimer.stop();
    saveSession();
    m_playId.clear();
    m_playSteamApp.clear();
    m_playDir.clear();
    refresh(selectedIndex());
}

// Sort menu
// Font size of the card menu (four items sharing the card's height), reused by the other menus
static int menuFontPx(int cardHeight)
{
    const int itemHeight = qMax(24, (cardHeight - 3) / 4);
    return qBound(13, itemHeight * 4 / 10, 28);
}

// Opens a menu centred in the window, in the same font size as the card menu
static QAction *popupCentered(QMenu &menu, const QWidget *window, int fontPx)
{
    QFont font = menu.font();
    font.setPixelSize(fontPx);
    menu.setFont(font);
    menu.ensurePolished();
    const QSize size = menu.sizeHint();
    return menu.exec(window->mapToGlobal(window->rect().center() - QPoint(size.width() / 2,
                                                                          size.height() / 2)));
}

void MainWindow::openSortMenu()
{
    if (m_stack->currentWidget() != m_home)
        return;
    const QString current = m_store.settings.value("sort").toString("name");
    QMenu menu(this);
    for (const auto &mode : sortModes()) {
        QAction *action = menu.addAction(mode.second);
        action->setData(mode.first);
        action->setCheckable(true);
        action->setChecked(mode.first == current);
        if (mode.first == current)
            menu.setActiveAction(action);
    }
    if (QAction *chosen = popupCentered(menu, this, menuFontPx(m_carousel->selectedCard().height()))) {
        m_store.settings.insert("sort", chosen->data().toString());
        persist();
        refresh(selectedIndex());
    }
    m_carousel->setFocus();
}

// Exit animation video and close sound, played to the end before the window goes
void MainWindow::playExit()
{
    const QJsonObject &s = m_store.settings;
    QString video = s.value("exitVideo").toString().trimmed();
    if (video.isEmpty() && s.value("exitPlaysStartup").toBool())
        video = s.value("startupVideo").toString().trimmed();

    if (!video.isEmpty()) {
        auto *clip = new StartupVideo(this);
        clip->setHoldBlack(true);
        if (clip->load(video, m_sounds->volume())) {
            if (m_startup && m_startup->active())
                m_startup->skip();
            m_startup = clip;
            QEventLoop loop;
            bool finished = false;
            clip->onFinished = [&loop, &finished] {
                finished = true;
                loop.quit();
            };
            QTimer::singleShot(15 * 60 * 1000, &loop, &QEventLoop::quit); // safety net
            const bool withSound = s.value("videoWithSound").toBool();
            QElapsedTimer clock;
            clock.start();
            clip->start();
            if (withSound)
                m_sounds->play(Sounds::Close);
            if (!finished)
                loop.exec();
            m_startup = nullptr;
            if (withSound)
                m_sounds->waitFinished(Sounds::Close, clock.elapsed());
            return;
        }
        delete clip;
    }
    m_sounds->playAndWait(Sounds::Close);
}

// Power menu: quit / power off / reboot, commands editable in Settings, Power
void MainWindow::openPowerMenu(QWidget *anchor)
{
    if (m_stack->currentWidget() != m_home)
        return;
    QMenu menu(this);
    QAction *quit = menu.addAction("Quit");
    menu.addSeparator();
    QAction *off = menu.addAction("Power off");
    QAction *reboot = menu.addAction("Reboot");
    menu.setActiveAction(quit);
    Q_UNUSED(anchor);
    QAction *chosen = popupCentered(menu, this, menuFontPx(m_carousel->selectedCard().height()));
    if (chosen == quit)
        runPowerAction("quit");
    else if (chosen == off)
        runPowerAction("poweroff");
    else if (chosen == reboot)
        runPowerAction("reboot");
    else
        m_carousel->setFocus();
}

// Run the configured command for a power action
void MainWindow::runPowerAction(const QString &action)
{
    const QString custom
        = m_store.settings.value(action + "Cmd").toString().trimmed();
    if (action == "quit") {
        if (custom.isEmpty()) {
            close();
            return;
        }
    } else {
        const QString label = action == "poweroff" ? "Power off" : "Reboot";
        if (QMessageBox::question(this, label, label + " now?") != QMessageBox::Yes) {
            m_carousel->setFocus();
            return;
        }
    }
    const QString command = !custom.isEmpty()
        ? custom
        : (action == "poweroff" ? "systemctl poweroff" : "systemctl reboot");
    if (!QProcess::startDetached("/bin/sh", {"-c", command}))
        QMessageBox::warning(this, "Power", "Could not run: " + command);
}

// Controller input
namespace {
int padKey(PadButton b)
{
    switch (b) {
    case PadButton::Up: return Qt::Key_Up;
    case PadButton::Down: return Qt::Key_Down;
    case PadButton::Left: return Qt::Key_Left;
    case PadButton::Right: return Qt::Key_Right;
    case PadButton::A: return Qt::Key_Return;
    case PadButton::B: return Qt::Key_Escape;
    default: return 0;
    }
}

void sendKey(QWidget *target, int key)
{
    if (!target || !key)
        return;
    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
    QApplication::sendEvent(target, &press);
    QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
    QApplication::sendEvent(target, &release);
}
}

// Route one controller press to whatever is on screen
void MainWindow::padPressed(PadButton b)
{
    QWidget *active = QApplication::activeWindow();
    if (!active)
        return; // a game or another app has focus
    if (m_startup && m_startup->active()) {
        m_startup->skip();
        return;
    }
    if (QWidget *popup = QApplication::activePopupWidget()) {
        if (padKey(b))
            m_sounds->play(Sounds::Click);
        sendKey(popup->focusWidget() ? popup->focusWidget() : popup, padKey(b));
        return;
    }
    if (QWidget *modal = QApplication::activeModalWidget()) {
        if (padKey(b))
            m_sounds->play(Sounds::Click);
        padDialog(modal, b);
        return;
    }
    if (active != this)
        return;
    if (m_overlay->isVisible()) {
        if (b == PadButton::B)
            sendKey(m_overlay, Qt::Key_Escape);
        return;
    }
    if (m_stack->currentWidget() == m_home) {
        padHome(b);
    } else {
        if (padKey(b))
            m_sounds->play(Sounds::Click);
        padPage(b);
    }
}

// Message boxes and file dialogs
void MainWindow::padDialog(QWidget *dialog, PadButton b)
{
    QWidget *focus = QApplication::focusWidget();
    QWidget *target = focus ? focus : dialog;
    const bool box = qobject_cast<QMessageBox *>(dialog) != nullptr;
    switch (b) {
    case PadButton::A:
        sendKey(target, qobject_cast<QAbstractButton *>(focus) ? Qt::Key_Space : Qt::Key_Return);
        break;
    case PadButton::B: sendKey(dialog, Qt::Key_Escape); break;
    case PadButton::Left:
    case PadButton::Up: sendKey(target, box ? Qt::Key_Backtab : padKey(b)); break;
    case PadButton::Right:
    case PadButton::Down: sendKey(target, box ? Qt::Key_Tab : padKey(b)); break;
    default: break;
    }
}

// Settings and game configuration pages
void MainWindow::padPage(PadButton b)
{
    auto *page = dynamic_cast<PanePage *>(m_stack->currentWidget());
    if (b == PadButton::B) {
        if (page && page->onCancel)
            page->onCancel();
        return;
    }
    QWidget *target = QApplication::focusWidget();
    sendKey(target ? target : m_stack->currentWidget(), padKey(b));
}

// Rows reachable with the arrow keys above the carousel: the toolbar, then the category and
// console tabs. Keyboard and controller share this code.
QList<QPushButton *> MainWindow::navButtons(int row) const
{
    if (row == 0)
        return m_toolButtons;
    QHBoxLayout *bar = row == 1 ? m_categoryBar : m_systemBar;
    QList<QPushButton *> out;
    for (int i = 0; i < bar->count(); ++i)
        if (auto *button = qobject_cast<QPushButton *>(bar->itemAt(i)->widget()))
            out << button;
    return out;
}

// Highlight the focused toolbar button or tab (none while the carousel has focus)
void MainWindow::applyNavFocus()
{
    if (m_navRow >= 0) {
        const int count = int(navButtons(m_navRow).size());
        if (count == 0)
            m_navRow = -1;
        else
            m_navIndex = qBound(0, m_navIndex, count - 1);
    }
    for (int row = 0; row < 3; ++row) {
        const QList<QPushButton *> buttons = navButtons(row);
        for (int i = 0; i < buttons.size(); ++i) {
            QPushButton *button = buttons.at(i);
            const bool on = row == m_navRow && i == m_navIndex;
            if (button->property("pad").toBool() == on)
                continue;
            button->setProperty("pad", on);
            button->style()->unpolish(button);
            button->style()->polish(button);
            button->update();
        }
    }
}

// Up / Down between toolbar, tab rows and carousel
void MainWindow::moveNavRow(int direction)
{
    QList<int> rows{0};
    for (int row : {1, 2})
        if (navButtons(row).size() >= 2)
            rows << row;
    int pos = m_navRow < 0 ? int(rows.size()) : int(rows.indexOf(m_navRow));
    if (pos < 0)
        pos = int(rows.size());
    if (m_navRow == 0)
        m_toolIndex = m_navIndex;
    pos = qBound(0, pos + direction, int(rows.size()));
    if (pos == rows.size()) {
        m_navRow = -1;
    } else {
        m_navRow = rows.at(pos);
        m_navIndex = 0;
        const QList<QPushButton *> buttons = navButtons(m_navRow);
        if (m_navRow == 0)
            m_navIndex = m_toolIndex;
        else
            for (int i = 0; i < buttons.size(); ++i)
                if (buttons.at(i)->isChecked())
                    m_navIndex = i;
    }
    applyNavFocus();
}

// Arrow and Enter keys on the home screen; false lets the carousel use the key
bool MainWindow::navKey(int key)
{
    switch (key) {
    case Qt::Key_Up: moveNavRow(-1); return true;
    case Qt::Key_Down: moveNavRow(1); return true;
    default: break;
    }
    if (key == Qt::Key_Space) // game options only apply while the carousel has focus
        return m_navRow >= 0;
    if (m_navRow < 0)
        return false;
    const QList<QPushButton *> buttons = navButtons(m_navRow);
    if (buttons.isEmpty()) {
        m_navRow = -1;
        return false;
    }
    switch (key) {
    case Qt::Key_Left:
        m_navIndex = qMax(0, m_navIndex - 1);
        applyNavFocus();
        return true;
    case Qt::Key_Right:
        m_navIndex = qMin(int(buttons.size()) - 1, m_navIndex + 1);
        applyNavFocus();
        return true;
    case Qt::Key_Return: {
        QPushButton *button = buttons.at(qBound(0, m_navIndex, int(buttons.size()) - 1));
        if (m_navRow == 0) {
            // Toolbar actions open menus and pages: hand focus back first
            m_toolIndex = m_navIndex;
            m_navRow = -1;
            applyNavFocus();
            button->click();
        } else {
            // Tabs stay focused so several can be tried; the click rebuilds the tab rows
            const int row = m_navRow;
            button->click();
            const QList<QPushButton *> now = navButtons(row);
            for (int i = 0; i < now.size(); ++i)
                if (now.at(i)->isChecked())
                    m_navIndex = i;
            applyNavFocus();
        }
        return true;
    }
    default: return false;
    }
}

// Esc / B: leave the toolbar or tab row, otherwise close the search box
void MainWindow::escapePressed()
{
    if (m_navRow >= 0) {
        m_navRow = -1;
        applyNavFocus();
        return;
    }
    closeSearch();
}

// Home screen
void MainWindow::padHome(PadButton b)
{
    // Moving along the carousel plays its own sound; every other press ticks here
    if (m_navRow >= 0 || (b != PadButton::Left && b != PadButton::Right))
        m_sounds->play(Sounds::Click);

    // Same paths as the keyboard
    switch (b) {
    case PadButton::Up: sendKey(m_carousel, Qt::Key_Up); break;
    case PadButton::Down: sendKey(m_carousel, Qt::Key_Down); break;
    case PadButton::Left: sendKey(m_carousel, Qt::Key_Left); break;
    case PadButton::Right: sendKey(m_carousel, Qt::Key_Right); break;
    case PadButton::A: sendKey(m_carousel, Qt::Key_Return); break;
    case PadButton::B: escapePressed(); break;
    case PadButton::Select: sendKey(m_carousel, Qt::Key_Space); break;
    }
}

// Highlighted entry
int MainWindow::selectedIndex() const
{
    return m_visible.value(m_carousel->current(), 0);
}

// Search opening
void MainWindow::openSearch()
{
    m_search->show();
    slideSearch(320);
    m_search->setFocus(Qt::ShortcutFocusReason);
    m_search->selectAll();
}

// Search closing
void MainWindow::closeSearch()
{
    if (!m_search->isVisible())
        return;
    m_search->clear();
    m_carousel->setFocus();
    slideSearch(0);
}

// Search animation
void MainWindow::slideSearch(int width)
{
    const int from = m_search->maximumWidth() > 320 ? 0 : m_search->maximumWidth();
    m_searchSlide->stop();
    m_searchSlide->setStartValue(from);
    m_searchSlide->setEndValue(width);
    m_search->setFixedWidth(from);
    m_searchSlide->start();
}

// Search box keys and focus
bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    // Back in the launcher: files may have been moved meanwhile
    if (watched == this && event->type() == QEvent::WindowActivate && m_missingReady
        && m_stack->currentWidget() == m_home && updateMissing())
        refresh(selectedIndex());
    // Anything the user does skips the startup video and is not passed on
    if (m_startup && m_startup->active()
        && (event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride
            || event->type() == QEvent::MouseButtonPress)) {
        if (event->type() != QEvent::ShortcutOverride)
            m_startup->skip();
        return true;
    }
    if (event->type() == QEvent::MouseButtonPress) {
        auto *button = qobject_cast<QAbstractButton *>(watched);
        if (button && button->isEnabled()
            && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton)
            m_sounds->play(Sounds::Click);
    } else if (event->type() == QEvent::MouseButtonRelease && qobject_cast<QMenu *>(watched)) {
        m_sounds->play(Sounds::Click);
    } else if (event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride) {
        // Every real key press clicks (shortcut keys only show up as ShortcutOverride)
        switch (static_cast<QKeyEvent *>(event)->key()) {
        case Qt::Key_Shift:
        case Qt::Key_Control:
        case Qt::Key_Alt:
        case Qt::Key_AltGr:
        case Qt::Key_Meta:
        case Qt::Key_Super_L:
        case Qt::Key_Super_R:
        case Qt::Key_CapsLock:
        case Qt::Key_NumLock:
        case Qt::Key_ScrollLock:
            break;
        default:
            m_sounds->play(Sounds::Click);
        }
    }
    if (watched == m_search) {
        if (event->type() == QEvent::KeyPress
            && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Down) {
            m_carousel->setFocus();
            return true;
        }
        if (event->type() == QEvent::FocusOut && m_search->text().isEmpty()
            && static_cast<QFocusEvent *>(event)->reason() != Qt::PopupFocusReason)
            slideSearch(0);
    }
    return QMainWindow::eventFilter(watched, event);
}

// Save with error report
void MainWindow::persist()
{
    if (!m_store.save())
        QMessageBox::warning(this, "Save failed", "Could not write " + Store::configFile());
}

// Add games menu
void MainWindow::addGames()
{
    if (m_stack->currentWidget() != m_home)
        return;
    QMenu menu(this);
    QAction *windows = menu.addAction("Windows games (.exe)");
    QAction *installed = menu.addAction("Installed Linux games");
    QAction *steam = menu.addAction("Installed Steam games");
    QAction *epic = menu.addAction("Installed Epic Games (Legendary)");
    QAction *roms = menu.addAction("Emulator ROMs");
    QAction *program = menu.addAction("Linux program or AppImage");
    QAction *command = menu.addAction("Custom command");
    menu.setActiveAction(windows);
    QAction *chosen = popupCentered(menu, this, menuFontPx(m_carousel->selectedCard().height()));

    if (chosen == windows) {
        const QStringList files = QFileDialog::getOpenFileNames(
            this, "Add games (select one or more)", QDir::homePath(),
            "Windows programs (*.exe *.EXE *.bat *.msi);;All files (*)");
        QList<QJsonObject> entries;
        for (const QString &file : files)
            entries.append(Store::newGame(file));
        addEntries(entries, true);
    } else if (chosen == roms || chosen == program) {
        const QStringList files = QFileDialog::getOpenFileNames(
            this, chosen == roms ? "Add ROMs" : "Add Linux programs", QDir::homePath(),
            "All files (*)");
        QList<QJsonObject> entries;
        for (const QString &file : files)
            entries.append(chosen == roms ? Sources::rom(file) : Sources::nativeProgram(file));
        addEntries(entries, true);
    } else if (chosen == installed || chosen == steam) {
        const QList<QJsonObject> found = chosen == steam ? Sources::installedSteamGames()
                                                         : Sources::installedLinuxGames();
        if (found.isEmpty())
            QMessageBox::information(this, "Add games", "No installed games were found.");
        else
            addEntries(Sources::pick(this, chosen->text(), found), false);
    } else if (chosen == epic) {
        QString error;
        const QList<QJsonObject> found = Epic::installedGames(m_store.settings, &error);
        if (!error.isEmpty())
            QMessageBox::warning(this, "Epic Games", error);
        else if (found.isEmpty())
            QMessageBox::information(
                this, "Epic Games",
                "No installed Epic games were found. Log in under Settings, Epic Games, then "
                "install a game with: legendary install <app name>");
        else
            addEntries(Sources::pick(this, chosen->text(), found), false);
    } else if (chosen == command) {
        bool ok = false;
        const QString line = QInputDialog::getText(
            this, "Custom command", "Command, e.g. fceux ~/Games/smb.nes",
            QLineEdit::Normal, QString(), &ok);
        const QJsonObject game = ok ? Sources::command(line) : QJsonObject();
        if (!game.isEmpty())
            addEntries({game}, true);
    }
    m_carousel->setFocus();
}

// Library insertion
void MainWindow::addEntries(const QList<QJsonObject> &entries, bool tidyNames)
{
    // Same game or same file, however it was written (~, symlinks, ./)
    auto identity = [](const QJsonObject &g) {
        const QString kind = Launcher::type(g);
        if (kind == "steam" || kind == "epic")
            return kind + "\n" + g.value("appId").toString();
        const QString exe = Launcher::expandHome(g.value("exe").toString().trimmed());
        QString path = exe;
        if (exe.contains('/')) {
            path = QFileInfo(exe).canonicalFilePath();
            if (path.isEmpty())
                path = QDir::cleanPath(QFileInfo(exe).absoluteFilePath());
        }
        return QStringLiteral("file\n") + path + "\n" + g.value("args").toString().trimmed();
    };
    QSet<QString> known;
    for (const QJsonObject &g : std::as_const(m_store.games))
        known.insert(identity(g));

    int firstNew = -1;
    int added = 0;
    int skipped = 0;
    for (const QJsonObject &game : entries) {
        if (known.contains(identity(game))) {
            ++skipped;
            continue;
        }
        known.insert(identity(game));
        ++added;
        if (firstNew < 0)
            firstNew = int(m_store.games.size());
        m_store.games.append(game);
        if (m_art.hasKey() && m_store.settings.value("sgdbAuto").toBool()) {
            const QString name = game.value("name").toString();
            ArtFetcher::Job job;
            job.gameId = game.value("id").toString();
            job.term = tidyNames ? cleanTitle(name) : name;
            job.kinds = QStringList{"portrait", "landscape", "logo", "hero"};
            m_art.enqueue(job);
        }
    }
    if (firstNew >= 0) {
        persist();
        m_search->clear();
        m_category.clear();
        m_system.clear();
        detectSystems();
        updateMissing();
        refresh(firstNew);
    }
    if (skipped > 0) {
        const QString text = added == 0
            ? QString(skipped == 1 ? "That game is already in the library."
                                   : "Those games are already in the library.")
            : QString("%1 added, %2 already in the library.").arg(added).arg(skipped);
        m_status->setText(text);
        if (added == 0)
            QMessageBox::information(this, "Add games", text);
    }
}

// Recheck which games lost their file; true if anything changed
bool MainWindow::updateMissing()
{
    QSet<QString> now;
    for (const QJsonObject &game : std::as_const(m_store.games))
        if (Launcher::missingFile(game))
            now.insert(game.value("id").toString());
    const bool changed = now != m_missing || !m_missingReady;
    m_missing = now;
    m_missingReady = true;
    return changed;
}

// Remove every game whose file is gone; returns how many, or -1 if cancelled
int MainWindow::removeMissing()
{
    updateMissing();
    QList<int> gone;
    for (int i = 0; i < m_store.games.size(); ++i) {
        const QString id = m_store.games.at(i).value("id").toString();
        if (m_missing.contains(id) && !(running() && id == m_runningId))
            gone.append(i);
    }
    if (gone.isEmpty())
        return 0;
    if (QMessageBox::question(this, "Remove moved games",
            QString("Remove %1 game(s) whose file was moved or deleted from the library?\n"
                    "If a drive is just not mounted, mount it first. Game files are not touched.")
                .arg(gone.size())) != QMessageBox::Yes)
        return -1;
    for (int n = int(gone.size()) - 1; n >= 0; --n) {
        const QString id = m_store.games.at(gone.at(n)).value("id").toString();
        if (!id.isEmpty())
            QDir(Store::artDir(id)).removeRecursively();
        m_store.games.removeAt(gone.at(n));
    }
    persist();
    updateMissing();
    refresh(int(m_store.games.size()));
    return int(gone.size());
}

// Entry lookup
int MainWindow::indexOf(const QString &gameId) const
{
    for (int i = 0; i < m_store.games.size(); ++i)
        if (m_store.games.at(i).value("id").toString() == gameId)
            return i;
    return -1;
}

// Manual artwork download
void MainWindow::fetchArt(int index)
{
    if (!m_art.hasKey()) {
        QMessageBox::information(this, "Artwork",
                                 "Add your SteamGridDB API key in Settings, Artwork.");
        return;
    }
    const QString id = m_store.games.at(index).value("id").toString();
    bool ok = false;
    const QString term = QInputDialog::getText(
        this, "Download artwork", "Search SteamGridDB for:", QLineEdit::Normal,
        cleanTitle(m_store.games.at(index).value("name").toString()), &ok).trimmed();
    if (!ok || term.isEmpty())
        return;

    m_status->setText("Searching SteamGridDB...");
    m_art.search(term, [this, id, term](const ArtFetcher::Matches &matches, const QString &error) {
        m_status->clear();
        if (!error.isEmpty() || matches.isEmpty()) {
            QMessageBox::warning(this, "Artwork", error.isEmpty() ? "No matches found." : error);
            return;
        }
        QStringList names;
        for (int i = 0; i < matches.size(); ++i)
            names << QString("%1. %2").arg(i + 1).arg(matches.at(i).second);
        bool picked = false;
        const QString choice = QInputDialog::getItem(this, "Download artwork",
            "Pick the game (replaces current artwork):", names, 0, false, &picked);
        if (!picked || indexOf(id) < 0)
            return;
        ArtFetcher::Job job;
        job.gameId = id;
        job.term = term;
        job.sgdbId = matches.at(names.indexOf(choice)).first;
        job.kinds = QStringList{"portrait", "landscape", "logo", "hero"};
        job.overwrite = true;
        m_status->setText("Downloading artwork...");
        m_art.enqueue(job);
    });
}

// Downloaded artwork assignment
void MainWindow::applyArt(const ArtFetcher::Job &job, const QString &kind, const QString &file)
{
    const int i = indexOf(job.gameId);
    if (i < 0 || (!job.overwrite && !m_store.games.at(i).value(kind).toString().isEmpty())) {
        QFile::remove(file);
        return;
    }
    m_store.games[i].insert(kind, file);
    persist();
    refresh(selectedIndex());
}

// Page slide-in
void MainWindow::showPage(PanePage *page)
{
    page->onCancel = [this] { closePage(); };
    m_stack->addWidget(page);
    m_stack->setCurrentWidget(page);
    page->setFocus();

    auto *slide = new QPropertyAnimation(page, "pos", page);
    slide->setDuration(260);
    slide->setEasingCurve(QEasingCurve::OutCubic);
    slide->setStartValue(QPoint(m_stack->width() / 4, 0));
    slide->setEndValue(QPoint(0, 0));
    slide->start(QAbstractAnimation::DeleteWhenStopped);
}

// Page closing
void MainWindow::closePage()
{
    QWidget *page = m_stack->currentWidget();
    if (page == m_home)
        return;
    m_stack->setCurrentWidget(m_home);
    m_stack->removeWidget(page);
    page->deleteLater();
    m_carousel->setFocus();
}

// Settings page
void MainWindow::openSettings()
{
    if (m_stack->currentWidget() != m_home)
        return;
    updateMissing();
    PanePage *page = makeSettingsPage(m_store.settings, int(m_missing.size()),
                                      [this] { return removeMissing(); });
    page->onSave = [this](const QJsonObject &values) {
        m_store.settings = values;
        m_sounds->configure(values);
        m_sounds->play(Sounds::Click);
        m_art.setApiKey(values.value("sgdbKey").toString());
        persist();
        QString error;
        if (!Launcher::linkRuntime(values.value("steamrt4").toString(), &error))
            QMessageBox::warning(this, "steamrt4", error);
        closePage();
    };
    showPage(page);
}

// Game configuration page
void MainWindow::configure(int index)
{
    const QString id = m_store.games.at(index).value("id").toString();
    PanePage *page = makeGamePage(m_store.settings, m_store.games.at(index));
    const QJsonObject before = m_store.games.at(index);
    page->onSave = [this, index, id, before](QJsonObject game) {
        for (const char *kind : {"portrait", "landscape", "logo", "hero"}) {
            if (game.value(kind).toString() == before.value(kind).toString())
                game.insert(kind, m_store.games.at(index).value(kind).toString());
            game.insert(kind, Store::importArt(id, kind, game.value(kind).toString()));
        }
        if (game.value("exe") != before.value("exe") || game.value("args") != before.value("args"))
            game.remove("detected");
        for (const char *key : {"playSeconds", "sessions", "lastPlayed"})
            if (m_store.games.at(index).contains(key))
                game.insert(key, m_store.games.at(index).value(key));
        m_store.games[index] = game;
        detectSystems();
        updateMissing();
        persist();
        closePage();
        refresh(index);
    };
    showPage(page);
}

// Entry removal
void MainWindow::remove(int index)
{
    const QJsonObject game = m_store.games.at(index);
    if (running() && game.value("id").toString() == m_runningId) {
        QMessageBox::information(this, "Remove", "Stop the game before removing it.");
        return;
    }
    if (QMessageBox::question(this, "Remove game",
            "Remove \"" + game.value("name").toString() + "\" from the library?\n"
            "Game files and the Wine prefix are kept.") != QMessageBox::Yes)
        return;
    const QString id = game.value("id").toString();
    if (!id.isEmpty())
        QDir(Store::artDir(id)).removeRecursively();
    m_store.games.removeAt(index);
    persist();
    refresh(int(m_store.games.size()));
}

// Game context menu
// Opens a menu that exactly fills `area` (global coordinates): items are stretched to share
// the full width and height
static QAction *popupFilling(QMenu &menu, const QRect &area)
{
    const int border = 1;
    int items = 0, seps = 0;
    for (const QAction *a : menu.actions())
        a->isSeparator() ? ++seps : ++items;
    const int sepHeight = 1;
    const int itemHeight = qMax(24, (area.height() - 2 * border - seps * sepHeight) / qMax(1, items));
    menu.setStyleSheet(QString(
        "QMenu { background: rgb(24, 29, 36); color: white; padding: 0px;"
        "        border: %1px solid rgba(255, 255, 255, 45); }"
        "QMenu::item { min-height: %2px; padding: 0px 16px; font-size: %3px; }"
        "QMenu::item:selected { background: rgba(255, 255, 255, 45); }"
        "QMenu::separator { height: %4px; background: rgba(255, 255, 255, 45); margin: 0px; }")
                           .arg(border).arg(itemHeight).arg(menuFontPx(itemHeight * 4 + 3))
                           .arg(sepHeight));
    menu.ensurePolished();
    menu.setFixedSize(area.size());
    return menu.exec(area.topLeft());
}

void MainWindow::showMenu(int index, QRect area)
{
    QMenu menu(this);
    const bool isRunning =
        running() && m_store.games.at(index).value("id").toString() == m_runningId;
    QAction *playAction = menu.addAction(isRunning ? "Stop" : "Play");
    QAction *configureAction = menu.addAction("Configure");
    QAction *artAction = menu.addAction("Download artwork");
    menu.addSeparator();
    QAction *removeAction = menu.addAction("Remove");
    menu.setActiveAction(playAction);

    QAction *chosen = popupFilling(menu, area);
    if (chosen == playAction)
        isRunning ? stopGame() : play(index);
    else if (chosen == configureAction)
        configure(index);
    else if (chosen == artAction)
        fetchArt(index);
    else if (chosen == removeAction)
        remove(index);
}

// Highlighted card in window coordinates
void MainWindow::closeOverlay()
{
    if (!m_overlay->isVisible())
        return;
    // Fresh picture of the interface: the game's place in the library may have changed
    // (shown only for the instant of the grab, so it never appears on screen)
    m_stack->show();
    const QPixmap shot = m_stack->grab();
    m_stack->hide();
    m_overlay->finish(shot, m_stack->mapTo(m_backdrop, QPoint(0, 0)), logoSpot(),
                      m_carousel->selectedLogo());
}

QRectF MainWindow::logoSpot() const
{
    const QRectF a = m_carousel->logoBox();
    return QRectF(m_carousel->mapTo(m_backdrop, a.topLeft().toPoint()), a.size());
}

QRect MainWindow::cardArea() const
{
    const QRect card = m_carousel->selectedCard();
    return QRect(m_carousel->mapTo(m_backdrop, card.topLeft()), card.size());
}

// Game launch
void MainWindow::play(int index)
{
    if (running()) {
        m_status->setText("A game is already running. Use its menu to stop it.");
        return;
    }
    const QJsonObject game = m_store.games.at(index);
    const QString name = game.value("name").toString();
    const QString kind = Launcher::type(game);
    const QString exe = game.value("exe").toString();
    const QString file = Launcher::expandHome(exe);
    if (kind != "steam" && kind != "epic" && file.contains('/') && !QFileInfo::exists(file)) {
        QMessageBox::warning(this, name, "File not found. Fix it in Configure.");
        return;
    }
    if (kind == "windows" || kind == "epic") {
        QString error;
        if (!Launcher::linkRuntime(m_store.settings.value("steamrt4").toString(), &error)) {
            QMessageBox::warning(this, "steamrt4", error);
            return;
        }
    }

    const LaunchSpec spec = Launcher::build(m_store.settings, game);
    if (spec.program.isEmpty()) {
        QMessageBox::warning(this, name, "No emulator is set for this file type. "
                             "Add one in Settings, Emulators, or in Configure.");
        return;
    }
    auto markPlayed = [this, index] {
        m_store.games[index].insert("lastPlayed",
                                    double(QDateTime::currentSecsSinceEpoch()));
        persist();
        refresh(index);
    };
    auto showTransition = [this, game] {
        // The backdrop already shows the hero; only fall back to the landscape when it has none
        const QString extra = game.value("hero").toString().isEmpty()
            ? game.value("landscape").toString() : QString();
        const QPixmap shot = m_stack->grab();
        const QPoint origin = m_stack->mapTo(m_backdrop, QPoint(0, 0));
        m_overlay->start(shot, origin, logoSpot(), m_carousel->selectedLogo(), extra,
                         game.value("logo").toString(), game.value("name").toString());
        m_stack->hide(); // the overlay now paints the interface as it slides away
    };
    if (kind == "steam") {
        QProcess steam;
        steam.setProgram(spec.program);
        steam.setArguments(spec.args);
        steam.setStandardOutputFile(QProcess::nullDevice());
        steam.setStandardErrorFile(QProcess::nullDevice());
        if (steam.startDetached()) {
            showTransition();
            m_status->setText("Asked Steam to start " + name);
            startTracking(game.value("id").toString(), game.value("appId").toString());
            markPlayed();
        } else {
            QMessageBox::warning(this, name, "Could not start Steam. Check Settings.");
        }
        return;
    }
    if ((kind == "windows" || kind == "epic") && spec.env.contains("WINEPREFIX"))
        QDir().mkpath(spec.env.value("WINEPREFIX"));

    const QString logDir =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/logs";
    QDir().mkpath(logDir);
    const QString log = logDir + "/" + game.value("id").toString() + ".log";

    delete m_process;
    m_process = new QProcess(this);
    m_process->setProcessEnvironment(spec.env);
    m_process->setWorkingDirectory(spec.workDir);
    m_process->setProcessChannelMode(QProcess::MergedChannels);
    m_process->setStandardOutputFile(log);
    m_process->setChildProcessModifier([] { ::setsid(); });
    m_runningId = game.value("id").toString();

    // Legendary starts the game and exits, so an Epic game is followed by its install folder
    QString watchDir;
    if (kind == "epic") {
        const QString dir = Launcher::expandHome(game.value("workDir").toString().isEmpty()
                                                     ? QFileInfo(file).absolutePath()
                                                     : game.value("workDir").toString());
        if (dir.size() > 8 && dir != QDir::homePath())
            watchDir = dir;
    }

    connect(m_process, &QProcess::finished, this,
            [this, name, log, watchDir](int code, QProcess::ExitStatus status) {
        if (!watchDir.isEmpty() && status == QProcess::NormalExit && code == 0) {
            m_status->setText("Running " + name);
            return;
        }
        m_status->setText(status == QProcess::NormalExit && code == 0
                              ? name + " closed."
                              : name + " exited with an error. Log: " + log);
        stopTracking();
        activateWindow();
        closeOverlay();
    });
    connect(m_process, &QProcess::errorOccurred, this,
            [this, program = spec.program](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            stopTracking();
            closeOverlay();
            m_status->setText("Could not start " + program);
            QMessageBox::warning(this, "Launch failed",
                                 "Could not start " + program + ". Check Settings.");
        }
    });

    m_status->setText("Running " + name + " (first launch may download files)");
    showTransition();
    startTracking(m_runningId, {}, watchDir);
    m_process->start(spec.program, spec.args);
    markPlayed();
}

// Game stop
void MainWindow::stopGame()
{
    if (!running())
        return;
    if (m_process && m_process->state() != QProcess::NotRunning) {
        const auto pid = static_cast<pid_t>(m_process->processId());
        if (pid > 0)
            ::kill(-pid, SIGTERM);
    }
    if (!m_playDir.isEmpty())
        PlayTime::stopFolderGame(m_playDir);
}

// Quit confirmation
void MainWindow::closeEvent(QCloseEvent *e)
{
    if (running()) {
        if (QMessageBox::question(this, "Quit", "A game is running. Stop it and quit?")
            != QMessageBox::Yes) {
            e->ignore();
            return;
        }
        m_process->disconnect(this);
        stopGame();
        m_process->waitForFinished(5000);
    }
    stopTracking();
    if (!m_closing) {
        m_closing = true;
        playExit();
    }
    e->accept();
}
