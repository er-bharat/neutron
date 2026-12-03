#pragma once
#include "artwork.h"
#include "core.h"

#include <QElapsedTimer>
#include <QMainWindow>
#include <QProcess>
#include <QTimer>

class Backdrop;
class Carousel;
class PanePage;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QVariantAnimation;
class QStackedWidget;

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
    void showMenu(int index, QPoint pos);
    void showPage(PanePage *page);
    void closePage();
    void refresh(int select);
    int selectedIndex() const; // library index of the highlighted card
    void openSearch();
    void closeSearch();
    void slideSearch(int width);
    void detectSystems();
    void openSortMenu();
    // A non-empty Steam App ID means: time the game Steam starts.
    void startTracking(const QString &gameId, const QString &steamApp = {});
    void trackingTick();
    void saveSession();
    void stopTracking();
    void sortVisible();
    void buildTabs();
    void stepCategory(int step);
    void stepSystem(int step);
    void persist();
    bool running() const;

    Store m_store;
    ArtFetcher m_art;
    Backdrop *m_backdrop;
    QStackedWidget *m_stack;
    QWidget *m_home;
    Carousel *m_carousel;
    QLabel *m_status;
    QProcess *m_process = nullptr;
    QString m_runningId;
    QString m_playId;        // game being timed, empty if none
    QString m_playSteamApp;
    qint64 m_playStart = 0;  // wall clock, identifies the session
    QElapsedTimer m_playClock; // invalid until the game is seen running
    QElapsedTimer m_waitClock;
    qint64 m_lastSaved = 0;
    QTimer m_playTimer;
    QString m_category;      // "" (all), umu, steam, linux or emu
    QString m_system;        // console within emu, "" for all
    QStringList m_categories; // tabs currently shown
    QStringList m_systems;
    QHBoxLayout *m_categoryBar;
    QHBoxLayout *m_systemBar;
    QPushButton *m_sortButton;
    QList<int> m_visible; // library indexes shown, in carousel order
    QLineEdit *m_search;
    QVariantAnimation *m_searchSlide;
};
