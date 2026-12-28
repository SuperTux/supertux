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

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace lan {

namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr std::size_t s_max_level_path_size = 192;

void append(Bytes& data, std::uint64_t value, unsigned bytes)
{
  for (unsigned i = bytes; i > 0; --i)
    data.push_back(static_cast<std::uint8_t>(value >> ((i - 1) * 8)));
}

class Reader final
{
public:
  explicit Reader(const Bytes& data) : m_data(data), m_pos(0) {}

  std::uint64_t take(unsigned count)
  {
    require(count);
    std::uint64_t value = 0;
    for (unsigned i = 0; i < count; ++i)
      value = (value << 8) | m_data[m_pos++];
    return value;
  }

  std::string take_string(std::size_t count)
  {
    require(count);
    std::string value(m_data.begin() + m_pos, m_data.begin() + m_pos + count);
    m_pos += count;
    return value;
  }

  void finish() const
  {
    if (m_pos != m_data.size())
      throw std::runtime_error("Trailing LAN message data");
  }

private:
  void require(std::size_t count) const
  {
    if (count > m_data.size() - m_pos)
      throw std::runtime_error("Truncated LAN message");
  }

private:
  const Bytes& m_data;
  std::size_t m_pos;
};

void append_tick(Bytes& data, const Tick& tick)
{
  append(data, tick.number, 4);
  std::uint32_t bits = 0;
  static_assert(sizeof(bits) == sizeof(tick.duration));
  std::memcpy(&bits, &tick.duration, sizeof(bits));
  append(data, bits, 4);
  for (const auto mask : tick.buttons)
    append(data, mask, 2);
  for (const auto player : tick.players)
    append(data, player, 4);
  append(data, (tick.restart ? 1u : 0u) | (tick.restart_checkpoint ? 2u : 0u) |
               (tick.skip ? 4u : 0u), 1);
  append(data, tick.fingerprint, 8);
}

Tick read_tick(Reader& reader)
{
  Tick tick;
  tick.number = static_cast<std::uint32_t>(reader.take(4));
  const auto bits = static_cast<std::uint32_t>(reader.take(4));
  std::memcpy(&tick.duration, &bits, sizeof(bits));
  if (!std::isfinite(tick.duration) || tick.duration <= 0.f || tick.duration > 0.06f)
    throw std::runtime_error("Invalid LAN tick duration");

  for (auto& mask : tick.buttons)
  {
    mask = static_cast<std::uint16_t>(reader.take(2));
    if ((mask & ~all_controls) != 0)
      throw std::runtime_error("Invalid LAN controls");
  }

  for (auto& player : tick.players)
    player = static_cast<std::uint32_t>(reader.take(4));

  const auto flags = reader.take(1);
  if (flags > 7)
    throw std::runtime_error("Invalid LAN tick flags");
  tick.restart = (flags & 1u) != 0;
  tick.restart_checkpoint = (flags & 2u) != 0;
  tick.skip = (flags & 4u) != 0;
  tick.fingerprint = reader.take(8);
  return tick;
}

Bytes header(GameEvent event, std::uint32_t round)
{
  Bytes data{static_cast<std::uint8_t>(event)};
  append(data, round, 4);
  return data;
}

} // namespace

std::vector<std::uint8_t>
encode_begin(const LevelStart& start)
{
  if (start.path.empty() || start.path.size() > s_max_level_path_size)
    throw std::invalid_argument("Invalid LAN level path length");
  auto data = header(GameEvent::BEGIN, start.round);
  append(data, start.seed, 4);
  append(data, start.path.size(), 1);
  data.insert(data.end(), start.path.begin(), start.path.end());
  data.insert(data.end(), start.fingerprint.begin(), start.fingerprint.end());
  return data;
}

std::vector<std::uint8_t>
encode_ticks(std::uint32_t round, const Tick* ticks, std::size_t count)
{
  if (count == 0 || count > tick_batch_limit)
    throw std::invalid_argument("Invalid LAN tick batch length");
  auto data = header(GameEvent::TICKS, round);
  append(data, count, 1);
  for (std::size_t i = 0; i < count; ++i)
    append_tick(data, ticks[i]);
  return data;
}

std::vector<std::uint8_t>
encode_end(std::uint32_t round)
{
  return header(GameEvent::END, round);
}

std::vector<std::uint8_t>
encode_pause(std::uint32_t round, bool paused)
{
  auto data = header(GameEvent::PAUSE, round);
  data.push_back(paused ? 1 : 0);
  return data;
}

GameMessage
decode_game_message(const std::vector<std::uint8_t>& bytes)
{
  Reader reader(bytes);
  GameMessage message;
  message.event = static_cast<GameEvent>(reader.take(1));
  message.round = static_cast<std::uint32_t>(reader.take(4));
  if (message.round == 0)
    throw std::runtime_error("Invalid LAN round identifier");

  switch (message.event)
  {
    case GameEvent::BEGIN:
    {
      message.start.round = message.round;
      message.start.seed = static_cast<std::uint32_t>(reader.take(4));
      const auto length = reader.take(1);
      if (message.start.seed == 0 || message.start.seed > 0x7fffffffu ||
          length == 0 || length > s_max_level_path_size)
        throw std::runtime_error("Invalid LAN level description");
      message.start.path = reader.take_string(length);
      for (auto& byte : message.start.fingerprint)
        byte = static_cast<std::uint8_t>(reader.take(1));
      break;
    }
    case GameEvent::TICKS:
    {
      const auto count = reader.take(1);
      if (count == 0 || count > tick_batch_limit)
        throw std::runtime_error("Invalid LAN tick batch");
      message.ticks.reserve(count);
      for (std::size_t i = 0; i < count; ++i)
        message.ticks.push_back(read_tick(reader));
      break;
    }
    case GameEvent::END:
      break;
    case GameEvent::PAUSE:
    {
      const auto paused = reader.take(1);
      if (paused > 1)
        throw std::runtime_error("Invalid LAN pause state");
      message.paused = paused != 0;
      break;
    }
    default:
      throw std::runtime_error("Unknown LAN message type");
  }
  reader.finish();
  return message;
}

} // namespace lan
