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

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

#include "network/lan_transport.hpp"

namespace {

constexpr char s_localhost[] = "127.0.0.1";
using Clients = std::array<lan::Transport, lan::max_guests + 1>;

template<typename Condition>
void
wait_until(lan::Transport& host, Clients& clients, Condition condition, const char* failure)
{
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
  do
  {
    host.poll();
    for (auto& client : clients)
      client.poll();

    if (condition())
      return;

    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  while (std::chrono::steady_clock::now() < deadline);

  throw std::runtime_error(failure);
}

void
require(bool condition, const char* failure)
{
  if (!condition)
    throw std::runtime_error(failure);
}

} // namespace

int main()
{
  try
  {
    lan::Transport host;
    Clients clients{};
    host.host(0);
    const std::uint16_t port = host.host_port();
    require(port != 0, "The OS must assign a port.");

    for (std::size_t slot = 0; slot < lan::max_guests; ++slot)
    {
      auto& client = clients[slot];
      client.join(s_localhost, port);
      wait_until(host, clients, [&client] { return client.connected(); }, "Client could not join.");
      require(client.player_slot() == static_cast<int>(slot) && host.guests()[slot].connected,
              "Host and client disagree on the assigned slot.");
    }

    auto& overflow = clients.back();
    overflow.join(s_localhost, port);
    wait_until(host, clients, [&overflow] { return !overflow.joining(); },
               "The host did not respond to a join request when full.");
    require(!overflow.connected(), "The host admitted too many guests.");

    auto& client = clients.front();
    client.send_input(128);
    client.send_input(0);
    wait_until(host, clients, [&host] { return host.consume_pressed(0) == 128; },
               "A fast tap did not reach the simulation.");
    require(host.consume_pressed(0) == 0 && host.guests()[0].buttons == 0,
            "The fast tap was repeated or left a button pressed.");

    using Bytes = std::vector<std::uint8_t>;
    const Bytes large_game_packet(lan::max_game_packet_bytes, 42);
    host.send_game({1});
    host.send_game_to(0, large_game_packet);
    host.send_game({2});

    std::array<std::vector<Bytes>, lan::max_guests> guest_messages{};
    wait_until(host, clients, [&clients, &guest_messages]
    {
      for (std::size_t slot = 0; slot < lan::max_guests; ++slot)
      {
        for (auto& packet : clients[slot].take_game_packets())
        {
          require(packet.slot == -1, "The client did not identify the host as sender.");
          guest_messages[slot].push_back(std::move(packet.data));
        }
      }
      return guest_messages[0].size() == 3 && guest_messages[1].size() == 2 &&
             guest_messages[2].size() == 2;
    }, "Lost ordered game messages.");
    require(guest_messages[0] == std::vector<Bytes>{{1}, large_game_packet, {2}} &&
            guest_messages[1] == std::vector<Bytes>{{1}, {2}} &&
            guest_messages[2] == std::vector<Bytes>{{1}, {2}},
            "Broadcast and direct messages lost their order or reached the wrong guests.");

    client.send_game({11});
    clients[2].send_game({13});
    client.send_game({12});

    std::array<std::vector<Bytes>, lan::max_guests> host_messages{};
    wait_until(host, clients, [&host, &host_messages]
    {
      for (auto& packet : host.take_game_packets())
      {
        require(packet.slot >= 0 && static_cast<std::size_t>(packet.slot) < lan::max_guests,
                "The host did not identify the sending guest.");
        host_messages[static_cast<std::size_t>(packet.slot)].push_back(std::move(packet.data));
      }
      return host_messages[0].size() == 2 && host_messages[2].size() == 1;
    }, "Guest game packets did not reach the host.");
    require(host_messages[0] == std::vector<Bytes>{{11}, {12}} && host_messages[1].empty() &&
            host_messages[2] == std::vector<Bytes>{{13}},
            "Guest messages lost their sender identity or order.");

    bool rejected_large_packet = false;
    try
    {
      host.send_game(Bytes(lan::max_game_packet_bytes + 1, 0));
    }
    catch (const std::invalid_argument&)
    {
      rejected_large_packet = true;
    }
    require(rejected_large_packet, "An oversized message was accepted by the send API.");

    client.send_input(1);
    wait_until(host, clients, [&host] { return host.guests()[0].buttons == 1; },
               "The held input did not reach the host.");
    const auto generation = host.guests()[0].generation;
    for (int i = 0; i < 4096 && host.guests()[0].connected; ++i)
      host.send_game_to(0, {3});
    require(!host.guests()[0].connected && host.guests()[1].connected &&
            host.guests()[2].connected, "The host did not remove only the blocked guest.");
    wait_until(host, clients, [&client] { return !client.connected(); },
               "The guest with a full send backlog did not detect the disconnect.");
    require(host.guests()[0].buttons == 0 && host.consume_pressed(0) == 0,
            "Input from a disconnected guest remained active.");

    overflow.join(s_localhost, port);
    wait_until(host, clients, [&overflow] { return overflow.connected(); },
               "A new guest could not fill the released slot.");
    require(overflow.player_slot() == 0 && host.guests()[0].generation != generation,
            "The reused slot did not identify a new guest.");

    for (int i = 0; i < 64 && overflow.connected(); ++i)
    {
      host.send_game_to(0, large_game_packet);
      host.poll();
      for (auto& guest : clients)
        guest.poll();
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    wait_until(host, clients, [&overflow] { return !overflow.connected(); },
               "The client kept reading after its receive backlog filled.");
    require(overflow.error() == "The LAN game receive queue is full.",
            "The guest did not report its receive backlog overflow.");

    host.disconnect_guest(1);
    wait_until(host, clients, [&clients] { return !clients[1].connected(); },
               "The removed guest did not detect the host disconnect.");
    host.stop();
    wait_until(host, clients, [&clients] { return !clients[2].connected(); },
               "The client did not detect the host leaving.");
    require(clients[2].player_slot() == -1, "The client retained a slot after disconnecting.");
  }
  catch (const std::exception& error)
  {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
