#pragma once
#include <QJsonObject>
#include <QListWidget>
#include <QStackedWidget>
#include <QWidget>
#include <functional>
#include <vector>

class QFrame;
class QVBoxLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;

// Two-pane editor
class PanePage : public QWidget {
public:
    PanePage(const QString &title, const QJsonObject &values, QWidget *parent = nullptr);

    void pane(const QString &name);
    void note(const QString &text);
    void text(const QString &key, const QString &label, const QString &hint = {});
    void path(const QString &key, const QString &label, bool directory, const QString &filter = {},
              const QString &hint = {});
    void secret(const QString &key, const QString &label);
    // Rows that are not saved as settings: read-only text, a transient field, a button
    QLabel *status(const QString &label, const QString &text);
    QLineEdit *field(const QString &label, const QString &hint = {}, bool hidden = false);
    QPushButton *button(const QString &label);
    void check(const QString &key, const QString &label);
    void choice(const QString &key, const QString &label,
                const QList<QPair<QString, QString>> &items);
    void toggle(const QString &key, const QString &label);
    void multiline(const QString &key, const QString &label, const QString &hint);
    void preview(const QString &label, std::function<QString(const QJsonObject &)> make);

    QJsonObject values() const;

    std::function<void(const QJsonObject &)> onSave;
    std::function<void()> onCancel;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    using Row = QList<QWidget *>;
    void addRow(const Row &row);
    QFrame *addSetting(QWidget *label, QLayout *control, bool plain = false,
                       Qt::Alignment labelAlign = Qt::AlignVCenter);
    void addToPane(QWidget *w);
    void applyScale();
    void updateCrumb();
    void updateLegend(QWidget *focused);
    void focusList();
    void focusRow(int row);
    void switchPane(int step);
    bool locate(QWidget *w, int *row, int *column) const;

    std::vector<QList<Row>> m_rows;
    std::vector<QScrollArea *> m_scrolls;
    QPushButton *m_cancel = nullptr;
    QPushButton *m_save = nullptr;
    int m_lastRow = 0;
    QJsonObject m_values;
    QListWidget *m_list;
    QStackedWidget *m_stack;
    QVBoxLayout *m_form = nullptr;
    QVBoxLayout *m_root = nullptr;
    QLabel *m_crumb = nullptr;
    QLabel *m_legend = nullptr;
    qreal m_scale = 0.0;
    std::vector<std::function<void(QJsonObject &)>> m_readers;
    std::vector<std::function<void()>> m_refreshers;
};

PanePage *makeSettingsPage(const QJsonObject &settings, int missingCount = 0,
                           std::function<int()> removeMissing = {});
PanePage *makeGamePage(const QJsonObject &settings, const QJsonObject &game);
