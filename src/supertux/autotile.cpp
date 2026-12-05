//  SuperTux
//  Copyright (C) 2020 A. Semphris <semphris@protonmail.com>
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

#include "supertux/autotile.hpp"

#include <bitset>

#include "util/log.hpp"

// AutotileMask.

AutotileMask::AutotileMask(uint8_t mask, bool center) :
  m_mask(mask),
  m_center(center)
{
}

bool
AutotileMask::matches(uint8_t mask, bool center) const
{
  return mask == m_mask && center == m_center;
}

// Autotile.

Autotile::Autotile(uint32_t tile_id, const std::vector<std::pair<uint32_t, AltConditions>>& alt_tiles, const std::vector<AutotileMask>& masks, bool solid) :
  m_tile_id(tile_id),
  m_alt_tiles(alt_tiles),
  m_masks(std::move(masks)),
  m_matches_cache(),
  m_is_amongst_cache(),
  m_solid(solid)
{
}

bool
Autotile::matches(uint8_t num_mask, bool center)
{
  auto arg_pair = std::make_pair(num_mask, center);

  if (m_matches_cache.find(arg_pair) != m_matches_cache.end())
  {
    return m_matches_cache[arg_pair];
  }

  for (auto &l_mask : m_masks)
  {
    if (l_mask.matches(num_mask, center))
    {
      m_matches_cache[arg_pair] = true;
      return true;
    }
  }

  m_matches_cache[arg_pair] = false;
  return false;
}

uint32_t
Autotile::pick_tile(int x, int y) const
{
  // Needed? Not needed?
  // Could avoid pointless computation.
  if (m_alt_tiles.empty())
    return m_tile_id;

  // srand() and rand() are inconsistent across platforms (Windows)
  // srand(x * 32768 + y);
  // float rnd_val = static_cast<float>(rand()) / static_cast<float>(RAND_MAX);

  float rnd_val = static_cast<float>(
    (
      x * 371 + y * 49173 + (x * x * y) % 32769 + (y * y * x + x * x * x ) % 65537
    ) % 256
  ) / 256.0f;

  for (const auto& pair : m_alt_tiles)
  {
    const AltConditions& cond = pair.second;
    if (cond.weight <= 0.f && cond.period_x.first == 0 && cond.period_y.first == 0)
      continue;

    if (cond.period_x.first != 0 && x % cond.period_x.first != cond.period_x.second)
      continue;
    if (cond.period_y.first != 0 && y % cond.period_y.first != cond.period_y.second)
      continue;
    if (cond.weight > 0.f)
    {
      rnd_val -= cond.weight;
      if (rnd_val > 0.f)
        continue;
    }

    return pair.first;
  }

  return m_tile_id;
}

bool
Autotile::is_amongst(uint32_t tile)
{
  if (tile == m_tile_id)
    return true;

  if (m_is_amongst_cache.find(tile) != m_is_amongst_cache.end())
  {
    return m_is_amongst_cache[tile];
  }

  for (const auto& pair : m_alt_tiles)
    if (pair.first == tile)
    {
      m_is_amongst_cache[tile] = true;
      return true;
    }

  m_is_amongst_cache[tile] = false;
  return false;
}

uint8_t
Autotile::get_first_mask() const
{
  if (!m_masks.empty())
    return m_masks[0].get_mask();
  return 0;
}

// AutotileSet.

std::vector<std::unique_ptr<AutotileSet>> AutotileSet::m_autotilesets;

AutotileSet::AutotileSet(const std::vector<Autotile*>& tiles, uint32_t default_tile, const std::string& name, bool corner) :
  m_autotiles(tiles),
  m_is_member_cache(),
  m_is_solid_cache(),
  m_mask_cache(),
  m_autotile_cache(),
  m_default(default_tile),
  m_name(name),
  m_corner(corner)
{
}

AutotileSet::~AutotileSet()
{
  for (Autotile* autotile : m_autotiles)
    delete autotile;
}

/*
AutotileSet*
AutotileSet::get_tileset_from_tile(uint32_t tile_id)
{
  if (tile_id == 0)
  {
    return nullptr;
  }

  if (m_autotilesets->size() == 0)
  {
    // TODO: Add possibility to include external autotile config files
    AutotileParser* parser = new AutotileParser(m_autotilesets, "/images/autotiles.satc");
    parser->parse();
  }

  for (auto& ats : *m_autotilesets)
  {
    if (ats->is_member(tile_id))
    {
      return ats;
    }
  }
  return nullptr;
}
*/

uint32_t
AutotileSet::get_autotile(uint32_t tile_id,
    bool top_left, bool top, bool top_right,
    bool left, bool center, bool right,
    bool bottom_left, bool bottom, bool bottom_right,
    int x, int y)
{
  uint8_t num_mask = 0;

  if (m_corner)
  {
    if (bottom_right) num_mask = static_cast<uint8_t>(num_mask + 0x01);
    if (bottom_left)  num_mask = static_cast<uint8_t>(num_mask + 0x02);
    if (top_right)    num_mask = static_cast<uint8_t>(num_mask + 0x04);
    if (top_left)     num_mask = static_cast<uint8_t>(num_mask + 0x08);
    center = true;
  }
  else
  {
    // num_mask += 0x01;
    //   clang will complain
    // num_mask += static_cast<uint8_t>(0x01);
    //   gcc will complain
    // num_mask = (num_mask + 0x01) & 0xff;
    //   (from a stackoverflow.com question) gcc still complains
    // EDIT : It appears that GCC makes all integers calculations in "int" type,
    //        so you have to re-cast every single time :^)
    if (bottom_right) num_mask = static_cast<uint8_t>(num_mask + 0x01);
    if (bottom)       num_mask = static_cast<uint8_t>(num_mask + 0x02);
    if (bottom_left)  num_mask = static_cast<uint8_t>(num_mask + 0x04);
    if (right)        num_mask = static_cast<uint8_t>(num_mask + 0x08);
    if (left)         num_mask = static_cast<uint8_t>(num_mask + 0x10);
    if (top_right)    num_mask = static_cast<uint8_t>(num_mask + 0x20);
    if (top)          num_mask = static_cast<uint8_t>(num_mask + 0x40);
    if (top_left)     num_mask = static_cast<uint8_t>(num_mask + 0x80);
  }

  auto cache_pair = std::make_pair(num_mask, center);
  if (m_autotile_cache.find(cache_pair) != m_autotile_cache.end())
  {
    if (m_autotile_cache[cache_pair] == nullptr)
    {
      return center ? get_default_tile() : 0;
    }
    return m_autotile_cache[cache_pair]->pick_tile(x, y);
  }

  for (auto *autotile : m_autotiles)
  {
    if (autotile->matches(num_mask, center))
    {
      m_autotile_cache[cache_pair] = autotile;
      return autotile->pick_tile(x, y);
    }
  }
  m_autotile_cache[cache_pair] = nullptr;
  return center ? get_default_tile() : 0;
}

bool
AutotileSet::is_member(uint32_t tile_id)
{
  if (m_is_member_cache.find(tile_id) != m_is_member_cache.end())
  {
    return m_is_member_cache[tile_id];
  }

  for (auto& tile : m_autotiles)
  {
    if (tile->get_tile_id() == tile_id)
    {
      m_is_member_cache[tile_id] = true;
      return true;
    }
    else
    {
      for (const auto& pair : tile->get_all_tile_ids())
      {
        if (pair.first == tile_id)
        {
          m_is_member_cache[tile_id] = true;
          return true;
        }
      }
    }
  }

  // m_default should *never* be 0 (always a valid solid tile,
  // even if said tile isn't part of the tileset).
  m_is_member_cache[tile_id] = (tile_id == m_default && m_default != 0);
  return m_is_member_cache[tile_id];
}

bool
AutotileSet::is_solid(uint32_t tile_id)
{
  if (!is_member(tile_id))
    return false;

  if (m_is_solid_cache.find(tile_id) != m_is_solid_cache.end())
  {
    return m_is_solid_cache[tile_id];
  }

  for (auto* tile : m_autotiles)
  {
    if (tile->get_tile_id() == tile_id)
    {
      m_is_solid_cache[tile_id] = tile->is_solid();
      return tile->is_solid();
    }
    else
    {
      for (const auto& pair : tile->get_all_tile_ids())
      {
        if (pair.first == tile_id)
        {
          m_is_solid_cache[tile_id] = tile->is_solid();
          return tile->is_solid();
        }
      }
    }
  }

  //log_warning << "Called AutotileSet::is_solid() with a tile_id that isn't in the Autotileset, yet that returns is_member() = true." << std::endl;

  // m_default should *never* be 0 (always a valid solid tile,
  // even if said tile isn't part of the tileset).
  m_is_solid_cache[tile_id] = (tile_id == m_default && m_default != 0);
  return m_is_solid_cache[tile_id];
}

uint8_t
AutotileSet::get_mask_from_tile(uint32_t tile)
{
  if (m_mask_cache.find(tile) != m_mask_cache.end())
  {
    return m_mask_cache[tile];
  }

  for (auto* autotile : m_autotiles)
  {
    if (autotile->is_amongst(tile))
    {
      m_mask_cache[tile] = autotile->get_first_mask();
      return m_mask_cache[tile];
    }
  }
  m_mask_cache[tile] = static_cast<uint8_t>(0);
  return m_mask_cache[tile];
}

void
AutotileSet::validate(int32_t start, int32_t end) const
{
  // Corner autotiles are always empty if all 4 corners are, but regular
  // autotiles should have a valid tile ID that can be surrounded by emptiness.
  for (int mask = (m_corner ? 1 : 0); mask <= (m_corner ? 15 : 255); mask++)
  {
    uint8_t num_mask = static_cast<uint8_t>(mask);
    bool tile_exists = false;
    uint32_t tile_nonsolid = 0; // Relevant only for non-corner autotiles.
    uint32_t tile_with_that_mask = 0; // Used to help users debug.

    for (auto* autotile : m_autotiles)
    {
      if (autotile->matches(num_mask, true))
      {
        if (tile_exists)
        {
          log_warning << "Autotileset '" << m_name
                      << "' (range " << (start ? std::to_string(start) : "...") << "-" << (end ? std::to_string(end) : "...") << "): mask "
                      << (m_corner ? std::bitset<4>(mask).to_string() : std::bitset<8>(mask).to_string()) << " corresponds both to tile " << tile_with_that_mask << " and " << autotile->get_tile_id() << std::endl;
        }
        else
        {
          tile_exists = true;
          tile_with_that_mask = autotile->get_tile_id();
        }
      }

      if (autotile->matches(num_mask, false))
      {
        if (tile_nonsolid)
        {
          log_warning << "Autotileset '" << m_name
                      << "' (range " << (start ? std::to_string(start) : "...") << "-" << (end ? std::to_string(end) : "...") << "): non-solid mask "
                      << (m_corner ? std::bitset<4>(mask).to_string() : std::bitset<8>(mask).to_string()) << " corresponds both to tile " << tile_with_that_mask << " and " << autotile->get_tile_id() << std::endl;
        }
        else
        {
          tile_nonsolid = autotile->get_tile_id();
        }
      }
    }

    if (!tile_exists)
    {
      log_warning << "Autotileset '" << m_name
                  << "' (range " << (start ? std::to_string(start) : "...") << "-" << (end ? std::to_string(end) : "...") << "): mask "
                  << (m_corner ? std::bitset<4>(mask).to_string() : std::bitset<8>(mask).to_string()) << " has no corresponding tile" << std::endl;
    }
  }
}
