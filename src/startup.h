#pragma once
#include <QWidget>

#include <functional>

// Full-window startup video. Any key, click or controller button skips it.
// Needs Qt Multimedia widgets; without them load() returns false and nothing is shown.
class StartupVideo : public QWidget {
public:
    explicit StartupVideo(QWidget *parent);
    ~StartupVideo() override;

    bool load(const QString &file, double volume);
    void start();
    void skip();
    bool active() const { return !m_done; }

    std::function<void()> onFinished;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct Impl;
    Impl *d;
    bool m_done = false;
};
