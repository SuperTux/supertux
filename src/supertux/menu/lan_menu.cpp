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


#include "config.h"

#ifdef ENABLE_LAN_COOP

#include "supertux/menu/lan_menu.hpp"

#include <algorithm>
#include <charconv>
#include <stdexcept>

#include <fmt/format.h>

#include "gui/dialog.hpp"
#include "gui/item_action.hpp"
#include "gui/item_inactive.hpp"
#include "gui/item_textfield.hpp"
#include "gui/menu_manager.hpp"
#include "network/lan_transport.hpp"
#include "supertux/lan_levels.hpp"
#include "supertux/lan_session.hpp"
#include "supertux/level_parser.hpp"
#include "util/gettext.hpp"

namespace {

class LanLevelMenu final : public Menu
{
public:
  LanLevelMenu()
  {
    add_label(_("Choose LAN Level"));
    add_hl();

    bool found_level = false;
    for (const char* path : lan::level_paths)
    {
      const std::string name = LevelParser::get_level_name(path);
      if (name.empty())
        continue;

      found_level = true;
      add_entry(name, [path] {
        try {
          lan::session().start_level(path);
        } catch (const std::exception& err) {
          Dialog::show_message(err.what());
        }
      });
    }

    if (!found_level)
      add_inactive(_("No built-in LAN levels found."), true);

    add_hl();
    add_back(_("Back"));
  }

  void menu_action(MenuItem&) override {}
};

} // namespace

std::string LanMenu::s_last_join_address;
std::uint16_t LanMenu::s_last_join_port = lan::default_port;

LanMenu::LanMenu(bool in_game) :
  m_in_game(in_game),
  m_state(State::INITIAL),
  m_host_address(s_last_join_address),
  m_port(std::to_string(s_last_join_address.empty() ? lan::session().port() : s_last_join_port)),
  m_discovery_port(lan::default_port),
  m_discovered_hosts(),
  m_last_error(lan::session().error()),
  m_guest_label(nullptr),
  m_searching(false)
{
  refresh();
}

bool
LanMenu::on_back_action()
{
  if (m_searching)
  {
    lan::session().stop_discovery();
    m_searching = false;
    return false;
  }

  if (lan::session().joining())
    lan::session().stop();

  get_item(get_active_item()).deactivate();
  return true;
}

void
LanMenu::process_action(const MenuAction& action)
{
  if (action == MenuAction::NONE)
    refresh();

  Menu::process_action(action);
}

void
LanMenu::refresh()
{
  const auto& session = lan::session();
  State next_state = State::IDLE;
  if (session.hosting())
    next_state = State::HOSTING;
  else if (session.joining())
    next_state = State::JOINING;
  else if (session.connected())
    next_state = State::CONNECTED;
  else if (m_searching)
    next_state = State::DISCOVERING;

  if (next_state != m_state ||
      (next_state == State::DISCOVERING && m_discovered_hosts != session.discovered_hosts()))
  {
    std::string selected_host;
    if (m_state == State::DISCOVERING)
    {
      const int selection = get_active_item_id() - FIRST_DISCOVERED;
      if (selection >= 0 && static_cast<std::size_t>(selection) < m_discovered_hosts.size())
        selected_host = m_discovered_hosts[static_cast<std::size_t>(selection)];
    }

    m_state = next_state;
    m_discovered_hosts = (m_state == State::DISCOVERING) ? session.discovered_hosts()
                                                       : std::vector<std::string>();
    rebuild();

    const auto selected = std::find(m_discovered_hosts.begin(), m_discovered_hosts.end(), selected_host);
    if (selected != m_discovered_hosts.end())
      set_active_item_id(FIRST_DISCOVERED + static_cast<int>(selected - m_discovered_hosts.begin()));
  }

  if (m_guest_label)
  {
    const std::string status = fmt::format(fmt::runtime(_("Guests connected: {}/{}")),
                                           session.guest_count(), lan::max_guests);
    if (m_guest_label->get_text() != status)
    {
      m_guest_label->set_text(status);
      calculate_width();
    }
  }

  if (m_last_error != session.error())
  {
    m_last_error = session.error();
    if (!m_last_error.empty() && next_state == State::IDLE)
      Dialog::show_message(fmt::format(fmt::runtime(_("LAN connection ended.\n{}")), m_last_error));
  }
}

void
LanMenu::rebuild()
{
  m_guest_label = nullptr;
  clear();
  add_label(_("LAN Co-op"));
  add_hl();

  switch (m_state)
  {
    case State::HOSTING:
      add_inactive(fmt::format(fmt::runtime(_("Listening on TCP port {}")), lan::session().port()), true);
      m_guest_label = &add_inactive({}, true);
      if (!m_in_game)
        add_entry(CHOOSE_LEVEL, _("Choose Level"))
          .set_help(_("Select a built-in level for the LAN session."));
      add_entry(STOP, _("Stop Hosting"));
      break;

    case State::DISCOVERING:
      add_inactive(fmt::format(fmt::runtime(_("Looking for LAN games on port {}")), m_discovery_port), true);
      for (std::size_t i = 0; i < m_discovered_hosts.size(); ++i)
        add_entry(FIRST_DISCOVERED + static_cast<int>(i), m_discovered_hosts[i]);
      break;

    case State::JOINING:
      add_inactive(_("Connecting to the host…"), true);
      add_entry(STOP, _("Cancel Connection"));
      break;

    case State::CONNECTED:
      add_inactive(_("Waiting for the host to start a level…"), true);
      add_entry(STOP, _("Leave Game"));
      break;

    case State::IDLE:
      if (!m_in_game)
      {
        add_entry(HOST, _("Host LAN Game"))
          .set_help(_("Play built-in levels with up to three LAN guests."));
        add_textfield(_("Host IPv4 address"), &m_host_address)
          .set_help(_("Enter the LAN address of the computer hosting the game."));
        add_textfield(_("TCP port"), &m_port)
          .set_help(_("Use the same port on the host and guest computers."));
        add_entry(JOIN, _("Join LAN Game"))
          .set_help(_("Use the same SuperTux build and game data as the host."));
        add_entry(DISCOVER, _("Find LAN Games"));
      }
      else
      {
        add_inactive(_("No LAN game is running."), true);
      }
      break;

    case State::INITIAL:
      break;
  }

  add_hl();
  add_back(_("Back"));
  if (m_state == State::IDLE && !m_in_game && !s_last_join_address.empty())
    set_active_item_id(JOIN);
}

std::uint16_t
LanMenu::entered_port() const
{
  unsigned port = 0;
  const char* const end = m_port.data() + m_port.size();
  const auto result = std::from_chars(m_port.data(), end, port);
  if (result.ec != std::errc{} || result.ptr != end || port == 0 || port > 65535)
    throw std::runtime_error(_("Enter a TCP port between 1 and 65535."));

  return static_cast<std::uint16_t>(port);
}

void
LanMenu::join(std::uint16_t port)
{
  lan::session().join(m_host_address, port);
  s_last_join_address = m_host_address;
  s_last_join_port = port;
  refresh();
}

void
LanMenu::menu_action(MenuItem& item)
{
  try
  {
    switch (item.get_id())
    {
      case HOST:
        lan::session().host(entered_port());
        refresh();
        break;

      case JOIN:
        join(entered_port());
        break;

      case DISCOVER:
        m_discovery_port = entered_port();
        lan::session().start_discovery(m_discovery_port);
        m_searching = true;
        refresh();
        break;

      case STOP:
        lan::session().stop();
        refresh();
        break;

      case CHOOSE_LEVEL:
        MenuManager::instance().push_menu(std::make_unique<LanLevelMenu>());
        break;

      default:
        if (item.get_id() >= FIRST_DISCOVERED && m_state == State::DISCOVERING)
        {
          const auto index = static_cast<std::size_t>(item.get_id() - FIRST_DISCOVERED);
          m_host_address = m_discovered_hosts.at(index);
          lan::session().stop_discovery();
          m_searching = false;
          join(m_discovery_port);
        }
        break;
    }
  }
  catch (const std::exception& err)
  {
    refresh();
    Dialog::show_message(err.what());
  }
}

#endif
