#include "pages.h"
#include "epic.h"
#include "core.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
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
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QTextCursor>
#include <QVBoxLayout>

namespace {
    
    // Settings switch: the whole row is one control, label on the left, pill on the right
    class SwitchRow : public QCheckBox {
    public:
        explicit SwitchRow(const QString &text) : QCheckBox(text)
        {
            setCursor(Qt::PointingHandCursor);
            setMinimumHeight(58);
        }
        QSize sizeHint() const override
        {
            return QSize(QFontMetrics(font()).horizontalAdvance(text()) + 140, 58);
        }
        QSize minimumSizeHint() const override { return QSize(220, 58); }
        
    protected:
        // The whole row is the switch. The default only reacts over the label text, so clicking
        // the pill or the empty space did nothing.
        bool hitButton(const QPoint &pos) const override { return rect().contains(pos); }
        
        void paintEvent(QPaintEvent *) override
        {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
            p.setPen(QPen(hasFocus() ? QColor("#66c0ff") : QColor(255, 255, 255, 16), 2));
            p.setBrush(hasFocus() ? QColor(26, 159, 255, 55) : QColor(10, 14, 20, 150));
            p.drawRoundedRect(r, 12, 12);
            
            QFont f = font();
            f.setPixelSize(18);
            p.setFont(f);
            p.setPen(QColor("#e8eef5"));
            const QRectF textArea = r.adjusted(22, 0, -96, 0);
            p.drawText(textArea, Qt::AlignVCenter | Qt::AlignLeft,
                       QFontMetrics(f).elidedText(text(), Qt::ElideRight, int(textArea.width())));
            
            const QRectF pill(r.right() - 72, r.center().y() - 15, 54, 30);
            p.setPen(Qt::NoPen);
            p.setBrush(isChecked() ? QColor("#1a9fff") : QColor("#3a4a5e"));
            p.drawRoundedRect(pill, 15, 15);
            const qreal knob = 24;
            const qreal x = isChecked() ? pill.right() - knob - 3 : pill.left() + 3;
            p.setBrush(Qt::white);
            p.drawEllipse(QRectF(x, pill.center().y() - knob / 2, knob, knob));
        }
    };
    
    // Every field ends at the same x; the space after it holds Browse (or nothing)
    const int kTailWidth = 120;
    
    QHBoxLayout *withTail(QWidget *field, QWidget *tail = nullptr)
    {
        if (!tail)
            tail = new QWidget;
        tail->setFixedWidth(kTailWidth);
        auto *row = new QHBoxLayout;
        row->setSpacing(12);
        row->addWidget(field, 1);
        row->addWidget(tail);
        return row;
    }
    
    // Fixed-width label column so every field starts at the same x
    QLabel *rowLabel(const QString &text)
    {
        auto *label = new QLabel(text);
        label->setObjectName("rowLabel");
        label->setWordWrap(true);
        label->setFixedWidth(260);
        return label;
    }
    
    const char *kPageStyle =
    "QLabel#heading { font-size: 38px; font-weight: 700; padding: 0 0 4px 4px; }"
    "QLabel#rowLabel { color: #c4d1e0; font-size: 18px; }"
    "QLabel#note { color: #8fa3b8; font-size: 15px; padding: 0 0 4px 0; }"
    "QListWidget { background: rgba(10,14,20,200); border: 2px solid transparent;"
    " border-radius: 16px; padding: 12px; outline: none; font-size: 21px; }"
    "QListWidget:focus { border-color: #66c0ff; }"
    "QListWidget::item { padding: 16px 20px; margin: 2px 0; border-radius: 12px; }"
    "QListWidget::item:selected { background: #1a9fff; color: white; }"
    "QScrollArea { background: rgba(20,28,38,215); border: none; border-radius: 16px; }"
    "QLineEdit, QPlainTextEdit, QComboBox { background: rgba(10,14,20,230);"
    " border: 2px solid #2b3a4d; border-radius: 12px; padding: 11px 16px; font-size: 18px;"
    " selection-background-color: #1a9fff; }"
    "QPlainTextEdit { font-family: monospace; font-size: 16px; }"
    "QLineEdit:focus, QPlainTextEdit:focus, QComboBox:focus"
    " { border-color: #66c0ff; background: rgba(14,24,36,245); }"
    "QComboBox::drop-down { border: none; width: 38px; }"
    "QComboBox QAbstractItemView { background: #1b2430; border: 1px solid #2b3a4d;"
    " selection-background-color: #1a9fff; outline: none; padding: 6px; font-size: 18px; }"
    "QPushButton { background: rgba(50,65,85,210); border: 2px solid transparent;"
    " border-radius: 12px; padding: 11px 26px; font-size: 18px; }"
    "QPushButton:hover { border-color: #3a8fd0; }"
    "QPushButton:focus { border-color: #66c0ff; }"
    "QPushButton:disabled { color: #6b7b8d; background: rgba(40,52,68,140); }"
    "QPushButton#primary { background: #1a9fff; color: white; font-weight: 600; }"
    "QPushButton#primary:focus { border-color: white; }"
    "QPushButton#rowButton { text-align: left; padding: 14px 22px; }"
    "QScrollBar:vertical { background: transparent; width: 14px; margin: 16px 4px; }"
    "QScrollBar::handle:vertical { background: #3a4a5e; border-radius: 5px; min-height: 48px; }"
    "QScrollBar::handle:vertical:hover { background: #4d6178; }"
    "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
    "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }";
    
    // Indented panes are sub-pages: shown only while their parent or a sibling is selected
    void showSubPanes(QListWidget *list)
    {
        QList<int> parents;
        for (int i = 0, parent = 0; i < list->count(); ++i) {
            if (!list->item(i)->text().startsWith(' '))
                parent = i;
            parents << parent;
        }
        const int open = parents.value(list->currentRow(), -1);
        for (int i = 0; i < list->count(); ++i)
            list->item(i)->setHidden(parents.at(i) != i && parents.at(i) != open);
    }
}

// Two-pane layout
PanePage::PanePage(const QString &title, const QJsonObject &values, QWidget *parent)
: QWidget(parent), m_values(values)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(72, 48, 72, 40);
    root->setSpacing(20);
    
    auto *heading = new QLabel(title);
    heading->setObjectName("heading");
    heading->setTextFormat(Qt::PlainText);
    root->addWidget(heading);
    
    auto *body = new QHBoxLayout;
    body->setSpacing(24);
    m_list = new QListWidget;
    m_list->setFixedWidth(300);
    m_stack = new QStackedWidget;
    body->addWidget(m_list);
    body->addWidget(m_stack, 1);
    root->addLayout(body, 1);
    
    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(14);
    buttons->addStretch();
    auto *cancel = new QPushButton("Back");
    auto *save = new QPushButton("Save");
    save->setObjectName("primary");
    cancel->setMinimumWidth(150);
    save->setMinimumWidth(150);
    m_cancel = cancel;
    m_save = save;
    cancel->installEventFilter(this);
    save->installEventFilter(this);
    m_list->installEventFilter(this);
    buttons->addWidget(cancel);
    buttons->addWidget(save);
    root->addLayout(buttons);
    
    setStyleSheet(QString::fromLatin1(kPageStyle));
    
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        m_stack->setCurrentIndex(row);
        showSubPanes(m_list);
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

// Category pane
void PanePage::pane(const QString &name)
{
    // Content keeps a readable width on wide screens instead of stretching edge to edge
    auto *holder = new QWidget;
    auto *holderLayout = new QHBoxLayout(holder);
    holderLayout->setContentsMargins(0, 0, 0, 0);
    auto *content = new QWidget;
    content->setMaximumWidth(1080);
    m_form = new QFormLayout(content);
    m_form->setContentsMargins(36, 32, 36, 32);
    m_form->setRowWrapPolicy(QFormLayout::DontWrapRows);
    m_form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_form->setVerticalSpacing(16);
    m_form->setHorizontalSpacing(28);
    m_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    holderLayout->addWidget(content, 100);
    holderLayout->addStretch(1);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(holder);
    m_stack->addWidget(scroll);
    scroll->setFocusPolicy(Qt::NoFocus);
    m_scrolls.push_back(scroll);
    m_rows.emplace_back();
    m_list->addItem(name);
    if (m_list->count() == 1)
        m_list->setCurrentRow(0);
    showSubPanes(m_list);
}

// Help text
void PanePage::note(const QString &text)
{
    auto *label = new QLabel(text);
    label->setWordWrap(true);
    label->setObjectName("note");
    m_form->addRow(label);
}

// Text field
void PanePage::text(const QString &key, const QString &label, const QString &hint)
{
    auto *edit = new QLineEdit(m_values.value(key).toString());
    edit->setPlaceholderText(hint);
    m_form->addRow(rowLabel(label), withTail(edit));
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
        thumb->setFixedHeight(160);
        m_form->addRow(rowLabel(QString()), thumb);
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
    m_form->addRow(rowLabel(label), withTail(edit, browse));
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
    m_form->addRow(rowLabel(label), withTail(edit));
    addRow({edit});
    m_readers.push_back([key, edit](QJsonObject &o) { o.insert(key, edit->text().trimmed()); });
}

// Read-only text row
QLabel *PanePage::status(const QString &label, const QString &text)
{
    auto *value = new QLabel(text);
    value->setWordWrap(true);
    m_form->addRow(rowLabel(label), withTail(value));
    return value;
}

// Field that is not stored in the settings
QLineEdit *PanePage::field(const QString &label, const QString &hint, bool hidden)
{
    auto *edit = new QLineEdit;
    edit->setPlaceholderText(hint);
    if (hidden)
        edit->setEchoMode(QLineEdit::Password);
    m_form->addRow(rowLabel(label), withTail(edit));
    addRow({edit});
    return edit;
}

// Button row
QPushButton *PanePage::button(const QString &label)
{
    auto *action = new QPushButton(label);
    action->setObjectName("rowButton");
    m_form->addRow(withTail(action));
    addRow({action});
    return action;
}

// Checkbox
void PanePage::check(const QString &key, const QString &label)
{
    auto *box = new SwitchRow(label);
    box->setChecked(m_values.value(key).toBool());
    m_form->addRow(withTail(box));
    addRow({box});
    m_readers.push_back([key, box](QJsonObject &o) { o.insert(key, box->isChecked()); });
}

// Drop-down
void PanePage::choice(const QString &key, const QString &label,
                      const QList<QPair<QString, QString>> &items)
{
    auto *combo = new QComboBox;
    for (const auto &item : items)
        combo->addItem(item.first, item.second);
    combo->setCurrentIndex(qMax(0, combo->findData(m_values.value(key).toString())));
    m_form->addRow(rowLabel(label), withTail(combo));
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
    m_form->addRow(rowLabel(label), withTail(edit));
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
    m_form->addRow(rowLabel(label), withTail(view));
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
    if (m_lastRow == 0)
        m_scrolls.at(pane)->verticalScrollBar()->setValue(0);
    else
        m_scrolls.at(pane)->ensureWidgetVisible(w, 0, 60);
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
    p->path("steamrt4", "steamrt4 folder", true);
    p->path("prefixRoot", "Prefix root", true);
    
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
        p->path("prefix", "Prefix override", true);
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
