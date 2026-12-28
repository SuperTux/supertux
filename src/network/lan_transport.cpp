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

#include "network/lan_transport.hpp"

#include <algorithm>
#include <chrono>
#include <deque>
#include <stdexcept>
#include <utility>

#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
#  include <winsock2.h>
#  include <ws2tcpip.h>
#elif !defined(__EMSCRIPTEN__)
#  include <arpa/inet.h>
#  include <cerrno>
#  include <fcntl.h>
#  include <netinet/tcp.h>
#  include <poll.h>
#  include <sys/socket.h>
#  include <unistd.h>
#endif

namespace lan {

#ifndef __EMSCRIPTEN__

namespace {

using Clock = std::chrono::steady_clock;
using Bytes = std::vector<std::uint8_t>;
using SharedPacket = std::shared_ptr<const Bytes>;

constexpr auto s_handshake_timeout = std::chrono::seconds(5);
constexpr auto s_idle_timeout = std::chrono::seconds(5);
constexpr auto s_stalled_write_timeout = std::chrono::seconds(2);
constexpr auto s_heartbeat_interval = std::chrono::seconds(1);
constexpr auto s_input_interval = std::chrono::milliseconds(125);
constexpr auto s_input_timeout = std::chrono::milliseconds(500);
constexpr auto s_discovery_interval = std::chrono::milliseconds(750);
constexpr auto s_discovery_expiry = std::chrono::seconds(3);
constexpr std::size_t s_game_backlog_bytes = 2 * 1024 * 1024;
constexpr std::size_t s_game_backlog_messages = 2048;

// The wire format is one message type byte, a four-byte big endian length,
// then the payload. Advertise the protocol independently of the game version.
constexpr std::uint8_t s_protocol_version = 2;
constexpr std::array<std::uint8_t, 6> s_protocol = {'S', 'T', 'L', 'A', 'N', s_protocol_version};
constexpr std::array<std::uint8_t, 7> s_discovery_query = {'S', 'T', 'L', 'A', 'N', s_protocol_version, '?'};
constexpr std::array<std::uint8_t, 7> s_discovery_reply = {'S', 'T', 'L', 'A', 'N', s_protocol_version, '!'};
constexpr std::size_t s_header_size = 5;
constexpr std::size_t s_poll_bytes = 2 * (max_game_packet_bytes + s_header_size);

enum class Message : std::uint8_t
{
  HELLO = 1,
  WELCOME,
  INPUT,
  GAME,
  HEARTBEAT,
  REJECT
};

enum class Reject : std::uint8_t
{
  FULL = 1,
  VERSION
};

#ifdef _WIN32
using SocketHandle = SOCKET;
constexpr SocketHandle s_invalid_socket = INVALID_SOCKET;

class SocketSystem final
{
public:
  SocketSystem()
  {
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
      throw std::runtime_error("Can't initialize WinSock.");
  }

  ~SocketSystem() { WSACleanup(); }

private:
  SocketSystem(const SocketSystem&) = delete;
  SocketSystem& operator=(const SocketSystem&) = delete;
};

bool
would_block()
{
  const int error = WSAGetLastError();
  return error == WSAEWOULDBLOCK || error == WSAEINPROGRESS || error == WSAEINTR;
}
#else
using SocketHandle = int;
constexpr SocketHandle s_invalid_socket = -1;

bool
would_block()
{
#if EAGAIN != EWOULDBLOCK
  if (errno == EWOULDBLOCK)
    return true;
#endif
  return errno == EAGAIN || errno == EINPROGRESS || errno == EINTR;
}
#endif

class Socket final
{
public:
  explicit Socket(SocketHandle fd = s_invalid_socket) : m_fd(fd) {}
  ~Socket() { reset(); }

  Socket(Socket&& other) noexcept : m_fd(std::exchange(other.m_fd, s_invalid_socket)) {}
  Socket& operator=(Socket&& other) noexcept
  {
    if (this != &other)
    {
      reset();
      m_fd = std::exchange(other.m_fd, s_invalid_socket);
    }
    return *this;
  }

  inline explicit operator bool() const { return m_fd != s_invalid_socket; }
  inline SocketHandle get() const { return m_fd; }

  void reset()
  {
    if (!*this)
      return;

#ifdef _WIN32
    closesocket(m_fd);
#else
    close(m_fd);
#endif
    m_fd = s_invalid_socket;
  }

  bool set_nonblocking() const
  {
#ifdef _WIN32
    u_long enabled = 1;
    return ioctlsocket(m_fd, FIONBIO, &enabled) == 0;
#else
    const int flags = fcntl(m_fd, F_GETFL, 0);
    return flags >= 0 && fcntl(m_fd, F_SETFL, flags | O_NONBLOCK) == 0 &&
           fcntl(m_fd, F_SETFD, FD_CLOEXEC) == 0;
#endif
  }

  bool set_option(int level, int name) const
  {
    return set_option(level, name, 1);
  }

  bool set_option(int level, int name, int value) const
  {
    return setsockopt(m_fd, level, name,
                      reinterpret_cast<const char*>(&value), sizeof(value)) == 0;
  }

  bool configure_peer() const
  {
#ifdef SO_NOSIGPIPE
    if (!set_option(SOL_SOCKET, SO_NOSIGPIPE))
      return false;
#endif
    // Keep an application-visible bound on how far a slow peer can fall behind.
    set_option(SOL_SOCKET, SO_SNDBUF, 64 * 1024);
    return set_nonblocking() && set_option(IPPROTO_TCP, TCP_NODELAY);
  }

  std::uint16_t local_port() const
  {
    sockaddr_in address{};
#ifdef _WIN32
    int len = sizeof(address);
#else
    socklen_t len = sizeof(address);
#endif
    if (getsockname(m_fd, reinterpret_cast<sockaddr*>(&address), &len) != 0)
      return 0;
    return ntohs(address.sin_port);
  }

  // The write and exception sets both indicate that SO_ERROR is now available.
  int connect_ready() const
  {
#ifdef _WIN32
    fd_set ready;
    fd_set failed;
    FD_ZERO(&ready);
    FD_ZERO(&failed);
    FD_SET(m_fd, &ready);
    FD_SET(m_fd, &failed);
    timeval timeout{};
    return select(0, nullptr, &ready, &failed, &timeout);
#else
    pollfd event{m_fd, POLLOUT, 0};
    return ::poll(&event, 1, 0);
#endif
  }

  bool connect_succeeded() const
  {
    int error = 0;
#ifdef _WIN32
    int len = sizeof(error);
#else
    socklen_t len = sizeof(error);
#endif
    return getsockopt(m_fd, SOL_SOCKET, SO_ERROR,
                      reinterpret_cast<char*>(&error), &len) == 0 && error == 0;
  }

  int write(const std::uint8_t* data, std::size_t size) const
  {
#ifdef MSG_NOSIGNAL
    constexpr int flags = MSG_NOSIGNAL;
#else
    constexpr int flags = 0;
#endif
    return static_cast<int>(send(m_fd, reinterpret_cast<const char*>(data),
                                 static_cast<int>(size), flags));
  }

  int read(std::uint8_t* data, std::size_t size) const
  {
    return static_cast<int>(recv(m_fd, reinterpret_cast<char*>(data),
                                 static_cast<int>(size), 0));
  }

  template<std::size_t Size>
  void send_datagram(const std::array<std::uint8_t, Size>& data, const sockaddr_in& destination) const
  {
    sendto(m_fd, reinterpret_cast<const char*>(data.data()), static_cast<int>(Size), 0,
           reinterpret_cast<const sockaddr*>(&destination), sizeof(destination));
  }

  template<std::size_t Size>
  int read_datagram(std::array<std::uint8_t, Size>& data, sockaddr_in& source) const
  {
#ifdef _WIN32
    int len = sizeof(source);
#else
    socklen_t len = sizeof(source);
#endif
    return static_cast<int>(recvfrom(m_fd, reinterpret_cast<char*>(data.data()),
                                     static_cast<int>(Size), 0,
                                     reinterpret_cast<sockaddr*>(&source), &len));
  }

private:
  SocketHandle m_fd;

private:
  Socket(const Socket&) = delete;
  Socket& operator=(const Socket&) = delete;
};

Bytes
make_packet(Message message, Bytes payload = {})
{
  const auto size = static_cast<std::uint32_t>(payload.size());
  Bytes bytes;
  bytes.reserve(s_header_size + payload.size());
  bytes.push_back(static_cast<std::uint8_t>(message));
  bytes.push_back(static_cast<std::uint8_t>(size >> 24));
  bytes.push_back(static_cast<std::uint8_t>(size >> 16));
  bytes.push_back(static_cast<std::uint8_t>(size >> 8));
  bytes.push_back(static_cast<std::uint8_t>(size));
  bytes.insert(bytes.end(), payload.begin(), payload.end());
  return bytes;
}

Bytes
handshake_packet(Message message, int slot = -1)
{
  Bytes payload(s_protocol.begin(), s_protocol.end());
  if (slot >= 0)
    payload.push_back(static_cast<std::uint8_t>(slot));

  return make_packet(message, std::move(payload));
}

bool
known_protocol(const Bytes& payload)
{
  return std::equal(s_protocol.begin(), s_protocol.end(), payload.begin());
}

bool
valid_packet(Message message, std::size_t size, bool server, bool established)
{
  if (!established)
  {
    if (server)
      return message == Message::HELLO && size == s_protocol.size();

    return (message == Message::WELCOME && size == s_protocol.size() + 1) ||
           (message == Message::REJECT && size == 1);
  }

  if (message == Message::HEARTBEAT)
    return size == 0;

  if (message == Message::GAME)
    return size > 0 && size <= max_game_packet_bytes;

  return server && message == Message::INPUT && size == 2 * sizeof(std::uint16_t);
}

struct Peer final
{
  explicit Peer(Socket connection, Clock::time_point now) :
    socket(std::move(connection)),
    accepted(now),
    last_received(now),
    last_sent(now),
    last_input(now),
    sending_since(now)
  {}

  Socket socket;
  Clock::time_point accepted;
  Clock::time_point last_received;
  Clock::time_point last_sent;
  Clock::time_point last_input;
  Clock::time_point sending_since;
  bool established = false;
  bool connecting = false;
  std::uint16_t buttons = 0;

  std::array<std::uint8_t, s_header_size> header{};
  std::size_t header_received = 0;
  Bytes payload{};
  std::size_t payload_received = 0;

  SharedPacket sending{};
  std::size_t sent = 0;
  bool sending_game = false;
  Bytes control{};
  std::deque<SharedPacket> game_outgoing{};
  std::size_t game_outgoing_bytes = 0;
  std::size_t game_incoming_bytes = 0;
  std::size_t game_incoming_messages = 0;
};

enum class ReadResult
{
  CONTINUE,
  CLOSED,
  INVALID,
  OVERFLOW
};

enum class WriteResult
{
  CONTINUE,
  CLOSED,
  STALLED
};

template<typename Receive>
ReadResult
read_packets(Peer& peer, bool server, Clock::time_point now, const Receive& receive)
{
  // Bound the work per poll even if a peer sends continuously.
  std::size_t budget = s_poll_bytes;
  for (int count = 0; count < 128 && budget > 0; ++count)
  {
    if (peer.header_received < peer.header.size())
    {
      const int amount = peer.socket.read(peer.header.data() + peer.header_received,
                                          std::min(peer.header.size() - peer.header_received, budget));
      if (amount <= 0)
        return amount < 0 && would_block() ? ReadResult::CONTINUE : ReadResult::CLOSED;

      peer.header_received += static_cast<std::size_t>(amount);
      budget -= static_cast<std::size_t>(amount);
      if (peer.header_received < peer.header.size())
        continue;

      const std::size_t payload_size = (static_cast<std::uint32_t>(peer.header[1]) << 24) |
                                       (static_cast<std::uint32_t>(peer.header[2]) << 16) |
                                       (static_cast<std::uint32_t>(peer.header[3]) << 8) |
                                       peer.header[4];
      if (!valid_packet(static_cast<Message>(peer.header[0]), payload_size, server, peer.established))
        return ReadResult::INVALID;

      peer.payload.resize(payload_size);
    }

    if (peer.payload_received < peer.payload.size() && budget > 0)
    {
      const int amount = peer.socket.read(peer.payload.data() + peer.payload_received,
                                          std::min(peer.payload.size() - peer.payload_received, budget));
      if (amount <= 0)
        return amount < 0 && would_block() ? ReadResult::CONTINUE : ReadResult::CLOSED;

      peer.payload_received += static_cast<std::size_t>(amount);
      budget -= static_cast<std::size_t>(amount);
    }

    if (peer.payload_received == peer.payload.size())
    {
      const ReadResult result = receive(static_cast<Message>(peer.header[0]), peer.payload);
      if (result != ReadResult::CONTINUE)
        return result;

      peer.last_received = now;
      peer.header_received = 0;
      peer.payload_received = 0;
      peer.payload.clear();
    }
  }

  return ReadResult::CONTINUE;
}

WriteResult
write_packets(Peer& peer, Clock::time_point now)
{
  if (peer.sending && now - peer.sending_since >= s_stalled_write_timeout)
    return WriteResult::STALLED;

  std::size_t budget = s_poll_bytes;
  for (int count = 0; count < 128 && budget > 0; ++count)
  {
    if (!peer.sending)
    {
      if (!peer.control.empty())
        peer.sending = std::make_shared<const Bytes>(std::exchange(peer.control, {}));
      else if (!peer.game_outgoing.empty())
      {
        peer.sending = peer.game_outgoing.front();
        peer.sending_game = true;
      }
      else
        return WriteResult::CONTINUE;

      peer.sent = 0;
      peer.sending_since = now;
    }

    const int amount = peer.socket.write(peer.sending->data() + peer.sent,
                                         std::min(peer.sending->size() - peer.sent, budget));
    if (amount <= 0)
      return amount < 0 && would_block() ? WriteResult::CONTINUE : WriteResult::CLOSED;

    peer.sent += static_cast<std::size_t>(amount);
    budget -= static_cast<std::size_t>(amount);
    peer.last_sent = now;
    if (peer.sent == peer.sending->size())
    {
      if (peer.sending_game)
      {
        peer.game_outgoing_bytes -= peer.sent;
        peer.game_outgoing.pop_front();
        peer.sending_game = false;
      }
      peer.sending.reset();
    }
  }

  return WriteResult::CONTINUE;
}

SharedPacket
make_game_packet(Bytes data)
{
  if (data.empty() || data.size() > max_game_packet_bytes)
    throw std::invalid_argument("Invalid LAN game message length.");

  return std::make_shared<const Bytes>(make_packet(Message::GAME, std::move(data)));
}

bool
queue_game_packet(Peer& peer, const SharedPacket& packet)
{
  if (peer.game_outgoing.size() >= s_game_backlog_messages ||
      packet->size() > s_game_backlog_bytes - peer.game_outgoing_bytes)
    return false;

  peer.game_outgoing.push_back(packet);
  peer.game_outgoing_bytes += packet->size();
  return true;
}

void
reset_incoming_budget(Peer& peer)
{
  peer.game_incoming_bytes = 0;
  peer.game_incoming_messages = 0;
}

void
reject(const Socket& peer, Reject reason)
{
  const Bytes packet = make_packet(Message::REJECT, {static_cast<std::uint8_t>(reason)});
  peer.write(packet.data(), packet.size());
}

sockaddr_in
make_address(std::uint16_t port)
{
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(port);
  address.sin_addr.s_addr = htonl(INADDR_ANY);
  return address;
}

class Discovery final
{
private:
  struct Host final
  {
    std::string address;
    Clock::time_point last_seen;
  };

public:
  Discovery() : m_responder(), m_browser(), m_port(0), m_last_query(), m_hosts(), m_addresses() {}

  void open_responder(std::uint16_t port)
  {
    Socket responder(socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
    const sockaddr_in address = make_address(port);
    if (responder && responder.set_nonblocking() &&
        bind(responder.get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0)
      m_responder = std::move(responder);
  }

  void open_browser(std::uint16_t port)
  {
    close_browser();
    if (port == 0)
      throw std::runtime_error("Enter a port between 1 and 65535.");

    Socket browser(socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
    const sockaddr_in address = make_address(0);
    if (!browser || !browser.set_nonblocking() || !browser.set_option(SOL_SOCKET, SO_BROADCAST) ||
        bind(browser.get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
      throw std::runtime_error("Can't start searching for LAN games.");

    m_browser = std::move(browser);
    m_port = port;
  }

  void close_browser()
  {
    m_browser.reset();
    m_addresses.clear();
    m_hosts.clear();
    m_last_query = Clock::time_point{};
  }

  void clear()
  {
    m_responder.reset();
    close_browser();
  }

  inline const std::vector<std::string>& addresses() const { return m_addresses; }

  void poll(Clock::time_point now, bool available)
  {
    if (m_responder)
      answer_queries(available);
    if (!m_browser)
      return;

    if (m_last_query == Clock::time_point{} || now - m_last_query >= s_discovery_interval)
    {
      sockaddr_in broadcast = make_address(m_port);
      broadcast.sin_addr.s_addr = htonl(INADDR_BROADCAST);
      m_browser.send_datagram(s_discovery_query, broadcast);
      m_last_query = now;
    }

    bool changed = read_replies(now);
    const auto expired = std::remove_if(m_hosts.begin(), m_hosts.end(), [now](const Host& host)
    {
      return now - host.last_seen >= s_discovery_expiry;
    });
    if (expired != m_hosts.end())
    {
      m_hosts.erase(expired, m_hosts.end());
      changed = true;
    }

    if (changed)
    {
      m_addresses.clear();
      for (const auto& host : m_hosts)
        m_addresses.push_back(host.address);
      std::sort(m_addresses.begin(), m_addresses.end());
    }
  }

private:
  void answer_queries(bool available)
  {
    for (int attempt = 0; attempt < 16; ++attempt)
    {
      sockaddr_in source{};
      // Include a spare byte so oversized datagrams can't match after truncation.
      std::array<std::uint8_t, s_discovery_query.size() + 1> query{};
      const int length = m_responder.read_datagram(query, source);
      if (length < 0 && would_block())
        return;
      if (available && length == static_cast<int>(s_discovery_query.size()) &&
          std::equal(s_discovery_query.begin(), s_discovery_query.end(), query.begin()))
        m_responder.send_datagram(s_discovery_reply, source);
    }
  }

  bool read_replies(Clock::time_point now)
  {
    bool changed = false;
    for (int attempt = 0; attempt < 16; ++attempt)
    {
      sockaddr_in source{};
      std::array<std::uint8_t, s_discovery_reply.size() + 1> reply{};
      const int length = m_browser.read_datagram(reply, source);
      if (length < 0 && would_block())
        break;
      if (length != static_cast<int>(s_discovery_reply.size()) || ntohs(source.sin_port) != m_port ||
          !std::equal(s_discovery_reply.begin(), s_discovery_reply.end(), reply.begin()))
        continue;

      char address[INET_ADDRSTRLEN]{};
      if (!inet_ntop(AF_INET, &source.sin_addr, address, sizeof(address)))
        continue;

      const auto host = std::find_if(m_hosts.begin(), m_hosts.end(), [&address](const Host& item)
      {
        return item.address == address;
      });
      if (host != m_hosts.end())
      {
        host->last_seen = now;
      }
      else if (m_hosts.size() < 32)
      {
        m_hosts.push_back({address, now});
        changed = true;
      }
    }
    return changed;
  }

private:
  Socket m_responder;
  Socket m_browser;
  std::uint16_t m_port;
  Clock::time_point m_last_query;
  std::vector<Host> m_hosts;
  std::vector<std::string> m_addresses;
};

} // namespace

class Transport::Impl final
{
public:
  Impl() : m_listener(), m_discovery(), m_peers(), m_client(), m_guests(), m_pressed(),
           m_game_incoming(), m_error(), m_next_generation(0), m_player_slot(-1),
           m_input(0), m_pending_presses(0), m_last_input_sent() {}

  void host(std::uint16_t port)
  {
    stop();
    init_sockets();

    Socket listen_socket(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (!listen_socket || !listen_socket.set_nonblocking())
      throw std::runtime_error("Can't create the LAN listener.");

#ifdef _WIN32
    // Unlike SO_REUSEADDR on Windows, this prevents a second process hijacking
    // connections to the same port.
    listen_socket.set_option(SOL_SOCKET, SO_EXCLUSIVEADDRUSE);
#else
    listen_socket.set_option(SOL_SOCKET, SO_REUSEADDR);
#endif

    const sockaddr_in address = make_address(port);
    if (bind(listen_socket.get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0 ||
        listen(listen_socket.get(), static_cast<int>(max_guests)) != 0)
      throw std::runtime_error("Can't listen on this port. It may already be in use.");

    m_listener = std::move(listen_socket);
    if (const std::uint16_t assigned_port = m_listener.local_port())
      m_discovery.open_responder(assigned_port);
  }

  void join(const std::string& ipv4, std::uint16_t port)
  {
    stop();
    init_sockets();
    if (port == 0)
      throw std::runtime_error("Enter a port between 1 and 65535.");

    sockaddr_in address = make_address(port);
    if (inet_pton(AF_INET, ipv4.c_str(), &address.sin_addr) != 1)
      throw std::runtime_error("Enter the host's numeric IPv4 address.");

    Socket connection(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (!connection || !connection.configure_peer())
      throw std::runtime_error("Can't create the LAN connection.");

    const bool connecting = connect(connection.get(), reinterpret_cast<const sockaddr*>(&address),
                                    sizeof(address)) != 0;
    if (connecting && !would_block())
      throw std::runtime_error("Can't connect to the LAN host.");

    m_client = std::make_unique<Peer>(std::move(connection), Clock::now());
    m_client->connecting = connecting;
    m_client->control = handshake_packet(Message::HELLO);
  }

  void stop()
  {
    m_listener.reset();
    m_discovery.clear();
    for (auto& peer : m_peers)
      peer.reset();
    m_client.reset();
    m_guests.fill(Guest{});
    m_pressed.fill(0);
    m_game_incoming.clear();
    m_error.clear();
    m_player_slot = -1;
    m_input = 0;
    m_pending_presses = 0;
    m_last_input_sent = Clock::time_point{};
  }

  void poll()
  {
    const auto now = Clock::now();
    m_discovery.poll(now, std::find(m_peers.begin(), m_peers.end(), nullptr) != m_peers.end());
    if (m_listener)
    {
      accept_peers(now);
      for (std::size_t slot = 0; slot < max_guests; ++slot)
      {
        if (m_peers[slot])
          poll_guest(slot, now);
      }
    }

    if (m_client)
      poll_client(now);
  }

  inline bool hosting() const { return static_cast<bool>(m_listener); }
  inline std::uint16_t host_port() const { return m_listener ? m_listener.local_port() : 0; }
  inline bool connected() const { return m_client && m_client->established; }
  inline bool joining() const { return m_client && !m_client->established; }
  inline int player_slot() const { return m_player_slot; }
  inline const std::string& error() const { return m_error; }
  inline const std::array<Guest, max_guests>& guests() const { return m_guests; }
  inline const std::vector<std::string>& discovered_hosts() const { return m_discovery.addresses(); }

  std::uint16_t consume_pressed(unsigned slot)
  {
    return slot < m_pressed.size() ? std::exchange(m_pressed[slot], 0) : 0;
  }

  void start_discovery(std::uint16_t port)
  {
    init_sockets();
    m_discovery.open_browser(port);
  }
  void stop_discovery() { m_discovery.close_browser(); }

  void send_input(std::uint16_t buttons)
  {
    if (m_input != buttons)
    {
      m_pending_presses |= static_cast<std::uint16_t>(buttons & ~m_input);
      m_input = buttons;
      // Send changes in the next poll even if the heartbeat is not due.
      m_last_input_sent = Clock::time_point{};
    }
  }

  void send_game(Bytes data)
  {
    if (m_listener)
    {
      const auto packet = make_game_packet(std::move(data));
      for (std::size_t slot = 0; slot < max_guests; ++slot)
        send_game_to_guest(slot, packet);
    }
    else if (connected())
    {
      if (!queue_game_packet(*m_client, make_game_packet(std::move(data))))
        lose_host("The LAN game send queue is full.");
    }
  }

  void send_game_to(unsigned slot, Bytes data)
  {
    if (slot < max_guests && m_guests[slot].connected)
      send_game_to_guest(slot, make_game_packet(std::move(data)));
  }

  std::vector<GamePacket> take_game_packets()
  {
    for (auto& peer : m_peers)
    {
      if (peer)
        reset_incoming_budget(*peer);
    }
    if (m_client)
      reset_incoming_budget(*m_client);

    return std::exchange(m_game_incoming, {});
  }

  void disconnect_guest(unsigned slot)
  {
    if (slot < max_guests)
      drop_guest(slot);
  }

private:
  void send_game_to_guest(std::size_t slot, const SharedPacket& packet)
  {
    if (m_peers[slot] && m_peers[slot]->established &&
        !queue_game_packet(*m_peers[slot], packet))
      drop_guest(slot);
  }

  void drop_guest(std::size_t slot)
  {
    m_peers[slot].reset();
    m_guests[slot] = Guest{};
    m_pressed[slot] = 0;
    const int origin = static_cast<int>(slot);
    m_game_incoming.erase(std::remove_if(m_game_incoming.begin(), m_game_incoming.end(),
                                         [origin](const GamePacket& packet) { return packet.slot == origin; }),
                          m_game_incoming.end());
  }

  ReadResult receive_game(Peer& peer, int slot, Bytes& data)
  {
    const std::size_t size = data.size() + s_header_size;
    if (peer.game_incoming_messages >= s_game_backlog_messages ||
        size > s_game_backlog_bytes - peer.game_incoming_bytes)
      return ReadResult::OVERFLOW;

    m_game_incoming.push_back(GamePacket{slot, std::move(data)});
    peer.game_incoming_bytes += size;
    ++peer.game_incoming_messages;
    return ReadResult::CONTINUE;
  }

  void init_sockets()
  {
#ifdef _WIN32
    if (!m_socket_system)
      m_socket_system = std::make_unique<SocketSystem>();
#endif
  }

  void accept_peers(Clock::time_point now)
  {
    for (int attempt = 0; attempt < 8; ++attempt)
    {
      Socket peer(accept(m_listener.get(), nullptr, nullptr));
      if (!peer)
        return;
      if (!peer.configure_peer())
        continue;

      const auto slot = std::find(m_peers.begin(), m_peers.end(), nullptr);
      if (slot != m_peers.end())
        *slot = std::make_unique<Peer>(std::move(peer), now);
      else
        reject(peer, Reject::FULL);
    }
  }

  void poll_guest(std::size_t slot, Clock::time_point now)
  {
    auto& peer = *m_peers[slot];
    Guest& guest = m_guests[slot];
    std::uint16_t pressed = 0;
    const ReadResult read_result = read_packets(peer, true, now,
      [this, &peer, &pressed, now, slot](Message message, Bytes& payload)
      {
        switch (message)
        {
          case Message::HELLO:
            if (!known_protocol(payload))
            {
              reject(peer.socket, Reject::VERSION);
              return ReadResult::INVALID;
            }

            peer.established = true;
            peer.control = handshake_packet(Message::WELCOME, static_cast<int>(slot));
            break;

          case Message::INPUT:
          {
            const auto buttons = static_cast<std::uint16_t>((payload[0] << 8) | payload[1]);
            pressed |= static_cast<std::uint16_t>((payload[2] << 8) | payload[3]);
            peer.buttons = buttons;
            peer.last_input = now;
            break;
          }

          case Message::GAME:
            return receive_game(peer, static_cast<int>(slot), payload);

          default:
            break;
        }
        return ReadResult::CONTINUE;
      });

    if (read_result != ReadResult::CONTINUE ||
        (!peer.established && now - peer.accepted >= s_handshake_timeout) ||
        now - peer.last_received >= s_idle_timeout)
    {
      drop_guest(slot);
      return;
    }

    if (peer.established && !guest.connected)
      guest = Guest{true, 0, ++m_next_generation};

    if (now - peer.last_input >= s_input_timeout)
      peer.buttons = 0;
    guest.buttons = peer.buttons;
    // Keep fast taps until the simulation consumes them on its next tick.
    m_pressed[slot] |= pressed;

    if (peer.established && peer.control.empty() && now - peer.last_sent >= s_heartbeat_interval)
      peer.control = make_packet(Message::HEARTBEAT);
    if (write_packets(peer, now) != WriteResult::CONTINUE)
      drop_guest(slot);
  }

  void lose_host(const char* reason)
  {
    m_client.reset();
    m_game_incoming.clear();
    m_player_slot = -1;
    m_error = reason;
  }

  void poll_client(Clock::time_point now)
  {
    auto& peer = *m_client;
    if (!peer.established && now - peer.accepted >= s_handshake_timeout)
    {
      lose_host("The LAN host did not respond.");
      return;
    }

    if (peer.connecting)
    {
      const int ready = peer.socket.connect_ready();
      if (ready == 0 || (ready < 0 && would_block()))
        return;
      if (ready < 0 || !peer.socket.connect_succeeded())
      {
        lose_host("Can't connect to the LAN host.");
        return;
      }
      peer.connecting = false;
    }

    const char* rejection = nullptr;
    const ReadResult read_result = read_packets(peer, false, now,
      [this, &peer, &rejection](Message message, Bytes& payload)
      {
        switch (message)
        {
          case Message::WELCOME:
            if (!known_protocol(payload) || payload.back() >= max_guests)
              return ReadResult::INVALID;
            peer.established = true;
            m_player_slot = payload.back();
            break;

          case Message::REJECT:
            rejection = payload.front() == static_cast<std::uint8_t>(Reject::FULL) ?
              "The LAN game is full." : "The LAN host uses a different protocol version.";
            return ReadResult::INVALID;

          case Message::GAME:
            return receive_game(peer, -1, payload);

          default:
            break;
        }
        return ReadResult::CONTINUE;
      });

    if (read_result == ReadResult::INVALID)
    {
      lose_host(rejection ? rejection : "The LAN host sent an incompatible message.");
      return;
    }

    if (read_result == ReadResult::OVERFLOW)
    {
      lose_host("The LAN game receive queue is full.");
      return;
    }

    if (read_result == ReadResult::CLOSED || now - peer.last_received >= s_idle_timeout)
    {
      lose_host("Connection to the LAN host ended.");
      return;
    }

    if (peer.established && peer.control.empty() &&
        (m_last_input_sent == Clock::time_point{} || now - m_last_input_sent >= s_input_interval))
    {
      peer.control = make_packet(Message::INPUT, {static_cast<std::uint8_t>(m_input >> 8),
                                                  static_cast<std::uint8_t>(m_input),
                                                  static_cast<std::uint8_t>(m_pending_presses >> 8),
                                                  static_cast<std::uint8_t>(m_pending_presses)});
      m_pending_presses = 0;
      m_last_input_sent = now;
    }

    if (write_packets(peer, now) != WriteResult::CONTINUE)
      lose_host("Connection to the LAN host ended.");
  }

private:
#ifdef _WIN32
  std::unique_ptr<SocketSystem> m_socket_system{};
#endif
  Socket m_listener;
  Discovery m_discovery;
  std::array<std::unique_ptr<Peer>, max_guests> m_peers;
  std::unique_ptr<Peer> m_client;
  std::array<Guest, max_guests> m_guests;
  std::array<std::uint16_t, max_guests> m_pressed;
  std::vector<GamePacket> m_game_incoming;
  std::string m_error;
  std::uint32_t m_next_generation;
  int m_player_slot;
  std::uint16_t m_input;
  std::uint16_t m_pending_presses;
  Clock::time_point m_last_input_sent;
};

#else

class Transport::Impl final
{
public:
  void host(std::uint16_t) { throw std::runtime_error("LAN play is unavailable in this build."); }
  void join(const std::string&, std::uint16_t) { host(0); }
  void stop() {}
  void poll() {}
  inline bool hosting() const { return false; }
  inline std::uint16_t host_port() const { return 0; }
  inline bool connected() const { return false; }
  inline bool joining() const { return false; }
  inline int player_slot() const { return -1; }
  inline const std::string& error() const { return m_error; }
  inline const std::array<Guest, max_guests>& guests() const { return m_guests; }
  inline const std::vector<std::string>& discovered_hosts() const { return m_addresses; }
  std::uint16_t consume_pressed(unsigned) { return 0; }
  void start_discovery(std::uint16_t) { host(0); }
  void stop_discovery() {}
  void send_input(std::uint16_t) {}
  void send_game(std::vector<std::uint8_t>) {}
  void send_game_to(unsigned, std::vector<std::uint8_t>) {}
  std::vector<GamePacket> take_game_packets() { return {}; }
  void disconnect_guest(unsigned) {}

private:
  std::string m_error{};
  std::array<Guest, max_guests> m_guests{};
  std::vector<std::string> m_addresses{};
};

#endif

Transport::Transport() : m_impl(std::make_unique<Impl>()) {}
Transport::~Transport() = default;

void Transport::host(std::uint16_t port) { m_impl->host(port); }
void Transport::join(const std::string& ipv4, std::uint16_t port) { m_impl->join(ipv4, port); }
void Transport::stop() { m_impl->stop(); }
void Transport::poll() { m_impl->poll(); }
bool Transport::hosting() const { return m_impl->hosting(); }
std::uint16_t Transport::host_port() const { return m_impl->host_port(); }
bool Transport::connected() const { return m_impl->connected(); }
bool Transport::joining() const { return m_impl->joining(); }
int Transport::player_slot() const { return m_impl->player_slot(); }
const std::string& Transport::error() const { return m_impl->error(); }
const std::array<Guest, max_guests>& Transport::guests() const { return m_impl->guests(); }
std::uint16_t Transport::consume_pressed(unsigned slot) { return m_impl->consume_pressed(slot); }
void Transport::start_discovery(std::uint16_t port) { m_impl->start_discovery(port); }
void Transport::stop_discovery() { m_impl->stop_discovery(); }
const std::vector<std::string>& Transport::discovered_hosts() const { return m_impl->discovered_hosts(); }
void Transport::send_input(std::uint16_t buttons) { m_impl->send_input(buttons); }
void Transport::send_game(std::vector<std::uint8_t> data) { m_impl->send_game(std::move(data)); }
void Transport::send_game_to(unsigned slot, std::vector<std::uint8_t> data) { m_impl->send_game_to(slot, std::move(data)); }
std::vector<GamePacket> Transport::take_game_packets() { return m_impl->take_game_packets(); }
void Transport::disconnect_guest(unsigned slot) { m_impl->disconnect_guest(slot); }

} // namespace lan
