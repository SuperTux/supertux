//  SuperTux
//  Copyright (C) 2018 Ingo Ruhnke <grumbel@gmail.com>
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

#include "math/random.hpp"

#include <cstdint>
#include <ctime>
#include <limits>

Random graphicsRandom;
Random gameRandom;

Random::Random() :
  m_generator(),
  m_saved_generator()
{
}

Random::PreserveGenerator::PreserveGenerator(Random& random) :
  m_random(random),
  m_state(random.m_generator)
{}

Random::PreserveGenerator::~PreserveGenerator()
{
  m_random.m_generator = m_state;
}

void
Random::use_lan_random(int value)
{
  if (!m_saved_generator)
    m_saved_generator = m_generator;
  seed(value);
}

void
Random::leave_lan_random()
{
  if (m_saved_generator)
  {
    m_generator = *m_saved_generator;
    m_saved_generator.reset();
  }
}

void
Random::seed(int v)
{
  if (v <= 0)
    v = static_cast<int>(std::time(nullptr)); // Use the UNIX timestamp of the current time as a seed.

  m_generator.seed(v);
}

int
Random::rand()
{
  return rand(0, std::numeric_limits<int>::max());
}

int
Random::rand(int v)
{
  return rand(0, v);
}

int
Random::rand(int u, int v)
{
  // The standard distributions do not specify how to map a generator's
  // output to this range. Use the same mapping on every LAN peer.
  if (m_saved_generator)
  {
    if (v <= u)
      return u;
    const auto range = static_cast<std::uint64_t>(static_cast<std::int64_t>(v) - u);
    constexpr std::uint64_t generator_range = std::uint64_t{1} << 32;
    const std::uint64_t limit = generator_range - generator_range % range;
    std::uint64_t sample;
    do { sample = m_generator(); } while (sample >= limit);
    return static_cast<int>(static_cast<std::int64_t>(u) + static_cast<std::int64_t>(sample % range));
  }
  std::uniform_int_distribution<int> dist(u, v - 1);
  return dist(m_generator);
}

float
Random::randf(float v)
{
  return randf(0.f, v);
}

float
Random::randf(float u, float v)
{
  if (m_saved_generator)
  {
    constexpr float scale = 1.f / 16777216.f;
    const float fraction = static_cast<float>(m_generator() >> 8) * scale;
    return u + (v - u) * fraction;
  }
  std::uniform_real_distribution<float> dist(u, v);
  return dist(m_generator);
}
