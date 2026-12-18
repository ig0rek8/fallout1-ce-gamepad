#include "plib/gnw/gamepad.h"

#include <cmath>

namespace fallout {

static constexpr float kStickDeadzone = 0.18f;
static constexpr float kCameraPanEngage = 0.40f;
static constexpr float kCameraPanRelease = 0.28f;
static constexpr float kTriggerThreshold = 0.35f;
static constexpr float kTriggerRelease = 0.20f;

static constexpr float kCursorSpeedPixelsPerSec = 460.0f;
static constexpr float kPrecisionSpeedScale = 0.35f;
static constexpr float kMaxDeltaSeconds = 0.05f;
static constexpr float kAxisNorm = 32767.0f;

static SDL_GameController* gController = NULL;
static SDL_JoystickID gControllerInstanceId = -1;

static float gLeftStickX = 0.0f;
static float gLeftStickY = 0.0f;
static float gRightStickX = 0.0f;
static float gRightStickY = 0.0f;

static float gCursorAccumX = 0.0f;
static float gCursorAccumY = 0.0f;
static Uint32 gLastMouseUpdateTicks = 0;

static bool gLeftButtonDown = false;
static bool gRightButtonDown = false;
static bool gPrecisionMode = false;
static bool gRightTriggerDown = false;

static int gPendingWheelY = 0;

static bool gPanLeftDown = false;
static bool gPanRightDown = false;
static bool gPanUpDown = false;
static bool gPanDownDown = false;

static SDL_Scancode gHeldButtonScancode[SDL_CONTROLLER_BUTTON_MAX];
static SDL_Scancode gHeldRightTriggerScancode = SDL_SCANCODE_UNKNOWN;

static void sendKey(SDL_Scancode scancode, bool down)
{
    if (scancode == SDL_SCANCODE_UNKNOWN) {
        return;
    }

    SDL_Event ev;
    SDL_zero(ev);
    ev.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    ev.key.timestamp = SDL_GetTicks();
    ev.key.state = down ? SDL_PRESSED : SDL_RELEASED;
    ev.key.repeat = 0;
    ev.key.keysym.scancode = scancode;
    ev.key.keysym.sym = SDL_GetKeyFromScancode(scancode);
    ev.key.keysym.mod = KMOD_NONE;
    SDL_PushEvent(&ev);
}

static void triggerRumble(Uint16 lowFreq, Uint16 highFreq, Uint32 durationMs)
{
    if (gController != NULL) {
        SDL_GameControllerRumble(gController, lowFreq, highFreq, durationMs);
    }
}

static void releaseAllVirtualInputs()
{
    gLeftStickX = 0.0f;
    gLeftStickY = 0.0f;
    gRightStickX = 0.0f;
    gRightStickY = 0.0f;
    gCursorAccumX = 0.0f;
    gCursorAccumY = 0.0f;

    gLeftButtonDown = false;
    gRightButtonDown = false;
    gPrecisionMode = false;
    gPendingWheelY = 0;

    if (gPanLeftDown) {
        sendKey(SDL_SCANCODE_LEFT, false);
        gPanLeftDown = false;
    }
    if (gPanRightDown) {
        sendKey(SDL_SCANCODE_RIGHT, false);
        gPanRightDown = false;
    }
    if (gPanUpDown) {
        sendKey(SDL_SCANCODE_UP, false);
        gPanUpDown = false;
    }
    if (gPanDownDown) {
        sendKey(SDL_SCANCODE_DOWN, false);
        gPanDownDown = false;
    }

    if (gRightTriggerDown) {
        sendKey(gHeldRightTriggerScancode, false);
        gHeldRightTriggerScancode = SDL_SCANCODE_UNKNOWN;
        gRightTriggerDown = false;
    }

    for (int i = 0; i < SDL_CONTROLLER_BUTTON_MAX; i++) {
        if (gHeldButtonScancode[i] != SDL_SCANCODE_UNKNOWN) {
            sendKey(gHeldButtonScancode[i], false);
            gHeldButtonScancode[i] = SDL_SCANCODE_UNKNOWN;
        }
    }
}

static void openFirstAvailableController()
{
    if (gController != NULL) {
        return;
    }

    int numJoysticks = SDL_NumJoysticks();
    for (int i = 0; i < numJoysticks; i++) {
        if (SDL_IsGameController(i)) {
            SDL_GameController* controller = SDL_GameControllerOpen(i);
            if (controller != NULL) {
                gController = controller;
                SDL_Joystick* joystick = SDL_GameControllerGetJoystick(controller);
                gControllerInstanceId = joystick != NULL ? SDL_JoystickInstanceID(joystick) : -1;
                break;
            }
        }
    }
}

static void closeActiveController()
{
    releaseAllVirtualInputs();

    if (gController != NULL) {
        SDL_GameControllerClose(gController);
        gController = NULL;
    }
    gControllerInstanceId = -1;
}

static float normalizeAxis(Sint16 value)
{
    float normalized = static_cast<float>(value) / kAxisNorm;
    if (normalized < -1.0f) {
        return -1.0f;
    }
    if (normalized > 1.0f) {
        return 1.0f;
    }
    return normalized;
}

static SDL_Scancode mapButtonToScancode(Uint8 button, bool shiftLayer)
{
    switch (button) {
    case SDL_CONTROLLER_BUTTON_X:
        return shiftLayer ? SDL_SCANCODE_N : SDL_SCANCODE_I;
    case SDL_CONTROLLER_BUTTON_Y:
        return shiftLayer ? SDL_SCANCODE_C : SDL_SCANCODE_P;
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
        return shiftLayer ? SDL_SCANCODE_S : SDL_SCANCODE_B;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
        return shiftLayer ? SDL_SCANCODE_RETURN : SDL_SCANCODE_SPACE;
    case SDL_CONTROLLER_BUTTON_BACK:
        return shiftLayer ? SDL_SCANCODE_F7 : SDL_SCANCODE_TAB;
    case SDL_CONTROLLER_BUTTON_START:
        return SDL_SCANCODE_ESCAPE;
    case SDL_CONTROLLER_BUTTON_LEFTSTICK:
        return SDL_SCANCODE_LSHIFT;
    case SDL_CONTROLLER_BUTTON_RIGHTSTICK:
        return SDL_SCANCODE_HOME;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
        return SDL_SCANCODE_M;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
        return SDL_SCANCODE_N;
    default:
        return SDL_SCANCODE_UNKNOWN;
    }
}

static void updatePanKey(bool* state, float axisValue, bool positive, SDL_Scancode scancode)
{
    float mag = positive ? axisValue : -axisValue;
    if (!(*state) && mag >= kCameraPanEngage) {
        *state = true;
        sendKey(scancode, true);
    } else if (*state && mag <= kCameraPanRelease) {
        *state = false;
        sendKey(scancode, false);
    }
}

bool gamepad_init()
{
    for (int i = 0; i < SDL_CONTROLLER_BUTTON_MAX; i++) {
        gHeldButtonScancode[i] = SDL_SCANCODE_UNKNOWN;
    }

    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0) {
        return false;
    }

    SDL_GameControllerEventState(SDL_ENABLE);
    gLastMouseUpdateTicks = SDL_GetTicks();
    openFirstAvailableController();
    return true;
}

void gamepad_exit()
{
    closeActiveController();
    SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
}

void gamepad_handle_event(const SDL_Event* event)
{
    if (event == NULL) {
        return;
    }

    switch (event->type) {
    case SDL_CONTROLLERDEVICEADDED:
        if (gController == NULL) {
            SDL_GameController* controller = SDL_GameControllerOpen(event->cdevice.which);
            if (controller != NULL) {
                gController = controller;
                SDL_Joystick* joystick = SDL_GameControllerGetJoystick(controller);
                gControllerInstanceId = joystick != NULL ? SDL_JoystickInstanceID(joystick) : -1;
            }
        }
        break;
    case SDL_CONTROLLERDEVICEREMOVED:
        if (gController != NULL && event->cdevice.which == gControllerInstanceId) {
            closeActiveController();
            openFirstAvailableController();
        }
        break;
    case SDL_CONTROLLERAXISMOTION:
        if (gController == NULL || event->caxis.which != gControllerInstanceId) {
            break;
        }
        switch (event->caxis.axis) {
        case SDL_CONTROLLER_AXIS_LEFTX:
            gLeftStickX = normalizeAxis(event->caxis.value);
            break;
        case SDL_CONTROLLER_AXIS_LEFTY:
            gLeftStickY = normalizeAxis(event->caxis.value);
            break;
        case SDL_CONTROLLER_AXIS_RIGHTX:
            gRightStickX = normalizeAxis(event->caxis.value);
            break;
        case SDL_CONTROLLER_AXIS_RIGHTY:
            gRightStickY = normalizeAxis(event->caxis.value);
            break;
        case SDL_CONTROLLER_AXIS_TRIGGERLEFT: {
            float value = normalizeAxis(event->caxis.value);
            if (!gPrecisionMode && value >= kTriggerThreshold) {
                gPrecisionMode = true;
            } else if (gPrecisionMode && value <= kTriggerRelease) {
                gPrecisionMode = false;
            }
            break;
        }
        case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: {
            float value = normalizeAxis(event->caxis.value);
            if (!gRightTriggerDown && value >= kTriggerThreshold) {
                gRightTriggerDown = true;
                gHeldRightTriggerScancode = gPrecisionMode ? SDL_SCANCODE_F6 : SDL_SCANCODE_A;
                sendKey(gHeldRightTriggerScancode, true);
                triggerRumble(gPrecisionMode ? 0x3000 : 0x5000, 0x3000, 45);
            } else if (gRightTriggerDown && value <= kTriggerRelease) {
                gRightTriggerDown = false;
                sendKey(gHeldRightTriggerScancode, false);
                gHeldRightTriggerScancode = SDL_SCANCODE_UNKNOWN;
            }
            break;
        }
        default:
            break;
        }
        break;
    case SDL_CONTROLLERBUTTONDOWN:
        if (gController == NULL || event->cbutton.which != gControllerInstanceId) {
            break;
        }
        if (event->cbutton.button == SDL_CONTROLLER_BUTTON_A) {
            gLeftButtonDown = true;
        } else if (event->cbutton.button == SDL_CONTROLLER_BUTTON_B) {
            gRightButtonDown = true;
        } else if (event->cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_UP) {
            gPendingWheelY += 1;
        } else if (event->cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) {
            gPendingWheelY -= 1;
        } else if (event->cbutton.button < SDL_CONTROLLER_BUTTON_MAX) {
            SDL_Scancode scancode = mapButtonToScancode(event->cbutton.button, gPrecisionMode);
            if (scancode != SDL_SCANCODE_UNKNOWN) {
                gHeldButtonScancode[event->cbutton.button] = scancode;
                sendKey(scancode, true);
                if (scancode == SDL_SCANCODE_F7) {
                    triggerRumble(0x4000, 0x4000, 60);
                }
            }
        }
        break;
    case SDL_CONTROLLERBUTTONUP:
        if (gController == NULL || event->cbutton.which != gControllerInstanceId) {
            break;
        }
        if (event->cbutton.button == SDL_CONTROLLER_BUTTON_A) {
            gLeftButtonDown = false;
        } else if (event->cbutton.button == SDL_CONTROLLER_BUTTON_B) {
            gRightButtonDown = false;
        } else if (event->cbutton.button < SDL_CONTROLLER_BUTTON_MAX) {
            SDL_Scancode scancode = gHeldButtonScancode[event->cbutton.button];
            if (scancode != SDL_SCANCODE_UNKNOWN) {
                sendKey(scancode, false);
                gHeldButtonScancode[event->cbutton.button] = SDL_SCANCODE_UNKNOWN;
            }
        }
        break;
    default:
        break;
    }
}

void gamepad_update()
{
    if (gController == NULL) {
        return;
    }

    updatePanKey(&gPanLeftDown, gRightStickX, false, SDL_SCANCODE_LEFT);
    updatePanKey(&gPanRightDown, gRightStickX, true, SDL_SCANCODE_RIGHT);
    updatePanKey(&gPanUpDown, gRightStickY, false, SDL_SCANCODE_UP);
    updatePanKey(&gPanDownDown, gRightStickY, true, SDL_SCANCODE_DOWN);
}

void gamepad_update_mouse(MouseData* mouseState)
{
    Uint32 now = SDL_GetTicks();
    float dt = static_cast<float>(now - gLastMouseUpdateTicks) / 1000.0f;
    gLastMouseUpdateTicks = now;

    if (mouseState == NULL || gController == NULL) {
        return;
    }

    if (dt > kMaxDeltaSeconds) {
        dt = kMaxDeltaSeconds;
    }

    float mag = std::sqrt(gLeftStickX * gLeftStickX + gLeftStickY * gLeftStickY);
    if (mag > kStickDeadzone) {
        float normMag = (mag - kStickDeadzone) / (1.0f - kStickDeadzone);
        if (normMag > 1.0f) {
            normMag = 1.0f;
        }

        // Smooth non-linear response curve for precise aiming + fast traversal.
        float curved = normMag * normMag;
        float speed = kCursorSpeedPixelsPerSec * (gPrecisionMode ? kPrecisionSpeedScale : 1.0f);

        float dirX = gLeftStickX / mag;
        float dirY = gLeftStickY / mag;

        gCursorAccumX += dirX * curved * speed * dt;
        gCursorAccumY += dirY * curved * speed * dt;

        int deltaX = static_cast<int>(gCursorAccumX);
        int deltaY = static_cast<int>(gCursorAccumY);
        gCursorAccumX -= static_cast<float>(deltaX);
        gCursorAccumY -= static_cast<float>(deltaY);

        mouseState->x += deltaX;
        mouseState->y += deltaY;
    } else {
        gCursorAccumX = 0.0f;
        gCursorAccumY = 0.0f;
    }

    if (gLeftButtonDown) {
        mouseState->buttons[0] = 1;
    }
    if (gRightButtonDown) {
        mouseState->buttons[1] = 1;
    }

    if (gPendingWheelY != 0) {
        mouseState->wheelY += gPendingWheelY;
        gPendingWheelY = 0;
    }
}

} // namespace fallout
