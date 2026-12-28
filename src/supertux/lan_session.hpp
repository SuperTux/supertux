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

#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <vector>

#include "control/controller.hpp"
#include "network/lan_game_protocol.hpp"

class GameSession;

namespace lan {

class Session final
{
public:
  void host(uint16_t port);
  void join(const std::string& ipv4, uint16_t port);
  void stop();
  void poll();
  void start_level(const std::string& path);
  void update_screens();
  void level_left(GameSession& game);

  bool advance(GameSession& game, const Controller& host_input, float& duration);
  void after_step(GameSession& game);
  void send_input(const Controller& controller, bool focused);
  void set_paused(bool paused);

  inline bool hosting() const { return m_transport.hosting(); }
  inline bool connected() const { return m_transport.connected(); }
  inline bool joining() const { return m_transport.joining(); }
  inline bool waiting() const { return connected() && !m_game; }
  inline bool client_playing() const { return connected() && m_game; }
  inline bool paused() const { return m_paused; }
  inline bool is_level(const GameSession& game) const { return m_game == &game; }
  inline bool playing_level() const { return m_game != nullptr; }
  inline unsigned client_steps_pending() const { return static_cast<unsigned>(m_pending_ticks.size()); }
  const std::string& error() const;
  inline uint16_t port() const { return m_port; }
  inline int player_slot() const { return m_transport.player_slot(); }
  unsigned guest_count() const;

  inline void start_discovery(uint16_t port) { m_transport.start_discovery(port); }
  inline void stop_discovery() { m_transport.stop_discovery(); }
  inline const std::vector<std::string>& discovered_hosts() const { return m_transport.discovered_hosts(); }

  inline const Controller& controller(unsigned id) const { return m_controllers[id]; }
  inline std::uint32_t slot_generation(unsigned slot) const { return m_active_tick.players[slot]; }

private:
  void open_level(LevelStart start);
  void receive(GameMessage message);
  void synchronize_guests();
  void broadcast(const std::vector<std::uint8_t>& data);
  void restore_settings();
  void fail(const std::string& error);

private:
  Transport m_transport{};
  std::array<Controller, max_guests + 1> m_controllers{};
  std::array<std::uint32_t, max_guests> m_sent_players{};
  std::optional<float> m_saved_game_time;
  std::optional<LevelStart> m_pending_level;
  std::string m_requested_level;
  std::string m_error;
  LevelStart m_level;
  Tick m_active_tick;
  std::deque<Tick> m_pending_ticks;
  std::vector<Tick> m_history;
  GameSession* m_game = nullptr;
  std::uint32_t m_next_round = 1;
  std::uint32_t m_receive_round = 0;
  std::uint32_t m_receive_tick = 1;
  std::uint32_t m_next_tick = 1;
  uint16_t m_port = default_port;
  float m_simulation_time = 1.f;
  bool m_paused = false;
  bool m_remote_ended = false;
  bool m_reopen_menu = false;
};

Session& session();

} // namespace lan
