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

#include <algorithm>
#include <array>
#include <string>

namespace lan {

inline constexpr std::array<const char*, 4> level_paths{
  "levels/world1/welcome_antarctica.stl",
  "levels/world1/journey_begins.stl",
  "levels/world1/frosted_fields.stl",
  "levels/bonus1/another_cold_day.stl"
};

inline bool
is_lan_level_path(const std::string& path)
{
  return std::find(level_paths.begin(), level_paths.end(), path) != level_paths.end();
}

} // namespace lan
