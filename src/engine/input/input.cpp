#include "input/input.h"

void InputSystem::init() {
  bind(SDL_SCANCODE_W, Action::MoveUp);
  bind(SDL_SCANCODE_S, Action::MoveDown);
  bind(SDL_SCANCODE_A, Action::MoveLeft);
  bind(SDL_SCANCODE_D, Action::MoveRight);
  bind(SDL_SCANCODE_E, Action::Interact);
  bind(SDL_SCANCODE_F, Action::Interact);
  bind(SDL_SCANCODE_1, Action::AttackSlash);
  bind(SDL_SCANCODE_2, Action::AttackOverhead);
  bind(SDL_SCANCODE_3, Action::AttackStab);
  bind(SDL_SCANCODE_LSHIFT, Action::Block);
  bind(SDL_SCANCODE_Q, Action::Cancel);
  bind(SDL_SCANCODE_ESCAPE, Action::Pause);
  bind(SDL_SCANCODE_EQUALS, Action::ZoomIn);
  bind(SDL_SCANCODE_MINUS, Action::ZoomOut);
  bind(SDL_SCANCODE_UP, Action::CameraUp);
  bind(SDL_SCANCODE_DOWN, Action::CameraDown);
  bind(SDL_SCANCODE_LEFT, Action::CameraLeft);
  bind(SDL_SCANCODE_RIGHT, Action::CameraRight);
}

void InputSystem::begin_frame() {
  for (int i = 0; i < (int)Action::Count; ++i) {
    current.pressed[i] = false;
    current.released[i] = false;
  }
  current.mouse_left_pressed = false;
  current.mouse_right_pressed = false;
  current.wheel_y = 0.0f;
}

void InputSystem::handle_event(const SDL_Event &event) {
  switch (event.type) {
  case SDL_EVENT_KEY_DOWN: {
    if (event.key.repeat)
      break;
    auto it = key_bindings.find(event.key.scancode);
    if (it != key_bindings.end()) {
      int idx = (int)it->second;
      current.pressed[idx] = true;
      current.held[idx] = true;
    }
    break;
  }
  case SDL_EVENT_KEY_UP: {
    auto it = key_bindings.find(event.key.scancode);
    if (it != key_bindings.end()) {
      int idx = (int)it->second;
      current.released[idx] = true;
      current.held[idx] = false;
    }
    break;
  }
  case SDL_EVENT_MOUSE_MOTION:
    current.mouse_x = event.motion.x;
    current.mouse_y = event.motion.y;
    current.mouse_window_id = event.motion.windowID;
    current.mouse_seen = true;
    break;
  case SDL_EVENT_MOUSE_BUTTON_DOWN:
    if (event.button.button == SDL_BUTTON_LEFT) {
      current.mouse_left_pressed = true;
      current.mouse_left_held = true;
    } else if (event.button.button == SDL_BUTTON_RIGHT) {
      current.mouse_right_pressed = true;
      current.mouse_right_held = true;
    }
    break;
  case SDL_EVENT_MOUSE_WHEEL:
    current.wheel_y += event.wheel.y;
    break;
  case SDL_EVENT_MOUSE_BUTTON_UP:
    if (event.button.button == SDL_BUTTON_LEFT)
      current.mouse_left_held = false;
    else if (event.button.button == SDL_BUTTON_RIGHT)
      current.mouse_right_held = false;
    break;
  }
}

void InputSystem::bind(SDL_Scancode key, Action action) {
  key_bindings[key] = action;
}
