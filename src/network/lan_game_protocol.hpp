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
#include <string>
#include <vector>

#include "network/lan_transport.hpp"

namespace lan {

constexpr std::size_t tick_batch_limit = 128;
constexpr std::uint16_t all_controls = 0x07ff;

enum class GameEvent : std::uint8_t { BEGIN = 1, TICKS, END, PAUSE };

struct LevelStart final
{
  std::uint32_t round = 0;
  std::uint32_t seed = 0;
  std::string path;
  std::array<std::uint8_t, 16> fingerprint{};
};

struct Tick final
{
  std::uint32_t number = 0;
  float duration = 0.f;
  std::array<std::uint16_t, max_guests + 1> buttons{};
  std::array<std::uint32_t, max_guests> players{};
  bool restart = false;
  bool restart_checkpoint = false;
  bool skip = false;
  std::uint64_t fingerprint = 0;
};

struct GameMessage final
{
  GameEvent event = GameEvent::END;
  LevelStart start;
  std::uint32_t round = 0;
  std::vector<Tick> ticks;
  bool paused = false;
};

std::vector<std::uint8_t> encode_begin(const LevelStart& start);
std::vector<std::uint8_t> encode_ticks(std::uint32_t round, const Tick* ticks, std::size_t count);
std::vector<std::uint8_t> encode_end(std::uint32_t round);
std::vector<std::uint8_t> encode_pause(std::uint32_t round, bool paused);
GameMessage decode_game_message(const std::vector<std::uint8_t>& bytes);

} // namespace lan
