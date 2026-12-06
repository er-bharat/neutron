#include "mainwindow.h"

#include <QApplication>
#include <QDebug>
#include <QFile>
#include <QThreadPool>
#include <QTimer>

#include <malloc.h>

// Application stylesheet
static const char *kStyle = R"(
QWidget { color: #e8eef5; font-size: 17px; }
QLabel#heading { font-size: 32px; font-weight: bold; }
QLabel#note { color: #9fb0c3; font-size: 14px; }
QStackedWidget, QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; border: none; }
QListWidget { background: rgba(10,14,20,200); border: none; border-radius: 8px; padding: 8px; outline: none; }
QListWidget::item { padding: 14px; border-radius: 6px; }
QListWidget::item:selected { background: #1a9fff; color: white; }
QScrollArea { background: rgba(20,28,38,215); border-radius: 8px; }
QLineEdit, QPlainTextEdit, QComboBox { background: #0e141b; border: 2px solid #2b3a4d; border-radius: 6px; padding: 7px; }
QLineEdit:focus, QPlainTextEdit:focus, QComboBox:focus { border-color: #1a9fff; }
QPushButton { background: rgba(50,65,85,210); border: 2px solid transparent; border-radius: 6px; padding: 9px 18px; }
QPushButton:hover, QPushButton:focus { border-color: #1a9fff; }
QCheckBox:focus { color: #66c0ff; }
QMenu, QComboBox QAbstractItemView, QMessageBox, QFileDialog, QInputDialog { background: #1b2430; }
QMenu { border: 1px solid #2b3a4d; padding: 6px; }
QMenu::item { padding: 10px 36px; border-radius: 4px; }
QMenu::item:selected { background: #1a9fff; }
)";

// Application entry
int main(int argc, char *argv[])
{
    // glibc keeps freed memory around by default, which shows up as a big resident size after
    // decoding images: fewer arenas, big blocks from mmap (returned at once), eager trimming
    mallopt(M_ARENA_MAX, 2);
    mallopt(M_MMAP_THRESHOLD, 128 * 1024);
    mallopt(M_TRIM_THRESHOLD, 256 * 1024);

    QApplication app(argc, argv);
    // Image decoding runs on at most two threads: fewer wakeups and a lower memory peak
    QThreadPool::globalInstance()->setMaxThreadCount(2);
    QApplication::setApplicationName("neutron");
    QApplication::setStyle("Fusion");
    app.setStyleSheet(kStyle);

    // UMU_MEMLOG=1 prints where the resident memory is every 5 seconds (anonymous = our heap,
    // file = shared libraries and plugins mapped from disk)
    if (qEnvironmentVariableIsSet("UMU_MEMLOG")) {
        auto *log = new QTimer(&app);
        QObject::connect(log, &QTimer::timeout, log, [] {
            QFile status("/proc/self/status");
            if (!status.open(QIODevice::ReadOnly))
                return;
            QStringList parts;
            for (const QByteArray &line : status.readAll().split('\n'))
                if (line.startsWith("VmRSS") || line.startsWith("RssAnon")
                    || line.startsWith("RssFile") || line.startsWith("RssShmem"))
                    parts << QString::fromLatin1(line).simplified();
            qInfo().noquote() << "memory:" << parts.join("  ");
        });
        log->start(5000);
    }

    MainWindow window;
    if (window.startFullscreen())
        window.showFullScreen();
    else
        window.show();
    return app.exec();
}
