#pragma once

#include <SDL3/SDL.h>

#include <array>
#include <chrono>
#include <cstdio>

namespace nhl {

class VirtualGamepad {
 public:
  VirtualGamepad() = default;
  VirtualGamepad(const VirtualGamepad&) = delete;
  VirtualGamepad& operator=(const VirtualGamepad&) = delete;
  ~VirtualGamepad() { Close(); }

  bool Open(const char* name) {
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1;
    desc.nhats = 1;
    desc.vendor_id = 0x045E;
    desc.product_id = 0x028E;
    desc.name = name;
    id_ = SDL_AttachVirtualJoystick(&desc);
    joystick_ = id_ ? SDL_OpenJoystick(id_) : nullptr;
    if (!joystick_) {
      Close();
    }
    return joystick_ != nullptr;
  }

  void Close() {
    if (joystick_) {
      SDL_CloseJoystick(joystick_);
      joystick_ = nullptr;
    }
    if (id_) {
      SDL_DetachVirtualJoystick(id_);
      id_ = 0;
    }
  }

  SDL_JoystickID id() const { return id_; }
  SDL_Joystick* get() const { return joystick_; }

 private:
  SDL_JoystickID id_ = 0;
  SDL_Joystick* joystick_ = nullptr;
};

struct KeyboardPadState {
  std::array<bool, SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1> buttons{};
  std::array<Sint16, SDL_GAMEPAD_AXIS_COUNT> axes{
      0, 0, 0, 0, SDL_JOYSTICK_AXIS_MIN, SDL_JOYSTICK_AXIS_MIN};
};

inline KeyboardPadState ReadKeyboardPad(const bool* keys) {
  KeyboardPadState state;
  if (!keys) {
    return state;
  }

  auto& axes = state.axes;
  auto stick = [&](int x, int y, SDL_GamepadAxis horizontal, SDL_GamepadAxis vertical) {
    const int magnitude = x && y ? 23170 : SDL_JOYSTICK_AXIS_MAX;
    axes[horizontal] = Sint16(x * magnitude);
    axes[vertical] = Sint16(y * magnitude);
  };
  stick(keys[SDL_SCANCODE_D] - keys[SDL_SCANCODE_A], keys[SDL_SCANCODE_S] - keys[SDL_SCANCODE_W],
        SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY);
  stick(keys[SDL_SCANCODE_L] - keys[SDL_SCANCODE_J], keys[SDL_SCANCODE_K] - keys[SDL_SCANCODE_I],
        SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY);
  axes[SDL_GAMEPAD_AXIS_LEFT_TRIGGER] =
      keys[SDL_SCANCODE_1] ? SDL_JOYSTICK_AXIS_MAX : SDL_JOYSTICK_AXIS_MIN;
  axes[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER] =
      keys[SDL_SCANCODE_3] ? SDL_JOYSTICK_AXIS_MAX : SDL_JOYSTICK_AXIS_MIN;

  auto& buttons = state.buttons;
  buttons[SDL_GAMEPAD_BUTTON_SOUTH] = keys[SDL_SCANCODE_SPACE];
  buttons[SDL_GAMEPAD_BUTTON_EAST] = keys[SDL_SCANCODE_F] || keys[SDL_SCANCODE_ESCAPE];
  buttons[SDL_GAMEPAD_BUTTON_WEST] = keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT];
  buttons[SDL_GAMEPAD_BUTTON_NORTH] = keys[SDL_SCANCODE_R] || keys[SDL_SCANCODE_Y];
  buttons[SDL_GAMEPAD_BUTTON_LEFT_SHOULDER] = keys[SDL_SCANCODE_Q];
  buttons[SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER] = keys[SDL_SCANCODE_E];
  buttons[SDL_GAMEPAD_BUTTON_LEFT_STICK] = keys[SDL_SCANCODE_C];
  buttons[SDL_GAMEPAD_BUTTON_RIGHT_STICK] = keys[SDL_SCANCODE_M];
  buttons[SDL_GAMEPAD_BUTTON_START] = keys[SDL_SCANCODE_RETURN];
  buttons[SDL_GAMEPAD_BUTTON_BACK] = keys[SDL_SCANCODE_TAB];

  const bool up = keys[SDL_SCANCODE_UP];
  const bool down = keys[SDL_SCANCODE_DOWN];
  const bool left = keys[SDL_SCANCODE_LEFT];
  const bool right = keys[SDL_SCANCODE_RIGHT];
  buttons[SDL_GAMEPAD_BUTTON_DPAD_UP] = up && !down;
  buttons[SDL_GAMEPAD_BUTTON_DPAD_DOWN] = down && !up;
  buttons[SDL_GAMEPAD_BUTTON_DPAD_LEFT] = left && !right;
  buttons[SDL_GAMEPAD_BUTTON_DPAD_RIGHT] = right && !left;
  return state;
}

class KeyboardGamepad {
 public:
  void Update(const bool* keys) {
    using Clock = std::chrono::steady_clock;
    const auto now = Clock::now();
    if (now >= next_scan_) {
      next_scan_ = now + std::chrono::milliseconds(200);
      RefreshGamepads();
    }
    if (!pad_.get()) {
      return;
    }

    const KeyboardPadState state = ReadKeyboardPad(keys);
    for (int index = 0; index < int(state.axes.size()); ++index) {
      if (state.axes[index] != previous_.axes[index]) {
        SDL_SetJoystickVirtualAxis(pad_.get(), index, state.axes[index]);
      }
    }
    for (int index = 0; index < int(state.buttons.size()); ++index) {
      if (state.buttons[index] != previous_.buttons[index]) {
        SDL_SetJoystickVirtualButton(pad_.get(), index, state.buttons[index]);
      }
    }
    previous_ = state;
  }

 private:
  void RefreshGamepads() {
    int count = 0;
    SDL_JoystickID* devices = SDL_GetGamepads(&count);
    if (!devices) {
      return;
    }

    bool external_gamepad = false;
    for (int index = 0; index < count; ++index) {
      external_gamepad |= devices[index] != pad_.id();
    }
    SDL_free(devices);

    if (external_gamepad) {
      pad_.Close();
    } else if (!pad_.get() && pad_.Open("NHL Keyboard")) {
      previous_ = KeyboardPadState{};
      SDL_SetJoystickVirtualAxis(pad_.get(), SDL_GAMEPAD_AXIS_LEFT_TRIGGER,
                                 SDL_JOYSTICK_AXIS_MIN);
      SDL_SetJoystickVirtualAxis(pad_.get(), SDL_GAMEPAD_AXIS_RIGHT_TRIGGER,
                                 SDL_JOYSTICK_AXIS_MIN);
      std::fputs("NHL Keyboard controller connected.\n", stderr);
    }
  }

  VirtualGamepad pad_;
  KeyboardPadState previous_;
  std::chrono::steady_clock::time_point next_scan_{};
};

}  // namespace nhl
