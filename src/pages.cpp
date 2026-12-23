#include "pages.h"
#include "epic.h"
#include "core.h"

#include <cmath>

#include <QAbstractItemView>
#include <QCheckBox>
#include <QDate>
#include <QDir>
#include <QSet>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QFontMetrics>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProcess>
#include <QDesktopServices>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QStandardPaths>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QUrl>
#include <QTextCursor>
#include <QVBoxLayout>

namespace {

    // The page scales with the window height (1080 = 1.0) so it reads from a sofa on a TV
    qreal scaleOf(const QWidget *w)
    {
        for (; w; w = w->parentWidget()) {
            const QVariant v = w->property("uiScale");
            if (v.isValid())
                return v.toReal();
        }
        return 1.0;
    }
    int px(const QWidget *w, int value) { return qRound(value * scaleOf(w)); }

    // The row card a control sits in (it lights up while the control has focus)
    QWidget *settingRowOf(QWidget *w)
    {
        for (; w; w = w->parentWidget())
            if (w->objectName() == "settingRow")
                return w;
        return nullptr;
    }

    // Item data used by the category list
    constexpr int kSubRole = Qt::UserRole + 1;    // indented sub-page
    constexpr int kParentRole = Qt::UserRole + 2; // has sub-pages
    constexpr int kOpenRole = Qt::UserRole + 3;   // sub-pages currently shown

    // Settings switch: label on the left, pill on the right. The row card around it draws
    // the focus highlight.
    class SwitchRow : public QCheckBox {
    public:
        explicit SwitchRow(const QString &text) : QCheckBox(text)
        {
            setCursor(Qt::PointingHandCursor);
        }
        QSize sizeHint() const override
        {
            return QSize(QFontMetrics(font()).horizontalAdvance(text()) + px(this, 160),
                         px(this, 40));
        }
        QSize minimumSizeHint() const override { return QSize(px(this, 220), px(this, 40)); }

    protected:
        // The whole row is the switch, not just the label text
        bool hitButton(const QPoint &pos) const override { return rect().contains(pos); }

        void paintEvent(QPaintEvent *) override
        {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            const qreal s = scaleOf(this);
            QFont f = font();
            f.setPixelSize(qRound(19 * s));
            p.setFont(f);
            p.setPen(QColor("#d6e0ec"));
            const QRectF textArea(0, 0, width() - 90 * s, height());
            p.drawText(textArea, Qt::AlignVCenter | Qt::AlignLeft,
                       QFontMetrics(f).elidedText(text(), Qt::ElideRight, int(textArea.width())));

            const QRectF pill(width() - 62 * s, height() / 2.0 - 16 * s, 58 * s, 32 * s);
            p.setPen(Qt::NoPen);
            p.setBrush(isChecked() ? QColor("#1a9fff") : QColor("#3a4a5e"));
            p.drawRoundedRect(pill, pill.height() / 2, pill.height() / 2);
            const qreal knob = 26 * s;
            const qreal x = isChecked() ? pill.right() - knob - 3 * s : pill.left() + 3 * s;
            p.setBrush(Qt::white);
            p.drawEllipse(QRectF(x, pill.center().y() - knob / 2, knob, knob));
            // On / Off next to the pill so the state never depends on colour alone
            f.setPixelSize(qRound(14 * s));
            f.setBold(true);
            p.setFont(f);
            p.setPen(isChecked() ? QColor("#8fd0ff") : QColor("#7d8fa3"));
            p.drawText(QRectF(pill.left() - 44 * s, 0, 38 * s, height()),
                       Qt::AlignVCenter | Qt::AlignRight, isChecked() ? "ON" : "OFF");
        }
    };

    // Category list rows: rounded highlight, brighter while the list has focus, indented
    // sub-pages and an arrow on pages that have some
    class CategoryDelegate : public QStyledItemDelegate {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;

        QSize sizeHint(const QStyleOptionViewItem &opt, const QModelIndex &idx) const override
        {
            return QSize(opt.rect.width(), px(opt.widget, idx.data(kSubRole).toBool() ? 46 : 58));
        }

        void paint(QPainter *p, const QStyleOptionViewItem &opt,
                   const QModelIndex &idx) const override
        {
            const bool sub = idx.data(kSubRole).toBool();
            const bool selected = opt.state & QStyle::State_Selected;
            const bool focused = opt.widget && opt.widget->hasFocus();
            const bool hover = opt.state & QStyle::State_MouseOver;
            const qreal s = scaleOf(opt.widget);

            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            QRectF r = QRectF(opt.rect).adjusted(2 * s, 2 * s, -2 * s, -2 * s);
            if (sub)
                r.setLeft(r.left() + 26 * s);
            const qreal radius = 12 * s;
            p->setPen(Qt::NoPen);
            if (selected && focused) {
                QLinearGradient g(r.topLeft(), r.topRight());
                g.setColorAt(0.0, QColor("#1a9fff"));
                g.setColorAt(1.0, QColor("#3db4ff"));
                p->setBrush(g);
                p->drawRoundedRect(r, radius, radius);
            } else if (selected) {
                p->setBrush(QColor(26, 159, 255, 55));
                p->drawRoundedRect(r, radius, radius);
                p->setBrush(QColor("#1a9fff"));
                p->drawRoundedRect(QRectF(r.left(), r.top() + 10 * s, 4 * s, r.height() - 20 * s),
                                   2 * s, 2 * s);
            } else if (hover) {
                p->setBrush(QColor(255, 255, 255, 16));
                p->drawRoundedRect(r, radius, radius);
            }

            QFont f = opt.font;
            f.setPixelSize(qRound((sub ? 18 : 21) * s));
            f.setWeight(sub ? QFont::Normal : QFont::DemiBold);
            p->setFont(f);
            p->setPen(selected && focused ? QColor(Qt::white)
                      : sub ? QColor("#a9bacd") : QColor("#e8eef5"));
            const QRectF textArea = r.adjusted(20 * s, 0, -36 * s, 0);
            p->drawText(textArea, Qt::AlignVCenter | Qt::AlignLeft,
                        QFontMetrics(f).elidedText(idx.data(Qt::DisplayRole).toString(),
                                                   Qt::ElideRight, int(textArea.width())));
            if (!sub && idx.data(kParentRole).toBool()) {
                f.setPixelSize(qRound(22 * s));
                p->setFont(f);
                p->drawText(QRectF(r.right() - 34 * s, r.top(), 26 * s, r.height()),
                            Qt::AlignCenter, idx.data(kOpenRole).toBool() ? "\u2304" : "\u203A");
            }
            p->restore();
        }
    };

    // Every field ends at the same x; the space after it holds Browse (or nothing)
    QHBoxLayout *withTail(QWidget *field, QWidget *tail = nullptr)
    {
        if (!tail)
            tail = new QWidget;
        tail->setFixedWidth(130);
        auto *row = new QHBoxLayout;
        row->setSpacing(12);
        row->addWidget(field, 1);
        row->addWidget(tail);
        return row;
    }

    QHBoxLayout *alone(QWidget *w)
    {
        auto *row = new QHBoxLayout;
        row->setContentsMargins(0, 0, 0, 0);
        row->addWidget(w, 1);
        return row;
    }

    // Label on the left of a row card
    QLabel *rowLabel(const QString &text)
    {
        auto *label = new QLabel(text);
        label->setObjectName("rowLabel");
        label->setWordWrap(true);
        label->setMinimumWidth(180);
        return label;
    }

    // "@18" in the style sheet means 18 px at 1080p; it is scaled to the window
    QString pageStyle(qreal scale)
    {
        static const char *base =
            "QLabel#heading { font-size: @40; font-weight: 700; color: white; }"
            "QLabel#crumb { font-size: @22; font-weight: 600; color: #66c0ff; }"
            "QLabel#paneTitle { font-size: @26; font-weight: 700; color: white;"
            " padding: @4 @6 @10 @6; }"
            "QLabel#rowLabel { color: #d6e0ec; font-size: @19; }"
            "QLabel#value { color: #9fb4c9; font-size: @18; }"
            "QLabel#note { color: #8fa3b8; font-size: @16; padding: @2 @8 @8 @8; }"
            "QLabel#legend { color: #9fb0c3; font-size: @16; }"
            "QLabel#thumb { color: #6b7b8d; font-size: @16; }"
            "QListWidget { background: rgba(10,14,20,205); border: @2 solid transparent;"
            " border-radius: @18; padding: @10; outline: none; }"
            "QListWidget:focus { border-color: rgba(102,192,255,150); }"
            "QScrollArea { background: rgba(16,22,30,215); border: none; border-radius: @18; }"
            "QFrame#settingRow { background: rgba(255,255,255,10); border: @2 solid transparent;"
            " border-radius: @14; }"
            "QFrame#settingRow:hover { background: rgba(255,255,255,18); }"
            "QFrame#settingRow[active=\"true\"] { background: rgba(26,159,255,40);"
            " border-color: #66c0ff; }"
            "QFrame#settingRow[plain=\"true\"], QFrame#settingRow[plain=\"true\"]:hover,"
            " QFrame#settingRow[plain=\"true\"][active=\"true\"] { background: transparent;"
            " border-color: transparent; }"
            "QLineEdit, QPlainTextEdit, QComboBox { background: rgba(8,12,18,235);"
            " border: @2 solid #2b3a4d; border-radius: @12; padding: @10 @16; font-size: @18;"
            " selection-background-color: #1a9fff; }"
            "QPlainTextEdit { font-family: monospace; font-size: @16; }"
            "QLineEdit:focus, QPlainTextEdit:focus, QComboBox:focus"
            " { border-color: #66c0ff; background: rgba(12,22,34,250); }"
            "QComboBox::drop-down { border: none; width: @38; }"
            "QComboBox QAbstractItemView { background: #1b2430; border: 1px solid #2b3a4d;"
            " selection-background-color: #1a9fff; outline: none; padding: @6; font-size: @18; }"
            "QPushButton { background: rgba(50,65,85,215); border: @2 solid transparent;"
            " border-radius: @12; padding: @10 @26; font-size: @18; color: #e8eef5; }"
            "QPushButton:hover { border-color: #3a8fd0; }"
            "QPushButton:focus { border-color: #66c0ff; background: rgba(62,82,108,235); }"
            "QPushButton:disabled { color: #6b7b8d; background: rgba(40,52,68,140); }"
            "QPushButton#primary { background: #1a9fff; color: white; font-weight: 600; }"
            "QPushButton#primary:focus { border-color: white; }"
            "QPushButton#rowButton { text-align: left; padding: @14 @22; }"
            "QScrollBar:vertical { background: transparent; width: @14; margin: @16 @4; }"
            "QScrollBar::handle:vertical { background: #3a4a5e; border-radius: @5;"
            " min-height: @48; }"
            "QScrollBar::handle:vertical:hover { background: #4d6178; }"
            "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
            "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical"
            " { background: transparent; }";
        QString out = QString::fromLatin1(base);
        static const QRegularExpression token("@(\\d+)");
        QString result;
        int last = 0;
        auto it = token.globalMatch(out);
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            result += out.mid(last, m.capturedStart() - last);
            result += QString::number(qMax(1, qRound(m.captured(1).toInt() * scale))) + "px";
            last = m.capturedEnd();
        }
        return result + out.mid(last);
    }

    // Indented panes are sub-pages: shown only while their parent or a sibling is selected
    void showSubPanes(QListWidget *list)
    {
        QList<int> parents;
        for (int i = 0, parent = 0; i < list->count(); ++i) {
            if (!list->item(i)->data(kSubRole).toBool())
                parent = i;
            parents << parent;
        }
        const int open = parents.value(list->currentRow(), -1);
        for (int i = 0; i < list->count(); ++i) {
            QListWidgetItem *item = list->item(i);
            const bool sub = item->data(kSubRole).toBool();
            item->setHidden(sub && parents.at(i) != open);
            item->setData(kParentRole, !sub && i + 1 < list->count()
                                           && list->item(i + 1)->data(kSubRole).toBool());
            item->setData(kOpenRole, !sub && open == i);
        }
        list->viewport()->update();
    }

    // Key caps in the bottom legend
    QString cap(const QString &key)
    {
        return "<span style=\"background-color:#2b3a4d; color:#ffffff;\">&nbsp;" + key
               + "&nbsp;</span>";
    }
}

// Two-pane layout
PanePage::PanePage(const QString &title, const QJsonObject &values, QWidget *parent)
: QWidget(parent), m_values(values)
{
    m_root = new QVBoxLayout(this);
    m_root->setContentsMargins(96, 56, 96, 44);
    m_root->setSpacing(22);

    // Title, with the open category beside it
    auto *header = new QHBoxLayout;
    auto *heading = new QLabel(title);
    heading->setObjectName("heading");
    heading->setTextFormat(Qt::PlainText);
    m_crumb = new QLabel;
    m_crumb->setObjectName("crumb");
    m_crumb->setTextFormat(Qt::PlainText);
    header->addWidget(heading);
    header->addStretch();
    header->addWidget(m_crumb, 0, Qt::AlignBottom);
    m_root->addLayout(header);

    auto *body = new QHBoxLayout;
    body->setSpacing(24);
    m_list = new QListWidget;
    m_list->setFixedWidth(320);
    m_list->setItemDelegate(new CategoryDelegate(m_list));
    m_list->setMouseTracking(true);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_stack = new QStackedWidget;
    body->addWidget(m_list);
    body->addWidget(m_stack, 1);
    m_root->addLayout(body, 1);

    // Footer: what the keys do right now on the left, Back and Save on the right
    auto *footer = new QHBoxLayout;
    footer->setSpacing(14);
    m_legend = new QLabel;
    m_legend->setObjectName("legend");
    m_legend->setTextFormat(Qt::RichText);
    footer->addWidget(m_legend, 1);
    auto *cancel = new QPushButton("Back");
    auto *save = new QPushButton("Save");
    save->setObjectName("primary");
    cancel->setMinimumWidth(160);
    save->setMinimumWidth(160);
    m_cancel = cancel;
    m_save = save;
    cancel->installEventFilter(this);
    save->installEventFilter(this);
    m_list->installEventFilter(this);
    footer->addWidget(cancel);
    footer->addWidget(save);
    m_root->addLayout(footer);

    applyScale();
    updateLegend(m_list);

    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        m_stack->setCurrentIndex(row);
        showSubPanes(m_list);
        updateCrumb();
        for (auto &refresh : m_refreshers)
            refresh();
    });

    auto doSave = [this] { if (onSave) onSave(this->values()); };
    auto doCancel = [this] { if (onCancel) onCancel(); };
    connect(save, &QPushButton::clicked, this, doSave);
    connect(cancel, &QPushButton::clicked, this, doCancel);
    auto *esc = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    esc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(esc, &QShortcut::activated, this, [this, doCancel] {
        if (m_list->hasFocus())
            doCancel();
        else
            focusList();
    });
    auto *ctrlS = new QShortcut(QKeySequence::Save, this);
    ctrlS->setContext(Qt::WidgetWithChildrenShortcut);
    connect(ctrlS, &QShortcut::activated, this, doSave);

    setFocusProxy(m_list);
}

// Dim the backdrop behind the page so every row reads clearly
void PanePage::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    QLinearGradient g(0, 0, 0, height());
    g.setColorAt(0.0, QColor(5, 8, 13, 215));
    g.setColorAt(1.0, QColor(5, 8, 13, 165));
    p.fillRect(rect(), g);
}

void PanePage::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    applyScale();
}

// Sizes follow the window: 1.0 at 1080p, larger on 4K, smaller on 720p
void PanePage::applyScale()
{
    const qreal wanted = height() > 0 ? qBound(0.8, height() / 1080.0, 2.2) : 1.0;
    const qreal s = std::round(wanted * 20.0) / 20.0; // steps of 5%, avoids restyling on every pixel
    // TV safe area: keep content away from the screen edges
    const int sideMargin = qMax(48, int(width() * 0.05));
    const int topMargin = qMax(32, int(height() * 0.05));
    m_root->setContentsMargins(sideMargin, topMargin, sideMargin, int(topMargin * 0.8));
    if (qFuzzyCompare(s, m_scale))
        return;
    m_scale = s;
    setProperty("uiScale", s);
    setStyleSheet(pageStyle(s));
    m_list->setFixedWidth(qRound(320 * s));
    m_cancel->setMinimumWidth(qRound(160 * s));
    m_save->setMinimumWidth(qRound(160 * s));
    for (QCheckBox *box : findChildren<QCheckBox *>())
        box->updateGeometry();
    m_list->doItemsLayout();
}

// "Proton  ›  Runtime" beside the page title
void PanePage::updateCrumb()
{
    const int row = m_list->currentRow();
    if (row < 0) {
        m_crumb->clear();
        return;
    }
    QString text = m_list->item(row)->text();
    if (m_list->item(row)->data(kSubRole).toBool()) {
        for (int i = row - 1; i >= 0; --i)
            if (!m_list->item(i)->data(kSubRole).toBool()) {
                text = m_list->item(i)->text() + "  \u203A  " + text;
                break;
            }
    }
    m_crumb->setText(text);
}

// What the keys do depends on where the focus is
void PanePage::updateLegend(QWidget *focused)
{
    QString text;
    const QString gap = "&nbsp;&nbsp;&nbsp;&nbsp;";
    if (focused == m_list) {
        text = cap("\u2191 \u2193") + " Category" + gap + cap("\u2192") + " / " + cap("Enter")
               + " Open" + gap + cap("Esc") + " Back";
    } else if (focused == m_cancel || focused == m_save) {
        text = cap("\u2190 \u2192") + " Choose" + gap + cap("Enter") + " Confirm" + gap
               + cap("\u2191") + " Settings";
    } else {
        text = cap("\u2191 \u2193") + " Move" + gap + cap("Enter") + " Edit / Toggle" + gap
               + cap("\u2190") + " Categories" + gap + cap("PgUp") + cap("PgDn") + " Switch category"
               + gap + cap("Esc") + " Categories";
    }
    m_legend->setText(text + gap + cap("Ctrl+S") + " Save");
}

// One setting: a card with the label on the left and the control on the right
QFrame *PanePage::addSetting(QWidget *label, QLayout *control, bool plain, Qt::Alignment labelAlign)
{
    auto *row = new QFrame;
    row->setObjectName("settingRow");
    row->setProperty("plain", plain);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(24, 12, 24, 12);
    layout->setSpacing(28);
    if (label)
        layout->addWidget(label, 4, labelAlign);
    control->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(control, label ? 6 : 1);
    addToPane(row);
    return row;
}

// New widgets go above the stretch that keeps the rows at the top
void PanePage::addToPane(QWidget *w)
{
    m_form->insertWidget(m_form->count() - 1, w);
}

// Category pane
void PanePage::pane(const QString &name)
{
    // Content keeps a readable width on wide screens instead of stretching edge to edge
    auto *holder = new QWidget;
    auto *holderLayout = new QHBoxLayout(holder);
    holderLayout->setContentsMargins(0, 0, 0, 0);
    auto *content = new QWidget;
    content->setMaximumWidth(1240);
    m_form = new QVBoxLayout(content);
    m_form->setContentsMargins(32, 28, 32, 32);
    m_form->setSpacing(10);
    m_form->addStretch(1);
    holderLayout->addWidget(content, 100);
    holderLayout->addStretch(1);

    auto *title = new QLabel(name.trimmed());
    title->setObjectName("paneTitle");
    title->setTextFormat(Qt::PlainText);
    addToPane(title);

    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(holder);
    m_stack->addWidget(scroll);
    scroll->setFocusPolicy(Qt::NoFocus);
    m_scrolls.push_back(scroll);
    m_rows.emplace_back();

    auto *item = new QListWidgetItem(name.trimmed());
    item->setData(kSubRole, name.startsWith(' ')); // leading spaces mark a sub-page
    m_list->addItem(item);
    if (m_list->count() == 1)
        m_list->setCurrentRow(0);
    showSubPanes(m_list);
    updateCrumb();
}

// Help text
void PanePage::note(const QString &text)
{
    auto *label = new QLabel(text);
    label->setWordWrap(true);
    label->setObjectName("note");
    addToPane(label);
}

// Text field
void PanePage::text(const QString &key, const QString &label, const QString &hint)
{
    auto *edit = new QLineEdit(m_values.value(key).toString());
    edit->setPlaceholderText(hint);
    addSetting(rowLabel(label), withTail(edit));
    addRow({edit});
    m_readers.push_back([key, edit](QJsonObject &o) { o.insert(key, edit->text().trimmed()); });
}

// Path field
void PanePage::path(const QString &key, const QString &label, bool directory,
                    const QString &filter, const QString &hint)
{
    auto *edit = new QLineEdit(m_values.value(key).toString());
    edit->setPlaceholderText(hint);
    auto *browse = new QPushButton("Browse");
    // Image fields get a thumbnail above, so it is in view when the field has focus
    if (filter.startsWith("Images")) {
        auto *thumb = new QLabel;
        thumb->setObjectName("thumb");
        thumb->setFixedHeight(160);
        addSetting(rowLabel(QString()), alone(thumb), true);
        auto show = [thumb](const QString &file) {
            const QPixmap image(Launcher::expandHome(file.trimmed()));
            if (image.isNull())
                thumb->setText("No preview");
            else
                thumb->setPixmap(image.scaled(480, 160, Qt::KeepAspectRatio,
                                              Qt::SmoothTransformation));
        };
        show(edit->text());
        connect(edit, &QLineEdit::textChanged, thumb, show);
    }
    addSetting(rowLabel(label), withTail(edit, browse));
    addRow({edit, browse});
    connect(browse, &QPushButton::clicked, this, [this, edit, label, directory, filter] {
        const QString start = QFileInfo(edit->text()).absolutePath();
        const QString chosen = directory
        ? QFileDialog::getExistingDirectory(this, label, start)
        : QFileDialog::getOpenFileName(this, label, start, filter);
        if (!chosen.isEmpty())
            edit->setText(chosen);
    });
    m_readers.push_back([key, edit](QJsonObject &o) { o.insert(key, edit->text().trimmed()); });
}

// Hidden text field
void PanePage::secret(const QString &key, const QString &label)
{
    auto *edit = new QLineEdit(m_values.value(key).toString());
    edit->setEchoMode(QLineEdit::Password);
    addSetting(rowLabel(label), withTail(edit));
    addRow({edit});
    m_readers.push_back([key, edit](QJsonObject &o) { o.insert(key, edit->text().trimmed()); });
}

// Read-only text row
QLabel *PanePage::status(const QString &label, const QString &text)
{
    auto *value = new QLabel(text);
    value->setObjectName("value");
    value->setWordWrap(true);
    addSetting(rowLabel(label), withTail(value), true);
    return value;
}

// Field that is not stored in the settings
QLineEdit *PanePage::field(const QString &label, const QString &hint, bool hidden)
{
    auto *edit = new QLineEdit;
    edit->setPlaceholderText(hint);
    if (hidden)
        edit->setEchoMode(QLineEdit::Password);
    addSetting(rowLabel(label), withTail(edit));
    addRow({edit});
    return edit;
}

// Button row
QPushButton *PanePage::button(const QString &label)
{
    auto *action = new QPushButton(label);
    action->setObjectName("rowButton");
    addSetting(nullptr, alone(action), true);
    addRow({action});
    return action;
}

// Checkbox
void PanePage::check(const QString &key, const QString &label)
{
    auto *box = new SwitchRow(label);
    box->setChecked(m_values.value(key).toBool());
    addSetting(nullptr, alone(box));
    addRow({box});
    m_readers.push_back([key, box](QJsonObject &o) { o.insert(key, box->isChecked()); });
}

// Drop-down
void PanePage::choice(const QString &key, const QString &label,
                      const QList<QPair<QString, QString>> &items)
{
    auto *combo = new QComboBox;
    // Size to the row, not to the longest entry (long prefix names made this box wider than the others)
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength(8);
    combo->view()->setTextElideMode(Qt::ElideMiddle);
    for (const auto &item : items)
        combo->addItem(item.first, item.second);
    combo->setCurrentIndex(qMax(0, combo->findData(m_values.value(key).toString())));
    addSetting(rowLabel(label), withTail(combo));
    addRow({combo});
    m_readers.push_back(
        [key, combo](QJsonObject &o) { o.insert(key, combo->currentData().toString()); });
}

// Default, on or off field
void PanePage::toggle(const QString &key, const QString &label)
{
    choice(key, label, {{"Use default", ""}, {"On", "on"}, {"Off", "off"}});
}

// Multi-line field
void PanePage::multiline(const QString &key, const QString &label, const QString &hint)
{
    auto *edit = new QPlainTextEdit(m_values.value(key).toString());
    edit->setPlaceholderText(hint);
    edit->setTabChangesFocus(true);
    edit->setMinimumHeight(180);
    addSetting(rowLabel(label), withTail(edit), false, Qt::AlignTop);
    addRow({edit});
    m_readers.push_back([key, edit](QJsonObject &o) { o.insert(key, edit->toPlainText()); });
}

// Read-only preview
void PanePage::preview(const QString &label, std::function<QString(const QJsonObject &)> make)
{
    auto *view = new QPlainTextEdit;
    view->setReadOnly(true);
    view->setMinimumHeight(260);
    view->setTabChangesFocus(true);
    addSetting(rowLabel(label), withTail(view), false, Qt::AlignTop);
    addRow({view});
    m_refreshers.push_back([this, view, make] { view->setPlainText(make(values())); });
}

// Keyboard row registration
void PanePage::addRow(const Row &row)
{
    for (QWidget *w : row)
        w->installEventFilter(this);
    m_rows.back().append(row);
}

// Category focus
void PanePage::focusList()
{
    m_list->setFocus(Qt::OtherFocusReason);
}

// Field focus
void PanePage::focusRow(int row)
{
    const int pane = m_stack->currentIndex();
    const QList<Row> &rows = m_rows.at(pane);
    if (rows.isEmpty())
        return;
    m_lastRow = qBound(0, row, int(rows.size()) - 1);
    QWidget *w = rows.at(m_lastRow).first();
    w->setFocus(Qt::OtherFocusReason);
    if (m_lastRow == 0) {
        m_scrolls.at(pane)->verticalScrollBar()->setValue(0);
    } else {
        QWidget *card = settingRowOf(w);
        m_scrolls.at(pane)->ensureWidgetVisible(card ? card : w, 0, 48);
    }
}

// Category step
void PanePage::switchPane(int step)
{
    focusList();
    m_list->setCurrentRow(qBound(0, m_list->currentRow() + step, m_list->count() - 1));
    m_lastRow = 0;
}

// Field position
bool PanePage::locate(QWidget *w, int *row, int *column) const
{
    const QList<Row> &rows = m_rows.at(m_stack->currentIndex());
    for (int i = 0; i < rows.size(); ++i) {
        const int c = int(rows.at(i).indexOf(w));
        if (c >= 0) {
            *row = i;
            *column = c;
            return true;
        }
    }
    return false;
}

// Keyboard navigation
bool PanePage::eventFilter(QObject *watched, QEvent *event)
{
    // Focus lights up the row card around the control and updates the key legend
    if (event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut) {
        auto *w = qobject_cast<QWidget *>(watched);
        const bool in = event->type() == QEvent::FocusIn;
        if (QWidget *card = w ? settingRowOf(w) : nullptr) {
            card->setProperty("active", in);
            card->style()->unpolish(card);
            card->style()->polish(card);
        }
        if (in && w)
            updateLegend(w);
        return false;
    }
    if (event->type() != QEvent::KeyPress)
        return QWidget::eventFilter(watched, event);

    auto *key = static_cast<QKeyEvent *>(event);
    if (key->modifiers() != Qt::NoModifier && key->modifiers() != Qt::KeypadModifier)
        return false;
    
    auto *w = static_cast<QWidget *>(watched);
    const int k = key->key();
    const bool enter = k == Qt::Key_Return || k == Qt::Key_Enter;
    
    if (k == Qt::Key_PageUp || k == Qt::Key_PageDown) {
        switchPane(k == Qt::Key_PageUp ? -1 : 1);
        return true;
    }
    
    if (w == m_list) {
        if (k == Qt::Key_Right || enter) {
            focusRow(0);
            return true;
        }
        return false;
    }
    
    if (w == m_cancel || w == m_save) {
        if (enter)
            static_cast<QPushButton *>(w)->click();
        else if (k == Qt::Key_Left)
            w == m_save ? m_cancel->setFocus() : focusList();
        else if (k == Qt::Key_Right)
            m_save->setFocus();
        else if (k == Qt::Key_Up)
            focusRow(m_lastRow);
        else
            return false;
        return true;
    }
    
    int row = 0, column = 0;
    if (!locate(w, &row, &column))
        return false;
    m_lastRow = row;
    const Row current = m_rows.at(m_stack->currentIndex()).at(row);
    const int last = int(m_rows.at(m_stack->currentIndex()).size()) - 1;
    
    auto up = [&] { if (row > 0) focusRow(row - 1); };
    auto down = [&] { row < last ? focusRow(row + 1) : m_save->setFocus(); };
    auto left = [&] { column > 0 ? current.at(column - 1)->setFocus() : focusList(); };
    auto right = [&] { if (column + 1 < current.size()) current.at(column + 1)->setFocus(); };
    
    if (auto *area = qobject_cast<QPlainTextEdit *>(w)) {
        QTextCursor cursor = area->textCursor();
        if (k == Qt::Key_Up && !cursor.movePosition(QTextCursor::Up))
            up();
        else if (k == Qt::Key_Down && !cursor.movePosition(QTextCursor::Down))
            down();
        else if (k == Qt::Key_Left && cursor.atStart() && !cursor.hasSelection())
            left();
        else
            return false;
        return true;
    }
    
    if (auto *edit = qobject_cast<QLineEdit *>(w)) {
        if (k == Qt::Key_Left && (edit->cursorPosition() > 0 || edit->hasSelectedText()))
            return false;
        if (k == Qt::Key_Right
            && (edit->cursorPosition() < edit->text().size() || edit->hasSelectedText()))
            return false;
        if (enter) {
            down();
            return true;
        }
    }
    
    if (enter) {
        if (auto *box = qobject_cast<QCheckBox *>(w))
            box->toggle();
        else if (auto *combo = qobject_cast<QComboBox *>(w))
            combo->showPopup();
        else if (auto *button = qobject_cast<QPushButton *>(w))
            button->click();
        return true;
    }
    
    switch (k) {
        case Qt::Key_Up: up(); return true;
        case Qt::Key_Down: down(); return true;
        case Qt::Key_Left: left(); return true;
        case Qt::Key_Right: right(); return true;
        default: return false;
    }
}

// Form values
QJsonObject PanePage::values() const
{
    QJsonObject out = m_values;
    for (const auto &read : m_readers)
        read(out);
    return out;
}

namespace {
    const char *kExe = "Programs (*.exe *.EXE *.bat *.BAT *.msi *.MSI);;All files (*)";
    const char *kImages = "Images (*.png *.jpg *.jpeg *.webp)";
    const char *kVideos = "Videos (*.mp4 *.mkv *.webm *.mov *.avi);;All files (*)";
    const char *kSounds = "Sounds (*.wav);;All files (*)";
    const char *kEnvHint = "NAME=value, one per line";
    
    // Panes of Proton, umu and driver options, generated from the launcher's option table
    const char *kOptionGroups[] = {"Runtime", "Compatibility", "Graphics", "Input and audio", "Debug"};
    
    void addProtonOptions(PanePage *p, const QString &group, bool perGame)
    {
        for (const ProtonOption &o : Launcher::protonOptions()) {
            if (o.group != group)
                continue;
            switch (o.kind) {
                case ProtonOption::Toggle:
                    perGame ? p->toggle(o.key, o.label) : p->check(o.key, o.label);
                    break;
                case ProtonOption::Text:
                    p->text(o.key, o.label, o.hint);
                    break;
                case ProtonOption::Choice: {
                    QList<QPair<QString, QString>> items;
                    for (const ProtonOption::ChoiceItem &choice : o.choices)
                        items.append(qMakePair(choice.label, choice.value));
                    p->choice(o.key, o.label, items);
                    break;
                }
            }
        }
    }
}

// Settings fields
PanePage *makeSettingsPage(const QJsonObject &settings, int missingCount,
                           std::function<int()> removeMissing)
{
    auto *p = new PanePage("Settings", settings);
    
    p->pane("Proton");
    p->path("umuRun", "umu-run executable", false);
    p->path("protonPath", "Default Proton folder", true);
    p->path("steamrt", "Steam Linux Runtime (steamrt) folder", true);
    p->path("prefixRoot", "Prefix root", true, {}, "Each game gets <game>-<date> in here");
    
    for (const char *group : kOptionGroups) {
        p->pane("      " + QString(group)); // indented: Proton sub-page
        addProtonOptions(p, group, false);
        if (QString(group) == "Runtime")
            p->text("store", "Default STORE");
    }
    
    p->pane("Gamescope");
    p->check("gamescope", "Run games in gamescope");
    p->path("gamescopeBin", "gamescope executable", false);
    p->text("gsWidth", "Output width", "1920");
    p->text("gsHeight", "Output height", "1080");
    p->text("gsGameWidth", "Game width");
    p->text("gsGameHeight", "Game height");
    p->text("gsRefresh", "Refresh limit");
    p->choice("gsFilter", "Upscale filter",
              {{"Default", ""}, {"FSR", "fsr"}, {"NIS", "nis"}, {"Nearest", "nearest"},
              {"Linear", "linear"}});
    p->text("gsSharpness", "Sharpness");
    p->check("gsFullscreen", "Fullscreen");
    p->check("gsBorderless", "Borderless");
    p->check("gsVrr", "Adaptive sync");
    p->check("gsHdr", "HDR");
    p->check("gsGrab", "Force grab cursor");
    p->text("gsExtra", "Extra arguments");
    
    p->pane("Overrides");
    p->check("mangohud", "MangoHud");
    p->check("gamemode", "GameMode");
    p->text("wrapper", "Command wrapper");
    p->multiline("env", "Global exports", kEnvHint);
    
    p->pane("Emulators");
    p->note("Empty uses the default shown in grey. {rom} marks where the game file goes.");
    for (const Systems::Info &info : Systems::all()) {
        if (QString(info.id) == "other")
            continue;
        const QString command = QString::fromLatin1(info.command);
        QString hint = "Not set";
        if (!command.isEmpty()) {
            const QStringList parts = QProcess::splitCommand(command);
            const bool found = !parts.isEmpty()
            && !QStandardPaths::findExecutable(parts.first()).isEmpty();
            hint = command + (found ? "" : "  (not installed)");
        }
        p->path("emu_" + QString::fromLatin1(info.id), QString::fromLatin1(info.label), false,
                "All files (*)", hint);
    }
    p->text("steamCmd", "Steam command", "steam");
    
    p->pane("Epic Games");
    p->path("legendaryCmd", "Legendary program", false, "All files (*)", "legendary");
    p->note("Open the login page, sign in, then paste the authorization code.");
    const QString saved = Epic::cachedAccount();
    QLabel *account = p->status(
        "Account", saved.isEmpty() ? "Not checked"
        : "Saved login: " + saved);
    QLineEdit *code = p->field("Authorization code", "paste it here", true);
    QPushButton *openLogin = p->button("1. Open the Epic login page");
    QPushButton *logIn = p->button("2. Log in with the code");
    QPushButton *logOut = p->button("Log out");
    QPushButton *check = p->button("Check login status");
    
    auto refresh = [p, account] {
        account->setText("Checking...");
        Epic::status(p->values(), p, [account](const QString &name, const QString &error) {
            account->setText(!error.isEmpty() ? error
            : name.isEmpty() ? "Not logged in"
            : "Logged in as " + name);
        });
    };
    QObject::connect(check, &QPushButton::clicked, p, refresh);
    QObject::connect(openLogin, &QPushButton::clicked, p, [account] {
        if (!QDesktopServices::openUrl(QUrl(QString::fromLatin1(Epic::kLoginUrl))))
            account->setText("Could not open a browser. Open " + QString::fromLatin1(Epic::kLoginUrl)
            + " on any device and copy the code.");
    });
    QObject::connect(logIn, &QPushButton::clicked, p, [p, account, code, refresh] {
        account->setText("Logging in...");
        Epic::login(p->values(), p, code->text(), [account, code, refresh](bool ok, const QString &message) {
            if (ok)
                code->clear();
            account->setText(ok ? "Logged in" : "Login failed: " + message);
            if (ok)
                refresh();
        });
    });
    QObject::connect(logOut, &QPushButton::clicked, p, [p, account, refresh] {
        Epic::logout(p->values(), p, [account, refresh](bool ok, const QString &message) {
            if (ok)
                refresh();
            else
                account->setText("Log out failed: " + message);
        });
    });
    
    p->pane("Library");
    QLabel *moved = p->status(
        "Moved files",
        missingCount == 0 ? QString("None")
        : QString("%1 game(s) with a moved or deleted file").arg(missingCount));
    QPushButton *clearMoved = p->button("Remove all moved games");
    clearMoved->setEnabled(missingCount > 0 && removeMissing);
    QObject::connect(clearMoved, &QPushButton::clicked, p, [moved, clearMoved, removeMissing] {
        const int removed = removeMissing();
        if (removed < 0)
            return;
        moved->setText(QString("Removed %1 game(s).").arg(removed));
        clearMoved->setEnabled(false);
    });
    
    p->pane("Artwork");
    p->secret("sgdbKey", "SteamGridDB API key");
    p->check("sgdbAuto", "Download artwork when games are added");
    
    p->pane("Interface");
    p->check("fullscreen", "Start fullscreen");
    p->check("noSounds", "Mute sound effects");
    p->text("soundVolume", "Sound volume", "70");
    p->path("soundClick", "Button click sound", false, kSounds);
    p->path("soundStart", "Startup sound", false, kSounds);
    p->path("soundClose", "Close sound", false, kSounds);
    p->path("startupVideo", "Startup animation video", false, kVideos);
    p->path("exitVideo", "Exit animation video", false, kVideos);
    p->check("exitPlaysStartup", "Play the startup video on exit too");
    p->check("videoWithSound", "Play sounds with the videos");
    
    p->pane("Power");
    p->text("quitCmd", "Quit command");
    p->text("poweroffCmd", "Power off command", "systemctl poweroff");
    p->text("rebootCmd", "Reboot command", "systemctl reboot");
    return p;
}

// Game configuration fields
PanePage *makeGamePage(const QJsonObject &settings, const QJsonObject &game)
{
    auto *p = new PanePage("Configure " + game.value("name").toString(), game);
    
    p->pane("General");
    p->text("name", "Name");
    const QString kind = Launcher::type(game);
    if (kind == "steam") {
        p->text("appId", "Steam App ID");
    } else if (kind == "epic") {
        p->text("appId", "Epic app name");
        p->text("args", "Arguments");
    } else {
        if (kind == "rom") {
            p->path("exe", "ROM file", false);
            p->text("emulator", "Emulator command");
        } else if (kind == "native") {
            p->path("exe", "Program or command", false);
        } else {
            p->path("exe", "Executable", false, kExe);
        }
        if (kind == "rom" || kind == "native") {
            QList<QPair<QString, QString>> systems{{"Automatic", ""}};
            if (kind == "native")
                systems.append(qMakePair(QString("Not emulated"), QString("none")));
            for (const Systems::Info &s : Systems::all())
                systems.append(qMakePair(QString(s.label), QString(s.id)));
            p->choice("system", "Console category", systems);
        }
        p->path("workDir", "Working directory", true);
        p->text("args", "Arguments");
    }
    
    p->pane("Artwork");
    p->path("portrait", "Portrait cover", false, kImages);
    p->path("landscape", "Landscape cover", false, kImages);
    p->path("logo", "Logo", false, kImages);
    p->path("hero", "Background", false, kImages);
    
    if (kind == "windows" || kind == "epic") {
        p->pane("Proton");
        p->path("protonPath", "Proton override", true);
        // Switch to any prefix already in the prefix root, or start a fresh one for this game
        const QString current = game.value("prefixName").toString();
        QList<QPair<QString, QString>> prefixes;
        QSet<QString> seen;
        auto addPrefix = [&](const QString &label, const QString &name) {
            if (name.isEmpty() || seen.contains(name))
                return;
            seen.insert(name);
            prefixes.append(qMakePair(label, name));
        };
        addPrefix(current + "  (current)", current);
        for (const QString &name : Launcher::prefixNames(settings))
            addPrefix(name, name);
        const QString fresh = Launcher::defaultPrefixName(game.value("name").toString(),
                                                          QDate::currentDate());
        addPrefix("New prefix: " + fresh, fresh);
        if (!prefixes.isEmpty())
            p->choice("prefixName", "Wine prefix", prefixes);
        p->path("prefix", "Prefix override (any folder)", true);
        p->text("gameId", "GAMEID", "umu-default");
        p->text("store", "STORE");
        p->choice("protonVerb", "Proton verb",
                  {{"Default", ""}, {"run", "run"},
                  {"runinprefix", "runinprefix"}});
        for (const char *group : kOptionGroups) {
            p->pane("      " + QString(group));
            addProtonOptions(p, group, true);
        }
    }
    
    if (kind != "steam") {
        p->pane("Display");
        p->toggle("gamescope", "Gamescope");
        p->text("gamescopeArgs", "Gamescope arguments");
        p->toggle("mangohud", "MangoHud");
        p->toggle("gamemode", "GameMode");
        
        p->pane("Environment");
        p->multiline("env", "Exports", kEnvHint);
        p->text("wrapper", "Command wrapper");
    }
    
    p->pane("Launch preview");
    p->preview("What will run", [settings](const QJsonObject &g) {
        return Launcher::describe(Launcher::build(settings, g));
    });
    return p;
}
