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

// Two-pane layout
PanePage::PanePage(const QString &title, const QJsonObject &values, QWidget *parent)
    : QWidget(parent), m_values(values)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(60, 40, 60, 30);

    auto *heading = new QLabel(title);
    heading->setObjectName("heading");
    heading->setTextFormat(Qt::PlainText);
    root->addWidget(heading);

    auto *body = new QHBoxLayout;
    m_list = new QListWidget;
    m_list->setFixedWidth(260);
    m_stack = new QStackedWidget;
    body->addWidget(m_list);
    body->addWidget(m_stack, 1);
    root->addLayout(body, 1);

    auto *buttons = new QHBoxLayout;
    buttons->addStretch();
    auto *cancel = new QPushButton("Back (Esc)");
    auto *save = new QPushButton("Save (Ctrl+S)");
    m_cancel = cancel;
    m_save = save;
    cancel->installEventFilter(this);
    save->installEventFilter(this);
    m_list->installEventFilter(this);
    buttons->addWidget(cancel);
    buttons->addWidget(save);
    root->addLayout(buttons);

    auto *help = new QLabel("Up/Down move    Right/Enter open    Left/Esc back    "
                            "PgUp/PgDn category    Ctrl+S save");
    help->setObjectName("note");
    root->addWidget(help);

    setStyleSheet(
        "QListWidget { border: 2px solid transparent; }"
        "QListWidget:focus { border-color: #66c0ff; }"
        "QCheckBox { padding: 6px; border: 2px solid transparent; border-radius: 6px; }"
        "QCheckBox:focus { border-color: #1a9fff; background: rgba(26,159,255,60); }"
        "QLineEdit:focus, QPlainTextEdit:focus, QComboBox:focus, QPushButton:focus"
        " { border: 2px solid #66c0ff; }");

    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        m_stack->setCurrentIndex(row);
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
    auto *content = new QWidget;
    m_form = new QFormLayout(content);
    m_form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    m_form->setVerticalSpacing(14);
    m_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setWidget(content);
    m_stack->addWidget(scroll);
    scroll->setFocusPolicy(Qt::NoFocus);
    m_scrolls.push_back(scroll);
    m_rows.emplace_back();
    m_list->addItem(name);
    if (m_list->count() == 1)
        m_list->setCurrentRow(0);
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
    m_form->addRow(label, edit);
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
    auto *row = new QHBoxLayout;
    row->addWidget(edit, 1);
    row->addWidget(browse);
    m_form->addRow(label, row);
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
    m_form->addRow(label, edit);
    addRow({edit});
    m_readers.push_back([key, edit](QJsonObject &o) { o.insert(key, edit->text().trimmed()); });
}

// Read-only text row
QLabel *PanePage::status(const QString &label, const QString &text)
{
    auto *value = new QLabel(text);
    value->setWordWrap(true);
    m_form->addRow(label, value);
    return value;
}

// Field that is not stored in the settings
QLineEdit *PanePage::field(const QString &label, const QString &hint, bool hidden)
{
    auto *edit = new QLineEdit;
    edit->setPlaceholderText(hint);
    if (hidden)
        edit->setEchoMode(QLineEdit::Password);
    m_form->addRow(label, edit);
    addRow({edit});
    return edit;
}

// Button row
QPushButton *PanePage::button(const QString &label)
{
    auto *action = new QPushButton(label);
    m_form->addRow(action);
    addRow({action});
    return action;
}

// Checkbox
void PanePage::check(const QString &key, const QString &label)
{
    auto *box = new QCheckBox(label);
    box->setChecked(m_values.value(key).toBool());
    m_form->addRow(box);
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
    m_form->addRow(label, combo);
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
    edit->setMinimumHeight(160);
    m_form->addRow(label, edit);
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
    m_form->addRow(label, view);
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
const char *kExe = "Programs (*.exe *.bat *.msi);;All files (*)";
const char *kImages = "Images (*.png *.jpg *.jpeg *.webp)";
const char *kVideos = "Videos (*.mp4 *.mkv *.webm *.mov *.avi);;All files (*)";
const char *kSounds = "Sounds (*.wav);;All files (*)";
const char *kEnvHint = "One per line, for example:\nDXVK_HUD=fps\nexport WINEDLLOVERRIDES=\"dinput8=n,b\"";
}

// Settings fields
PanePage *makeSettingsPage(const QJsonObject &settings, int missingCount,
                           std::function<int()> removeMissing)
{
    auto *p = new PanePage("Settings", settings);

    p->pane("Paths");
    p->path("umuRun", "umu-run executable", false);
    p->path("protonPath", "Default Proton folder", true);
    p->note("You can also type a name umu understands, such as GE-Proton. "
            "Empty means UMU-Proton. A folder path pins one version.");
    p->path("steamrt4", "steamrt4 folder", true);
    p->note("umu has no documented option for this, so saving links "
            "~/.local/share/umu/steamrt4 to your folder. A real folder there is never deleted. "
            "Your Proton build decides which runtime it actually uses.");
    p->path("prefixRoot", "Prefix root", true);
    p->note("Each game gets its own prefix under this folder. Empty uses umu's default.");

    p->pane("Proton and umu");
    p->check("noRuntimeUpdate", "No runtime updates (UMU_RUNTIME_UPDATE=0)");
    p->check("noFixes", "Disable protonfixes");
    p->check("umuLog", "umu debug log");
    p->check("protonLog", "Proton log");
    p->check("noEsync", "Disable esync");
    p->check("noFsync", "Disable fsync");
    p->check("wined3d", "Use WineD3D instead of DXVK");
    p->check("wayland", "Proton native Wayland (needs a build that supports it)");
    p->text("store", "Default STORE", "egs, gog, ...");

    p->pane("Gamescope");
    p->check("gamescope", "Run games in gamescope");
    p->path("gamescopeBin", "gamescope executable", false);
    p->text("gsWidth", "Output width", "1920");
    p->text("gsHeight", "Output height", "1080");
    p->text("gsGameWidth", "Game width", "same as output");
    p->text("gsGameHeight", "Game height", "same as output");
    p->text("gsRefresh", "Refresh limit", "unlimited");
    p->choice("gsFilter", "Upscale filter",
              {{"Default", ""}, {"FSR", "fsr"}, {"NIS", "nis"}, {"Nearest", "nearest"},
               {"Linear", "linear"}});
    p->text("gsSharpness", "Sharpness (0-20, 0 is sharpest)");
    p->check("gsFullscreen", "Fullscreen");
    p->check("gsBorderless", "Borderless");
    p->check("gsVrr", "Adaptive sync");
    p->check("gsHdr", "HDR");
    p->check("gsGrab", "Force grab cursor");
    p->text("gsExtra", "Extra arguments");

    p->pane("Overrides");
    p->check("mangohud", "MangoHud");
    p->check("gamemode", "GameMode");
    p->text("wrapper", "Command wrapper", "e.g. taskset -c 0-7");
    p->multiline("env", "Global exports", kEnvHint);

    p->pane("Emulators");
    p->note("Choose the emulator for each console with Browse, or type a command. A field "
            "left empty uses the default shown in grey. {rom} marks where the game file goes "
            "in a command, otherwise it is added at the end. Example: "
            "retroarch -L /path/to/core.so {rom}");
    for (const Systems::Info &info : Systems::all()) {
        if (QString(info.id) == "other")
            continue;
        const QString command = QString::fromLatin1(info.command);
        QString hint = "no default, choose an emulator";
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
    p->note("For Flatpak Steam use: flatpak run com.valvesoftware.Steam");

    p->pane("Artwork");
    p->secret("sgdbKey", "SteamGridDB API key");
    p->note("Create a free key at steamgriddb.com under Preferences, API. "
            "It is stored in plain text in the library database, readable only by your user.");
    p->check("sgdbAuto", "Download artwork when games are added");

    p->pane("Interface");
    p->check("fullscreen", "Start fullscreen");
    p->check("noSounds", "Mute sound effects");
    p->text("soundVolume", "Sound volume (0-100)", "70");
    p->path("soundClick", "Button click sound", false, kSounds);
    p->path("soundStart", "Startup sound", false, kSounds);
    p->path("soundClose", "Close sound", false, kSounds);
    p->note("Sounds must be WAV files. An empty field uses the built-in sound.");
    p->path("startupVideo", "Startup animation video", false, kVideos);
    p->path("exitVideo", "Exit animation video", false, kVideos);
    p->check("exitPlaysStartup", "Play the startup video on exit too");
    p->check("videoWithSound", "Also play the startup and close sounds with the videos");
    p->note("Videos play fullscreen when the launcher starts and when it quits. Any key or "
            "button skips one. The exit video field wins over the option below it; with no "
            "video, nothing plays. Needs Qt Multimedia. Without the sounds option, a video's "
            "own audio replaces the startup or close sound.");

    p->pane("Epic Games");
    p->path("legendaryCmd", "Legendary program", false, "All files (*)", "legendary");
    p->note("Epic games are started with Legendary (package: legendary), run through umu with "
            "the Proton settings from the Proton pane. Log in once: open the login page, sign "
            "in to Epic, then copy the authorization code from the page that appears. You can "
            "paste the whole text of that page. The login page is "
            + QString::fromLatin1(Epic::kLoginUrl) + " if the button cannot open a browser.");
    const QString saved = Epic::cachedAccount();
    QLabel *account = p->status(
        "Account", saved.isEmpty() ? "Not checked. Press Check login status."
                                   : "Saved login: " + saved + " (press Check login status to verify)");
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
        missingCount == 0 ? QString("None, every game's file was found.")
                          : QString("%1 game(s) have a file that was moved or deleted. They are "
                                    "grayed out in the library.").arg(missingCount));
    QPushButton *clearMoved = p->button("Remove all moved games");
    clearMoved->setEnabled(missingCount > 0 && removeMissing);
    QObject::connect(clearMoved, &QPushButton::clicked, p, [moved, clearMoved, removeMissing] {
        const int removed = removeMissing();
        if (removed < 0)
            return;
        moved->setText(QString("Removed %1 game(s).").arg(removed));
        clearMoved->setEnabled(false);
    });

    p->pane("Power");
    p->text("quitCmd", "Quit command", "empty closes the launcher");
    p->text("poweroffCmd", "Power off command", "systemctl poweroff");
    p->text("rebootCmd", "Reboot command", "systemctl reboot");
    p->note("Run with sh -c from the power button menu. Examples: pkill gamescope, "
            "pkill labwc, loginctl terminate-session self. An empty field uses its default.");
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
        p->note("Set Proton and launch options for this game inside Steam. "
                "Steam handles the launch, so Stop is not available here.");
    } else if (kind == "epic") {
        p->text("appId", "Epic app name");
        p->text("args", "Arguments", "extra game arguments");
        p->note("Started with: legendary launch <app name> --no-wine --wrapper umu-run. "
                "Log in under Settings, Epic Games.");
    } else {
        if (kind == "rom") {
            p->path("exe", "ROM file", false);
            p->text("emulator", "Emulator command", "use the one for this extension");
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
        p->text("args", "Arguments", kind == "windows" ? "-windowed -novid" : "--fullscreen");
    }

    p->pane("Artwork");
    p->note("Images are copied into the launcher's data folder when you save.");
    p->path("portrait", "Portrait cover (600x900)", false, kImages);
    p->path("landscape", "Landscape cover (920x430)", false, kImages);
    p->path("logo", "Logo (transparent PNG, up to 1280x720)", false, kImages);
    p->path("hero", "Background (1920x620 or 3840x1240)", false, kImages);

    if (kind == "windows" || kind == "epic") {
        p->pane("Proton");
        p->path("protonPath", "Proton override", true);
        p->path("prefix", "Prefix override", true);
        p->text("gameId", "GAMEID", "umu-default");
        p->text("store", "STORE", "use default");
        p->choice("protonVerb", "Proton verb",
                  {{"Default (waitforexitandrun)", ""}, {"run", "run"},
                   {"runinprefix", "runinprefix"}});
        p->toggle("noRuntimeUpdate", "No runtime updates");
        p->toggle("noFixes", "Disable protonfixes");
        p->toggle("protonLog", "Proton log");
        p->toggle("noEsync", "Disable esync");
        p->toggle("noFsync", "Disable fsync");
        p->toggle("wined3d", "Use WineD3D");
        p->toggle("wayland", "Proton Wayland");
    }

    if (kind != "steam") {
        p->pane("Display");
        p->toggle("gamescope", "Gamescope");
        p->text("gamescopeArgs", "Gamescope arguments", "replaces the global ones, e.g. -W 2560 -H 1440 -f");
        p->toggle("mangohud", "MangoHud");
        p->toggle("gamemode", "GameMode");

        p->pane("Environment");
        p->multiline("env", "Exports", kEnvHint);
        p->text("wrapper", "Command wrapper", "use default");
    }

    p->pane("Launch preview");
    p->preview("What will run", [settings](const QJsonObject &g) {
        return Launcher::describe(Launcher::build(settings, g));
    });
    return p;
}
