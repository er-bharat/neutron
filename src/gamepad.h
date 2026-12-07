#pragma once
#include <QObject>

#include <functional>

// Logical controller buttons (Xbox layout names; PlayStation/Switch pads map the same way):
// d-pad or left stick to move, A to select, B to go back, Select (Back) for the game options menu
enum class PadButton { Up, Down, Left, Right, A, B, Select };

// Game controller input through SDL2 (hotplug, d-pad, left stick, A and B).
// Built without SDL2 it does nothing. Direction buttons repeat while held.
class Gamepad : public QObject {
public:
    explicit Gamepad(QObject *parent = nullptr);
    ~Gamepad() override;

    std::function<void(PadButton)> onPressed;

private:
    struct Impl;
    void poll();
    void fire(PadButton button);

    Impl *d;
};
