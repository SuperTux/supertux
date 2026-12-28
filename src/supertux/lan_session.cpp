//  SuperTux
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

#include "supertux/lan_session.hpp"

#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <utility>

#include <physfs.h>

#include "addon/md5.hpp"
#include "control/input_manager.hpp"
#include "gui/dialog.hpp"
#include "gui/menu_manager.hpp"
#include "math/random.hpp"
#include "physfs/ifile_stream.hpp"
#include "sprite/sprite.hpp"
#include "squirrel/squirrel_virtual_machine.hpp"
#include "supertux/game_session.hpp"
#include "supertux/globals.hpp"
#include "supertux/lan_levels.hpp"
#include "supertux/menu/menu_storage.hpp"
#include "supertux/screen_manager.hpp"
#include "util/file_system.hpp"
#include "util/gettext.hpp"
#include "util/log.hpp"
#include "video/video_system.hpp"
#include "video/viewport.hpp"

namespace lan {

namespace {

constexpr std::array<Control, 11> s_gameplay_controls{
  Control::LEFT, Control::RIGHT, Control::UP, Control::DOWN,
  Control::JUMP, Control::ACTION, Control::ITEM,
  Control::PEEK_LEFT, Control::PEEK_RIGHT, Control::PEEK_UP, Control::PEEK_DOWN
};

// The catch-up backlog is limited to three minutes at the normal tick rate.
constexpr std::size_t s_history_limit = 12000;
constexpr std::size_t s_pending_limit = s_history_limit + tick_batch_limit * 2;
constexpr unsigned s_fingerprint_interval = 60;

std::uint16_t controls(const Controller& controller)
{
  std::uint16_t mask = 0;
  for (unsigned bit = 0; bit < s_gameplay_controls.size(); ++bit)
  {
    if (controller.hold(s_gameplay_controls[bit]))
      mask |= static_cast<std::uint16_t>(1u << bit);
  }
  return mask;
}

std::array<std::uint8_t, 16> fingerprint(const std::string& path)
{
  MD5 digest;
  const std::array<std::string, 4> files{
    path, "scripts/default.nut", FileSystem::dirname(path) + "/default.nut", "images/tiles.strf"
  };
  for (const auto& file : files)
  {
    if (PHYSFS_exists(file.c_str()))
    {
      IFileStream source(file);
      MD5 part(source);
      digest.update(part.raw_digest(), 16);
    }
    else
    {
      std::array<std::uint8_t, 16> absent{};
      digest.update(absent.data(), static_cast<unsigned>(absent.size()));
    }
  }

  std::array<std::uint8_t, 16> result{};
  std::copy_n(digest.raw_digest(), result.size(), result.begin());
  return result;
}

void check_local_player()
{
  if (!VideoSystem::current() || !VideoSystem::current()->get_window())
    throw std::runtime_error(_("LAN co-op needs a graphical window."));
  if (InputManager::current()->get_num_users() != 1)
    throw std::runtime_error(_("Set one local player per computer before starting LAN co-op."));
}

void set_viewport(bool fixed)
{
  Viewport::use_lan_viewport(fixed);
  VideoSystem::current()->apply_config();
  if (ScreenManager::current())
    ScreenManager::current()->on_window_resize();
}

} // namespace

void
Session::host(uint16_t port)
{
  check_local_player();
  m_error.clear();
  m_transport.host(port);
  m_port = port;
}

void
Session::join(const std::string& ipv4, uint16_t port)
{
  check_local_player();
  m_error.clear();
  m_transport.join(ipv4, port);
  m_port = port;
}

void
Session::stop()
{
  m_error.clear();
  m_requested_level.clear();
  m_pending_level.reset();
  m_remote_ended = true;
  m_pending_ticks.clear();
  m_transport.stop();
}

const std::string&
Session::error() const
{
  return m_error.empty() ? m_transport.error() : m_error;
}

void
Session::fail(const std::string& error)
{
  stop();
  m_error = error;
  log_warning << "LAN: " << error << std::endl;
}

unsigned
Session::guest_count() const
{
  const auto& guests = m_transport.guests();
  return static_cast<unsigned>(std::count_if(guests.begin(), guests.end(), [](const Guest& guest) {
    return guest.connected;
  }));
}

void
Session::poll()
{
  m_transport.poll();
  for (const auto& packet : m_transport.take_game_packets())
  {
    if (hosting())
    {
      if (packet.slot >= 0)
        m_transport.disconnect_guest(static_cast<unsigned>(packet.slot));
    }
    else if (connected())
    {
      try
      {
        receive(decode_game_message(packet.data));
      }
      catch (const std::exception& e)
      {
        fail(e.what());
        return;
      }
    }
  }

  if (hosting() && m_game)
    synchronize_guests();
}

void
Session::start_level(const std::string& path)
{
  if (!hosting() || m_game || !m_requested_level.empty())
    throw std::runtime_error(_("The LAN host can start one level at a time."));
  if (!is_lan_level_path(path) || !PHYSFS_exists(path.c_str()))
    throw std::runtime_error(_("This level is not available for LAN co-op."));

  m_requested_level = path;
}

void
Session::update_screens()
{
  if (m_game)
  {
    if ((!hosting() && !connected()) ||
        (!hosting() && m_remote_ended && m_pending_ticks.empty()) ||
        (m_pending_level && m_pending_level->round != m_level.round))
      m_game->request_lan_exit();
    return;
  }

  if (m_reopen_menu)
  {
    m_reopen_menu = false;
    restore_settings();
    auto& menu = MenuManager::instance();
    if (connected())
    {
      menu.clear_menu_stack(true);
    }
    else
    {
      menu.set_menu(MenuStorage::MAIN_MENU, true);
      menu.push_menu(MenuStorage::LAN_MENU, true);
    }
  }

  try
  {
    if (hosting() && !m_requested_level.empty())
    {
      LevelStart next;
      next.round = m_next_round++;
      if (m_next_round == 0)
        m_next_round = 1;
      const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
      next.seed = static_cast<std::uint32_t>(now) % 0x7fffffffu + 1;
      next.path = std::exchange(m_requested_level, {});
      next.fingerprint = fingerprint(next.path);
      open_level(std::move(next));
    }
    else if (connected() && m_pending_level)
    {
      auto next = std::move(*m_pending_level);
      m_pending_level.reset();
      if (!is_lan_level_path(next.path) || !PHYSFS_exists(next.path.c_str()) ||
          next.fingerprint != fingerprint(next.path))
        throw std::runtime_error(_("The host is using different level data. Use the same SuperTux LAN build and level files."));
      open_level(std::move(next));
    }
  }
  catch (const std::exception& e)
  {
    restore_settings();
    if (hosting())
      Dialog::show_message(e.what());
    else
      fail(e.what());
  }
}

void
Session::open_level(LevelStart start)
{
  m_saved_game_time = g_game_time;
  m_simulation_time = 1.f;
  g_game_time = m_simulation_time;
  set_viewport(true);
  SquirrelVirtualMachine::current()->begin_lan_round();
  Sprite::set_lan_animation_mode(true);
  gameRandom.use_lan_random(static_cast<int>(start.seed));
  graphicsRandom.use_lan_random(static_cast<int>(start.seed));

  for (auto& controller : m_controllers)
    controller.reset();
  m_active_tick = Tick{};
  m_next_tick = 1;
  m_sent_players.fill(0);
  m_history.clear();
  if (hosting())
  {
    m_pending_ticks.clear();
    m_paused = false;
    m_remote_ended = false;
  }

  auto game = GameSession::create_lan_level(start.path);
  m_game = game.get();
  m_level = std::move(start);
  MenuManager::instance().clear_menu_stack(true);
  ScreenManager::current()->push_screen(std::move(game));
  if (hosting())
    synchronize_guests();
}

void
Session::restore_settings()
{
  if (!m_saved_game_time)
    return;

  Sprite::set_lan_animation_mode(false);
  if (SquirrelVirtualMachine::current())
    SquirrelVirtualMachine::current()->end_lan_round();
  gameRandom.leave_lan_random();
  graphicsRandom.leave_lan_random();
  g_game_time = *m_saved_game_time;
  m_saved_game_time.reset();
  set_viewport(false);
}

void
Session::level_left(GameSession& game)
{
  if (!is_level(game))
    return;

  if (hosting())
    broadcast(encode_end(m_level.round));
  // The next screen's setup and wakeup callbacks use its own timers and state.
  SquirrelVirtualMachine::current()->end_lan_round();
  g_game_time = *m_saved_game_time;
  m_game = nullptr;
  m_level = LevelStart{};
  m_history.clear();
  m_sent_players.fill(0);
  if (!m_pending_level)
    m_pending_ticks.clear();
  m_paused = false;
  m_reopen_menu = true;
}

void
Session::receive(GameMessage message)
{
  switch (message.event)
  {
    case GameEvent::BEGIN:
      m_receive_round = message.round;
      m_receive_tick = 1;
      m_pending_level = std::move(message.start);
      m_pending_ticks.clear();
      m_remote_ended = false;
      m_paused = false;
      break;

    case GameEvent::TICKS:
      if (message.round != m_receive_round || m_remote_ended)
        throw std::runtime_error(_("Received a LAN update for the wrong round."));
      if (!m_game && !m_pending_level)
        break;
      if (m_pending_ticks.size() + message.ticks.size() > s_pending_limit)
        throw std::runtime_error(_("This computer fell too far behind the LAN game."));
      for (const auto& tick : message.ticks)
      {
        if (tick.number != m_receive_tick++)
          throw std::runtime_error(_("A LAN tick arrived out of order."));
        m_pending_ticks.push_back(tick);
      }
      break;

    case GameEvent::END:
      if (message.round == m_receive_round)
      {
        m_remote_ended = true;
        m_paused = false;
        if (!m_game && m_pending_ticks.empty())
          m_pending_level.reset();
      }
      break;

    case GameEvent::PAUSE:
      if (message.round == m_receive_round)
        m_paused = message.paused;
      break;
  }
}

void
Session::synchronize_guests()
{
  if (m_next_tick - 1 > s_history_limit)
    return;

  for (unsigned i = 0; i < max_guests; ++i)
  {
    const auto& guest = m_transport.guests()[i];
    if (!guest.connected || m_sent_players[i] == guest.generation)
      continue;

    const auto generation = guest.generation;
    m_transport.send_game_to(i, encode_begin(m_level));
    for (std::size_t offset = 0; offset < m_history.size(); offset += tick_batch_limit)
    {
      const auto count = std::min(tick_batch_limit, m_history.size() - offset);
      m_transport.send_game_to(i, encode_ticks(m_level.round, m_history.data() + offset, count));
    }
    if (m_paused)
      m_transport.send_game_to(i, encode_pause(m_level.round, true));
    m_sent_players[i] = generation;
  }
}

void
Session::broadcast(const std::vector<std::uint8_t>& data)
{
  for (unsigned i = 0; i < max_guests; ++i)
  {
    const auto& guest = m_transport.guests()[i];
    if (guest.connected && m_sent_players[i] == guest.generation)
      m_transport.send_game_to(i, data);
  }
}

void
Session::set_paused(bool paused)
{
  if (hosting() && m_game && m_paused != paused)
  {
    m_paused = paused;
    broadcast(encode_pause(m_level.round, paused));
  }
}

bool
Session::advance(GameSession& game, const Controller& host_input, float& duration)
{
  if (!is_level(game))
    return false;

  if (hosting())
  {
    m_active_tick = Tick{};
    m_active_tick.number = m_next_tick++;
    m_active_tick.duration = game.lan_tick_duration(duration);
    m_active_tick.buttons[0] = controls(host_input);
    m_active_tick.restart = game.reset_button;
    m_active_tick.restart_checkpoint = game.reset_checkpoint_button;
    m_active_tick.skip = game.take_lan_skip();
    for (unsigned i = 0; i < max_guests; ++i)
    {
      const auto& guest = m_transport.guests()[i];
      if (guest.connected && m_sent_players[i] == guest.generation)
      {
        m_active_tick.players[i] = guest.generation;
        m_active_tick.buttons[i + 1] = static_cast<std::uint16_t>(
          (guest.buttons | m_transport.consume_pressed(i)) & all_controls);
      }
    }
  }
  else
  {
    if (!connected() || m_pending_ticks.empty())
      return false;
    m_active_tick = m_pending_ticks.front();
    m_pending_ticks.pop_front();
    game.reset_button = m_active_tick.restart;
    game.reset_checkpoint_button = m_active_tick.restart_checkpoint;
  }

  duration = m_active_tick.duration;
  m_simulation_time += duration;
  g_game_time = m_simulation_time;
  Sprite::advance_lan_animations();

  for (unsigned i = 0; i < m_controllers.size(); ++i)
  {
    auto& controller = m_controllers[i];
    controller.update();
    for (unsigned bit = 0; bit < s_gameplay_controls.size(); ++bit)
      controller.set_control(s_gameplay_controls[bit], (m_active_tick.buttons[i] & (1u << bit)) != 0);
  }
  if (m_active_tick.skip)
    game.skip_lan_cutscene();
  return true;
}

void
Session::after_step(GameSession& game)
{
  if (hosting())
  {
    if (m_active_tick.number % s_fingerprint_interval == 0)
      m_active_tick.fingerprint = game.lan_fingerprint();
    if (m_active_tick.number <= s_history_limit)
      m_history.push_back(m_active_tick);
    broadcast(encode_ticks(m_level.round, &m_active_tick, 1));
  }
  else if (m_active_tick.fingerprint != 0 && m_active_tick.fingerprint != game.lan_fingerprint())
  {
    fail(_("The LAN game went out of sync. Make sure both computers use the same build and game data."));
  }
}

void
Session::send_input(const Controller& controller, bool focused)
{
  m_transport.send_input(focused ? controls(controller) : 0);
}

Session&
session()
{
  static Session instance;
  return instance;
}

} // namespace lan
