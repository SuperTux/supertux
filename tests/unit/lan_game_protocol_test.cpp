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

#include "network/lan_game_protocol.hpp"

#include <iostream>
#include <limits>
#include <stdexcept>

namespace {

void
require(bool condition, const char* message)
{
  if (!condition)
    throw std::runtime_error(message);
}

void
reject(const std::vector<std::uint8_t>& data)
{
  try
  {
    lan::decode_game_message(data);
  }
  catch (const std::runtime_error&)
  {
    return;
  }
  throw std::runtime_error("Malformed LAN game message was accepted");
}

} // namespace

int main()
{
  try
  {
    const lan::LevelStart start{0x01020304, 42, "levels/world1/welcome_antarctica.stl", {1, 2, 3}};
    const auto begin = lan::encode_begin(start);
    require(begin[1] == 1 && begin[4] == 4, "Round is not encoded in network byte order");
    const auto decoded = lan::decode_game_message(begin);
    require(decoded.event == lan::GameEvent::BEGIN && decoded.round == start.round &&
            decoded.start.seed == start.seed && decoded.start.path == start.path &&
            decoded.start.fingerprint == start.fingerprint, "Level start did not round-trip");

    std::array<lan::Tick, lan::tick_batch_limit> ticks{};
    for (std::size_t i = 0; i < ticks.size(); ++i)
    {
      auto& tick = ticks[i];
      tick.number = static_cast<std::uint32_t>(i + 1);
      tick.duration = 0.015f;
      tick.buttons = {lan::all_controls, 1, 2, 4};
      tick.players = {3, 0x12345678, 0};
      tick.restart = i == 1;
      tick.restart_checkpoint = i == 2;
      tick.skip = i == 3;
      tick.fingerprint = 0x0102030405060708ull + i;
    }

    const auto batch = lan::encode_ticks(start.round, ticks.data(), ticks.size());
    const auto updates = lan::decode_game_message(batch);
    require(updates.event == lan::GameEvent::TICKS && updates.round == start.round &&
            updates.ticks.size() == ticks.size(), "Tick batch did not round-trip");
    for (std::size_t i = 0; i < ticks.size(); ++i)
    {
      const auto& expected = ticks[i];
      const auto& actual = updates.ticks[i];
      require(actual.number == expected.number && actual.duration == expected.duration &&
              actual.buttons == expected.buttons && actual.players == expected.players &&
              actual.restart == expected.restart && actual.restart_checkpoint == expected.restart_checkpoint &&
              actual.skip == expected.skip && actual.fingerprint == expected.fingerprint,
              "Tick data changed during round-trip");
    }

    for (bool paused : {false, true})
    {
      const auto message = lan::decode_game_message(lan::encode_pause(start.round, paused));
      require(message.event == lan::GameEvent::PAUSE && message.paused == paused, "Pause did not round-trip");
    }
    require(lan::decode_game_message(lan::encode_end(start.round)).event == lan::GameEvent::END,
            "End did not round-trip");

    reject({batch.begin(), batch.end() - 1});
    reject({begin.begin(), begin.end() - 1});
    reject(lan::encode_end(0));
    auto invalid_count = batch;
    invalid_count[5] = 0;
    reject(invalid_count);
    auto trailing = lan::encode_end(start.round);
    trailing.push_back(1);
    reject(trailing);
    ticks[0].buttons[0] = 0x8000;
    reject(lan::encode_ticks(start.round, ticks.data(), 1));
    ticks[0].buttons[0] = 0;
    ticks[0].duration = std::numeric_limits<float>::quiet_NaN();
    reject(lan::encode_ticks(start.round, ticks.data(), 1));
  }
  catch (const std::exception& error)
  {
    std::cerr << error.what() << '\n';
    return 1;
  }
  return 0;
}
