//  SuperTux
//  Copyright (C) 2006 Matthias Braun <matze@braunis.de>,
//           2007,2014 Ingo Ruhnke <grumbel@gmail.com>
//
//  This program is free software: you can redistribute it and/or modify
//  it under the terms of the GNU General Public License as published by
//  the Free Software Foundation, either version 3 of the License, or
//  (at your option) any later version.
//
//  This program is distributed in the hope that it will be useful,
//  but WITHOUT ANY WARRANTY; without even the implied warranty of
//  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
//  GNU General Public License for more details.
//
//  You should have received a copy of the GNU General Public License
//  along with this program.  If not, see <http://www.gnu.org/licenses/>.

#include "control/input_manager.hpp"

#include "control/game_controller_manager.hpp"
#include "control/joystick_config.hpp"
#include "control/joystick_manager.hpp"
#include "control/keyboard_manager.hpp"
#include "editor/editor.hpp"
#include "supertux/game_session.hpp"
#include "supertux/gameconfig.hpp"
#include "supertux/globals.hpp"
#include "supertux/player_status.hpp"
#include "supertux/savegame.hpp"
#include "util/log.hpp"
#include "worldmap/worldmap.hpp"

static constexpr int MAX_PLAYERS = 4;

namespace {

/** Returns the savegame of the running level or worldmap, or nullptr if there is none. */
Savegame*
get_current_savegame()
{
  // Levels opened in the editor may not have a savegame.
  if (GameSession::current() && !Editor::is_active())
    return &GameSession::current()->get_savegame();

  if (worldmap::WorldMap::current())
    return &worldmap::WorldMap::current()->get_savegame();

  return nullptr;
}

} // namespace

InputManager::InputManager(KeyboardConfig& keyboard_config,
                           JoystickConfig& joystick_config) :
  m_controllers(),
  m_use_game_controller(joystick_config.m_use_game_controller),
  keyboard_manager(new KeyboardManager(this, keyboard_config)),
  joystick_manager(new JoystickManager(this, joystick_config)),
  game_controller_manager(new GameControllerManager(this)),
  m_uses_keyboard()
{
  m_controllers.push_back(std::make_unique<Controller>());
}

InputManager::~InputManager()
{
}

const Controller&
InputManager::get_controller(int player_id) const
{
  return *m_controllers[player_id];
}

Controller&
InputManager::get_controller(int player_id)
{
  return *m_controllers[player_id];
}

bool
InputManager::can_add_user() const
{
  return get_num_users() < MAX_PLAYERS || g_config->multiplayer_no_limit;
}

void
InputManager::use_game_controller(bool v)
{
  m_use_game_controller = v;

  // The 'rebinding' here is kind of a hack imo, but this is better than this
  // option just not working at all...
  if (m_use_game_controller)
    game_controller_manager->rebind_controllers();
  else
    joystick_manager->rebind_joysticks();

}

void
InputManager::update()
{
  for (auto& controller : m_controllers)
    controller->update();
}

void
InputManager::reset()
{
  for (auto& controller : m_controllers)
    controller->reset();
}

void
InputManager::process_event(const SDL_Event& event)
{
  switch (event.type) {
    case SDL_EVENT_TEXT_INPUT:
      keyboard_manager->process_text_input_event(event.text);
      break;

    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_KEY_DOWN:
      keyboard_manager->process_key_event(event.key);
      break;

    case SDL_EVENT_JOYSTICK_AXIS_MOTION:
      if (!m_use_game_controller) joystick_manager->process_axis_event(event.jaxis);
      break;

    case SDL_EVENT_JOYSTICK_HAT_MOTION:
      if (!m_use_game_controller) joystick_manager->process_hat_event(event.jhat);
      break;

    case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
    case SDL_EVENT_JOYSTICK_BUTTON_UP:
      if (!m_use_game_controller) joystick_manager->process_button_event(event.jbutton);
      break;

    case SDL_EVENT_JOYSTICK_ADDED:
      joystick_manager->on_joystick_added(event.jdevice.which);
      break;

    case SDL_EVENT_JOYSTICK_REMOVED:
      joystick_manager->on_joystick_removed(event.jdevice.which);
      break;

    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
      if (m_use_game_controller) game_controller_manager->process_axis_event(event.gaxis);
      break;

    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
      if (m_use_game_controller) game_controller_manager->process_button_event(event.gbutton);
      break;

    case SDL_EVENT_GAMEPAD_BUTTON_UP:
      if (m_use_game_controller) game_controller_manager->process_button_event(event.gbutton);
      break;

    case SDL_EVENT_GAMEPAD_ADDED:
      log_debug << "SDL_EVENT_GAMEPAD_ADDED" << std::endl;
      game_controller_manager->on_controller_added(event.gdevice.which);
      break;

    case SDL_EVENT_GAMEPAD_REMOVED:
      log_debug << "SDL_EVENT_GAMEPAD_REMOVED" << std::endl;
      game_controller_manager->on_controller_removed(event.gdevice.which);
      break;

    case SDL_EVENT_GAMEPAD_REMAPPED:
      log_debug << "SDL_EVENT_GAMEPAD_REMAPPED" << std::endl;
      break;

    default:
      break;
  }
}

void
InputManager::push_user()
{
  if (!can_add_user())
    return;

  m_controllers.push_back(std::make_unique<Controller>());

  // The savegame stores a bonus and an item pocket for every player,
  // so it needs room for the new player too.
  if (Savegame* savegame = get_current_savegame())
  {
    PlayerStatus& player_status = savegame->get_player_status();
    while (player_status.m_num_players < get_num_users())
      player_status.add_player();
  }
}

void
InputManager::pop_user()
{
  if (m_controllers.size() <= 1)
    throw std::runtime_error("Attempt to pop the first player's controller");

  on_player_removed(static_cast<int>(m_controllers.size()) - 1);

  m_controllers.pop_back();
}

void
InputManager::on_player_removed(int player_id)
{
  joystick_manager->on_player_removed(player_id);
  game_controller_manager->on_player_removed(player_id);
}

bool
InputManager::has_corresponsing_controller(int player_id) const
{
  if (m_use_game_controller)
  {
    return game_controller_manager->has_corresponding_game_controller(player_id);
  }
  else
  {
    return joystick_manager->has_corresponding_joystick(player_id);
  }
}
