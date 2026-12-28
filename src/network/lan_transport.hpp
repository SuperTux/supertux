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
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace lan {

constexpr std::size_t max_guests = 3;
constexpr std::size_t max_game_packet_bytes = 64 * 1024;
constexpr std::uint16_t default_port = 27870;

struct Guest final
{
  bool connected = false;
  std::uint16_t buttons = 0;
  std::uint32_t generation = 0;
};

struct GamePacket final
{
  int slot = -1; // -1 when received from the host.
  std::vector<std::uint8_t> data;
};

class Transport final
{
private:
  class Impl;

public:
  Transport();
  ~Transport();

  void host(std::uint16_t port);
  void join(const std::string& ipv4, std::uint16_t port);
  void stop();
  void poll();

  bool hosting() const;
  std::uint16_t host_port() const;
  bool connected() const;
  bool joining() const;
  int player_slot() const;
  const std::string& error() const;
  const std::array<Guest, max_guests>& guests() const;
  std::uint16_t consume_pressed(unsigned slot);

  void start_discovery(std::uint16_t port);
  void stop_discovery();
  const std::vector<std::string>& discovered_hosts() const;

  void send_input(std::uint16_t buttons);
  // Game messages are ordered per peer. Queue overflow closes the affected connection.
  void send_game(std::vector<std::uint8_t> data);
  void send_game_to(unsigned slot, std::vector<std::uint8_t> data);
  std::vector<GamePacket> take_game_packets();
  void disconnect_guest(unsigned slot);

private:
  std::unique_ptr<Impl> m_impl;

private:
  Transport(const Transport&) = delete;
  Transport& operator=(const Transport&) = delete;
};

} // namespace lan
