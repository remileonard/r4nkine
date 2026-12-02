// r4/render/viewer_sdl.h - the mouse, the trackpad and the keyboard of SDL2 on the standard viewer (r4/render/viewer.h). Header only:
// R4nkine does not link SDL; include it in a program that uses SDL2.
//
// MODERN (the default; a trackpad has no middle button):
//   left drag: turn (INSPECT: the scene about the target; WALK, FLY: the head)   Shift + left drag, middle drag: pan (step aside)
//   Ctrl + left drag: dolly (up: closer)   right drag: INSPECT pan, WALK and FLY turn the head   wheel, two fingers: dolly
//   double click: seek (to the point, half of the way)   click: for the program (clicked())
// SGI (the Indigo Magic guidelines, a mouse with three buttons):
//   left drag: INSPECT tumble, WALK and FLY roam (up and down: forward and back, left and right: turn)   middle drag: pan, sidle
//   left + middle drag: INSPECT dolly, WALK and FLY tilt the head   click: seek   right button: free for a menu
// Both: W A S D (Z Q S D on AZERTY) move, Space and C up and down, Shift runs, the arrows turn, Home or H: home, V: the next mode.
// Captured (capture(true), the mouse look of a game): the motion turns the view, a left click is for the program.
#pragma once

#include "r4/render/viewer.h"

#include <SDL.h>

#include <cmath>
#include <cstdlib>

namespace r4::render {

class ViewerSDL {
public:
    enum class Preset {
        MODERN,
        SGI
    };
    Preset preset = Preset::MODERN;
    float sensitivity = 0.25f; // degrees a point of the mouse
    float keyTurn = 90;        // degrees a second, with the arrows
    bool keys = true;          // the keys of the moves
    bool cursors = true;       // a pointer for each gesture

    ViewerSDL() = default;
    ~ViewerSDL() {
        for (SDL_Cursor *&c : cursors_) {
            if (c) {
                SDL_FreeCursor(c);
            }
        }
    }
    ViewerSDL(const ViewerSDL &) = delete;
    ViewerSDL &operator=(const ViewerSDL &) = delete;

    // the view in the window, in points (the coordinates of the mouse)
    void setViewport(int x, int y, int width, int height) {
        vx_ = x;
        vy_ = y;
        vw_ = width > 0 ? width : 1;
        vh_ = height > 0 ? height : 1;
    }

    // the mouse look: the pointer hidden, the motion turns the view
    void capture(bool on) {
        captured_ = on;
        drag_ = Gesture::NONE;
        SDL_SetRelativeMouseMode(on ? SDL_TRUE : SDL_FALSE);
        setCursor(Gesture::NONE);
    }
    bool captured() const {
        return captured_;
    }

    // a click that the viewer did not use, in points in the window (captured: the center of the view); true once for each click
    bool clicked(float &x, float &y) {
        if (!click_) {
            return false;
        }
        click_ = false;
        x = clickX_;
        y = clickY_;
        return true;
    }

    // overGui: the GUI takes the mouse now. true when the event was used
    bool handle(const SDL_Event &e, Viewer &v, bool overGui = false) {
        switch (e.type) {
        case SDL_MOUSEBUTTONDOWN:
            if (captured_) {
                if (e.button.button == SDL_BUTTON_LEFT) {
                    report(vx_ + vw_ * 0.5f, vy_ + vh_ * 0.5f);
                }
                return true;
            }
            if (overGui || !inside(e.button.x, e.button.y)) {
                return false;
            }
            buttons_ |= SDL_BUTTON(e.button.button);
            pressX_ = (float)e.button.x;
            pressY_ = (float)e.button.y;
            moved_ = false;
            ours_ = true;
            return true;
        case SDL_MOUSEBUTTONUP: {
            if (captured_ || !ours_) {
                return captured_;
            }
            buttons_ &= ~SDL_BUTTON(e.button.button);
            if (buttons_ == 0) {
                ours_ = false;
                drag_ = Gesture::NONE;
                setCursor(Gesture::NONE);
            }
            if (!moved_ && e.button.button == SDL_BUTTON_LEFT) {
                onClick(v, (float)e.button.x, (float)e.button.y, e.button.clicks);
            }
            return true;
        }
        case SDL_MOUSEMOTION:
            if (captured_) {
                v.rotate(e.motion.xrel * sensitivity, e.motion.yrel * sensitivity);
                return true;
            }
            if (!ours_) {
                return false;
            }
            if (!moved_ && std::abs(e.motion.x - pressX_) + std::abs(e.motion.y - pressY_) < 4) {
                return true;
            }
            moved_ = true;
            drag(v, (float)e.motion.xrel, (float)e.motion.yrel);
            return true;
        case SDL_MOUSEWHEEL: {
            if (overGui || captured_) {
                return false;
            }
            int mx;
            int my;
            SDL_GetMouseState(&mx, &my);
            if (!inside(mx, my)) {
                return false;
            }
#if SDL_VERSION_ATLEAST(2, 0, 18)
            float y = e.wheel.preciseY;
#else
            float y = (float)e.wheel.y;
#endif
            if (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) {
                y = -y;
            }
            v.dolly(y);
            return true;
        }
        case SDL_KEYDOWN:
            if (e.key.repeat || !keys) {
                return false;
            }
            if (e.key.keysym.scancode == SDL_SCANCODE_HOME || e.key.keysym.scancode == SDL_SCANCODE_H) {
                v.home();
                return true;
            }
            if (e.key.keysym.scancode == SDL_SCANCODE_V) {
                v.setMode(v.mode() == Viewer::Mode::INSPECT ? Viewer::Mode::WALK : v.mode() == Viewer::Mode::WALK ? Viewer::Mode::FLY : Viewer::Mode::INSPECT);
                return true;
            }
            return false;
        case SDL_WINDOWEVENT:
            if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                if (captured_) {
                    capture(false);
                }
                buttons_ = 0;
                ours_ = false;
                drag_ = Gesture::NONE;
            }
            return false;
        default:
            return false;
        }
    }

    // the held keys and the viewer; keyboardFree: no text field takes the keys
    void update(Viewer &v, float dt, bool keyboardFree = true) {
        Vec3 axes{0, 0, 0};
        bool run = false;
        if (keys && keyboardFree) {
            const Uint8 *k = SDL_GetKeyboardState(nullptr);
            axes.x = (float)(k[SDL_SCANCODE_D] - k[SDL_SCANCODE_A]);
            axes.y = (float)(k[SDL_SCANCODE_W] - k[SDL_SCANCODE_S]);
            axes.z = (float)(k[SDL_SCANCODE_SPACE] - k[SDL_SCANCODE_C]);
            run = k[SDL_SCANCODE_LSHIFT] || k[SDL_SCANCODE_RSHIFT];
            const float turnX = (float)(k[SDL_SCANCODE_RIGHT] - k[SDL_SCANCODE_LEFT]);
            const float turnY = (float)(k[SDL_SCANCODE_DOWN] - k[SDL_SCANCODE_UP]);
            if (turnX != 0 || turnY != 0) {
                v.rotate(turnX * keyTurn * dt, turnY * keyTurn * dt);
            }
        }
        v.move(axes, run);
        v.update(dt);
    }

    // the gesture of the drag now, for a help line
    const char *gestureName() const {
        static const char *names[] = {"", "turn", "pan", "dolly", "roam", "tilt"};
        return names[(int)drag_];
    }

private:
    enum class Gesture {
        NONE,
        ROTATE,
        PAN,
        DOLLY,
        ROAM,
        TILT
    };
    int vx_ = 0;
    int vy_ = 0;
    int vw_ = 1;
    int vh_ = 1;
    Uint32 buttons_ = 0;
    bool ours_ = false;
    bool moved_ = false;
    float pressX_ = 0;
    float pressY_ = 0;
    bool captured_ = false;
    bool click_ = false;
    float clickX_ = 0;
    float clickY_ = 0;
    Gesture drag_ = Gesture::NONE;
    SDL_Cursor *cursors_[4] = {};

    bool inside(int x, int y) const {
        return x >= vx_ && y >= vy_ && x < vx_ + vw_ && y < vy_ + vh_;
    }
    void report(float x, float y) {
        click_ = true;
        clickX_ = x;
        clickY_ = y;
    }

    Gesture gestureNow(const Viewer &v) const {
        const bool left = buttons_ & SDL_BUTTON_LMASK;
        const bool middle = buttons_ & SDL_BUTTON_MMASK;
        const bool right = buttons_ & SDL_BUTTON_RMASK;
        const SDL_Keymod mod = SDL_GetModState();
        const bool inspect = v.mode() == Viewer::Mode::INSPECT;
        if (preset == Preset::SGI) {
            if (left && middle) {
                return inspect ? Gesture::DOLLY : Gesture::TILT;
            }
            if (middle) {
                return Gesture::PAN;
            }
            if (left) {
                return inspect ? Gesture::ROTATE : Gesture::ROAM;
            }
            return Gesture::NONE;
        }
        if (left) {
            if (mod & KMOD_SHIFT) {
                return Gesture::PAN;
            }
            if (mod & KMOD_CTRL) {
                return Gesture::DOLLY;
            }
            return Gesture::ROTATE;
        }
        if (middle) {
            return Gesture::PAN;
        }
        if (right) {
            return inspect ? Gesture::PAN : Gesture::ROTATE;
        }
        return Gesture::NONE;
    }

    void drag(Viewer &v, float dx, float dy) {
        const Gesture g = gestureNow(v);
        if (g != drag_) {
            drag_ = g;
            setCursor(g);
        }
        switch (g) {
        case Gesture::ROTATE:
            v.rotate(dx * sensitivity, dy * sensitivity);
            break;
        case Gesture::PAN:
            v.pan(dx / vh_, dy / vh_);
            break;
        case Gesture::DOLLY:
            v.dolly(-dy * 0.05f);
            break;
        case Gesture::ROAM:
            v.rotate(dx * sensitivity, 0);
            v.dolly(-dy * 0.05f);
            break;
        case Gesture::TILT:
            v.rotate(0, dy * sensitivity);
            break;
        case Gesture::NONE:
            break;
        }
    }

    void onClick(Viewer &v, float x, float y, int clicks) {
        const bool seekNow = preset == Preset::SGI || clicks >= 2;
        if (seekNow) {
            setCursor(Gesture::NONE, true);
            v.seek(v.rayAt((x - vx_) / vw_, (y - vy_) / vh_));
        }
        if (preset == Preset::MODERN && clicks == 1) {
            report(x, y);
        }
    }

    // ARROW, HAND (turn, roam, tilt), SIZEALL (pan), SIZENS (dolly); seek: CROSSHAIR until the next gesture
    void setCursor(Gesture g, bool seek = false) {
        if (!cursors) {
            return;
        }
        int i = seek ? 3 : g == Gesture::PAN ? 1 : g == Gesture::DOLLY ? 2 : g == Gesture::NONE ? -1 : 0;
        static const SDL_SystemCursor ids[4] = {SDL_SYSTEM_CURSOR_HAND, SDL_SYSTEM_CURSOR_SIZEALL, SDL_SYSTEM_CURSOR_SIZENS, SDL_SYSTEM_CURSOR_CROSSHAIR};
        if (i < 0) {
            SDL_SetCursor(SDL_GetDefaultCursor());
            return;
        }
        if (!cursors_[i]) {
            cursors_[i] = SDL_CreateSystemCursor(ids[i]);
        }
        SDL_SetCursor(cursors_[i]);
    }
};

} // namespace r4::render
