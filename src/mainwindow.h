#pragma once
#include "artwork.h"
#include "core.h"
#include "gamepad.h"
#include "sound.h"

#include <QElapsedTimer>
#include <QMainWindow>
#include <QSet>
#include <QProcess>
#include <QTimer>

class Backdrop;
class Carousel;
class LaunchOverlay;
class PanePage;
class StartupVideo;
class QHBoxLayout;
class QLabel;
class Toast;
class QLineEdit;
class QPushButton;
class QVariantAnimation;
class QStackedWidget;

// Main window
class MainWindow : public QMainWindow {
public:
    MainWindow();
    bool startFullscreen() const { return m_store.settings.value("fullscreen").toBool(); }

protected:
    void closeEvent(QCloseEvent *) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void addGames();
    void addEntries(const QList<QJsonObject> &entries, bool tidyNames);
    void fetchArt(int index);
    void applyArt(const ArtFetcher::Job &job, const QString &kind, const QString &file);
    int indexOf(const QString &gameId) const;
    void openSettings();
    void configure(int index);
    void remove(int index);
    void play(int index);
    void stopGame();
    QRect cardArea() const;
    QRectF logoSpot() const;
    void closeOverlay();
    void showMenu(int index, QRect area);
    void showPage(PanePage *page);
    void closePage();
    void refresh(int select);
    int selectedIndex() const;
    void openSearch();
    void closeSearch();
    void slideSearch(int width);
    void detectSystems();
    void openSortMenu();
    void openPowerMenu(QWidget *anchor);
    void runPowerAction(const QString &action);
    void playExit();
    void startTracking(const QString &gameId, const QString &steamApp = {},
                       const QString &watchDir = {});
    void trackingTick();
    void saveSession();
    void stopTracking();
    void sortVisible();
    void buildTabs();
    void padPressed(PadButton button);
    void padHome(PadButton button);
    void padPage(PadButton button);
    void padDialog(QWidget *dialog, PadButton button);
    QList<QPushButton *> navButtons(int row) const;
    void applyNavFocus();
    void moveNavRow(int direction);
    bool navKey(int key);
    void escapePressed();
    void persist();
    bool updateMissing();
    int removeMissing();
    bool running() const;

    Store m_store;
    ArtFetcher m_art;
    Backdrop *m_backdrop;
    QStackedWidget *m_stack;
    QWidget *m_home;
    Carousel *m_carousel;
    LaunchOverlay *m_overlay;
    Toast *m_status;
    QProcess *m_process = nullptr;
    QString m_runningId;
    QString m_playId;
    QString m_playSteamApp;
    QString m_playDir;
    QSet<QString> m_missing;
    bool m_missingReady = false;
    qint64 m_playStart = 0;
    QElapsedTimer m_playClock;
    QElapsedTimer m_waitClock;
    qint64 m_lastSaved = 0;
    QTimer m_playTimer;
    QString m_category;
    QString m_system;
    QStringList m_categories;
    QStringList m_systems;
    QHBoxLayout *m_categoryBar;
    QHBoxLayout *m_systemBar;
    QPushButton *m_sortButton;
    QList<QPushButton *> m_toolButtons;
    int m_toolIndex = 0;  // remembered toolbar position
    int m_navRow = -1;    // -1 carousel, 0 toolbar, 1 category tabs, 2 console tabs
    int m_navIndex = 0;
    Gamepad *m_pad = nullptr;
    Sounds *m_sounds = nullptr;
    StartupVideo *m_startup = nullptr;
    bool m_closing = false;
    QList<int> m_visible;
    QLineEdit *m_search;
    QVariantAnimation *m_searchSlide;
};
