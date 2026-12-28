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

#include "gui/menu.hpp"

#include <cstdint>
#include <string>
#include <vector>

class LanMenu final : public Menu
{
private:
  enum class State { INITIAL, IDLE, HOSTING, DISCOVERING, JOINING, CONNECTED };
  enum Entry { HOST = 1, JOIN, DISCOVER, STOP, CHOOSE_LEVEL, FIRST_DISCOVERED };

private:
  static std::string s_last_join_address;
  static std::uint16_t s_last_join_port;

public:
  explicit LanMenu(bool in_game);

  void menu_action(MenuItem& item) override;
  bool on_back_action() override;
  void process_action(const MenuAction& action) override;
  void refresh() override;
  bool is_sensitive() const override { return true; }

private:
  void rebuild();
  void join(std::uint16_t port);
  std::uint16_t entered_port() const;

private:
  const bool m_in_game;
  State m_state;
  std::string m_host_address;
  std::string m_port;
  std::uint16_t m_discovery_port;
  std::vector<std::string> m_discovered_hosts;
  std::string m_last_error;
  MenuItem* m_guest_label;
  bool m_searching;

private:
  LanMenu(const LanMenu&) = delete;
  LanMenu& operator=(const LanMenu&) = delete;
};
