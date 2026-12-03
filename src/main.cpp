#include "mainwindow.h"

#include <QApplication>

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
    QApplication app(argc, argv);
    QApplication::setApplicationName("umu-bigpicture");
    QApplication::setStyle("Fusion");
    app.setStyleSheet(kStyle);

    MainWindow window;
    if (window.startFullscreen())
        window.showFullScreen();
    else
        window.show();
    return app.exec();
}
