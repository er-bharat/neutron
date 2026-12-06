#include "gamepad.h"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QHash>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <utility>

#ifdef HAVE_SDL2
#if __has_include(<SDL2/SDL.h>)
#include <SDL2/SDL.h>
#else
#include <SDL.h>
#endif

namespace {
// Direction slots: up, down, left, right
constexpr PadButton kDirections[4] = {PadButton::Up, PadButton::Down, PadButton::Left,
                                      PadButton::Right};
constexpr int kFirstRepeatMs = 380;
constexpr int kRepeatMs = 85;
constexpr double kStickOn = 0.60;
constexpr double kStickOff = 0.35;
}

// SDL state
struct Gamepad::Impl {
    QHash<SDL_JoystickID, SDL_GameController *> pads;
    QTimer timer;
    bool dpad[4] = {false, false, false, false};
    int stickDir = -1;
    int heldDir = -1;
    bool repeating = false;
    QElapsedTimer sinceFire;
    qint16 axisX = 0;
    qint16 axisY = 0;
    bool leftTrigger = false;
    bool rightTrigger = false;
    bool ready = false;

    void open(int index)
    {
        if (!SDL_IsGameController(index))
            return;
        SDL_GameController *pad = SDL_GameControllerOpen(index);
        if (!pad)
            return;
        const SDL_JoystickID id = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad));
        if (pads.contains(id))
            SDL_GameControllerClose(pad);
        else
            pads.insert(id, pad);
    }

    void close(SDL_JoystickID id)
    {
        if (SDL_GameController *pad = pads.take(id))
            SDL_GameControllerClose(pad);
        if (pads.isEmpty()) {
            for (bool &b : dpad)
                b = false;
            axisX = axisY = 0;
            stickDir = heldDir = -1;
            leftTrigger = rightTrigger = false;
        }
    }
};

// Controller setup
Gamepad::Gamepad(QObject *parent) : QObject(parent), d(new Impl)
{
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (SDL_Init(SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0)
        return;
    d->ready = true;
    for (int i = 0; i < SDL_NumJoysticks(); ++i)
        d->open(i);
    connect(&d->timer, &QTimer::timeout, this, [this] { poll(); });
    d->timer.setTimerType(Qt::PreciseTimer);
    d->timer.start(700); // adjusted in poll()
}

Gamepad::~Gamepad()
{
    d->timer.stop();
    for (SDL_GameController *pad : std::as_const(d->pads))
        SDL_GameControllerClose(pad);
    if (d->ready)
        SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS);
    delete d;
}

void Gamepad::fire(PadButton button)
{
    if (onPressed)
        onPressed(button);
}

// Event pump
void Gamepad::poll()
{
    // Direction currently held: d-pad wins over the stick
    auto updateDirection = [this] {
        int dir = -1;
        for (int i = 0; i < 4 && dir < 0; ++i)
            if (d->dpad[i])
                dir = i;
        if (dir < 0)
            dir = d->stickDir;
        if (dir == d->heldDir)
            return;
        d->heldDir = dir;
        d->repeating = false;
        if (dir >= 0) {
            d->sinceFire.start();
            fire(kDirections[dir]);
        }
    };

    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_CONTROLLERDEVICEADDED:
            d->open(ev.cdevice.which);
            break;
        case SDL_CONTROLLERDEVICEREMOVED:
            d->close(ev.cdevice.which);
            updateDirection();
            break;
        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_CONTROLLERBUTTONUP: {
            const bool down = ev.type == SDL_CONTROLLERBUTTONDOWN;
            switch (ev.cbutton.button) {
            case SDL_CONTROLLER_BUTTON_DPAD_UP: d->dpad[0] = down; updateDirection(); break;
            case SDL_CONTROLLER_BUTTON_DPAD_DOWN: d->dpad[1] = down; updateDirection(); break;
            case SDL_CONTROLLER_BUTTON_DPAD_LEFT: d->dpad[2] = down; updateDirection(); break;
            case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: d->dpad[3] = down; updateDirection(); break;
            default:
                if (!down)
                    break;
                switch (ev.cbutton.button) {
                case SDL_CONTROLLER_BUTTON_A: fire(PadButton::A); break;
                case SDL_CONTROLLER_BUTTON_B: fire(PadButton::B); break;
                case SDL_CONTROLLER_BUTTON_X: fire(PadButton::X); break;
                case SDL_CONTROLLER_BUTTON_Y: fire(PadButton::Y); break;
                case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: fire(PadButton::LB); break;
                case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: fire(PadButton::RB); break;
                case SDL_CONTROLLER_BUTTON_START: fire(PadButton::Start); break;
                case SDL_CONTROLLER_BUTTON_BACK: fire(PadButton::Back); break;
                default: break;
                }
            }
            break;
        }
        case SDL_CONTROLLERAXISMOTION: {
            const int value = ev.caxis.value;
            switch (ev.caxis.axis) {
            case SDL_CONTROLLER_AXIS_LEFTX:
            case SDL_CONTROLLER_AXIS_LEFTY: {
                (ev.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX ? d->axisX : d->axisY)
                    = qint16(value);
                const double x = d->axisX / 32767.0;
                const double y = d->axisY / 32767.0;
                const double magnitude = std::max(std::abs(x), std::abs(y));
                if (magnitude < (d->stickDir >= 0 ? kStickOff : kStickOn))
                    d->stickDir = -1;
                else if (std::abs(x) > std::abs(y))
                    d->stickDir = x < 0 ? 2 : 3;
                else
                    d->stickDir = y < 0 ? 0 : 1;
                updateDirection();
                break;
            }
            case SDL_CONTROLLER_AXIS_TRIGGERLEFT:
                if (value > 16000 && !d->leftTrigger) {
                    d->leftTrigger = true;
                    fire(PadButton::LT);
                } else if (value < 8000) {
                    d->leftTrigger = false;
                }
                break;
            case SDL_CONTROLLER_AXIS_TRIGGERRIGHT:
                if (value > 16000 && !d->rightTrigger) {
                    d->rightTrigger = true;
                    fire(PadButton::RT);
                } else if (value < 8000) {
                    d->rightTrigger = false;
                }
                break;
            default: break;
            }
            break;
        }
        default: break;
        }
    }

    // Poll rate follows what is useful: fast only while a controller is connected and the
    // launcher is in front, slow while waiting for a hotplug or while a game has focus
    const bool active = QGuiApplication::applicationState() == Qt::ApplicationActive;
    const int wanted = d->pads.isEmpty() ? (active ? 700 : 1500) : (active ? 16 : 120);
    if (d->timer.interval() != wanted)
        d->timer.setInterval(wanted);

    // Held direction repeats
    if (d->heldDir >= 0 && d->sinceFire.elapsed() >= (d->repeating ? kRepeatMs : kFirstRepeatMs)) {
        d->repeating = true;
        d->sinceFire.restart();
        fire(kDirections[d->heldDir]);
    }
}

#else // no SDL2: controller support compiled out

struct Gamepad::Impl {};
Gamepad::Gamepad(QObject *parent) : QObject(parent), d(new Impl) {}
Gamepad::~Gamepad() { delete d; }
void Gamepad::poll() {}
void Gamepad::fire(PadButton button)
{
    if (onPressed)
        onPressed(button);
}

#endif
