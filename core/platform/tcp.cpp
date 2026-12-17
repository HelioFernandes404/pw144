#include "platform/tcp.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
#include <stdexcept>

namespace tcg::platform {

std::string encodeFrame(std::uint8_t type, const std::string& body) {
  auto len = static_cast<std::uint32_t>(body.size() + 1);
  std::string f(reinterpret_cast<const char*>(&len), 4);
  f += static_cast<char>(type);
  f += body;
  return f;
}

TcpFrameServer::TcpFrameServer(std::uint16_t port) {
  listen_ = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  int one = 1;
  ::setsockopt(listen_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (listen_ < 0 || ::bind(listen_, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || ::listen(listen_, 2) != 0)
    throw std::runtime_error("payload port " + std::to_string(port) + ": " + std::strerror(errno));
}

TcpFrameServer::~TcpFrameServer() {
  dropPeer();
  if (listen_ >= 0) ::close(listen_);
}

void TcpFrameServer::dropPeer() {
  if (peer_ >= 0) ::close(peer_);
  peer_ = -1;
  buffer_.clear();
}

std::vector<Frame> TcpFrameServer::poll() {
  std::vector<Frame> out;
  int c = ::accept4(listen_, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
  if (c >= 0) {
    dropPeer();
    peer_ = c;
    ++generation_;
  }
  if (peer_ < 0) return out;
  char buf[8192];
  while (true) {
    ssize_t n = ::recv(peer_, buf, sizeof buf, 0);
    if (n > 0) {
      buffer_.append(buf, static_cast<std::size_t>(n));
      continue;
    }
    if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
      dropPeer();
      return out;
    }
    break;
  }
  while (buffer_.size() >= 5) {
    std::uint32_t len = 0;
    std::memcpy(&len, buffer_.data(), 4);
    if (len == 0 || len > (1u << 20)) {
      dropPeer();
      break;
    }
    if (buffer_.size() < 4 + len) break;
    out.push_back({static_cast<std::uint8_t>(buffer_[4]), buffer_.substr(5, len - 1)});
    buffer_.erase(0, 4 + len);
  }
  return out;
}

bool TcpFrameServer::send(std::uint8_t type, const std::string& body) {
  if (peer_ < 0) return false;
  auto f = encodeFrame(type, body);
  std::size_t done = 0;
  while (done < f.size()) {
    ssize_t n = ::send(peer_, f.data() + done, f.size() - done, MSG_NOSIGNAL);
    if (n <= 0) {
      dropPeer();
      return false;
    }
    done += static_cast<std::size_t>(n);
  }
  return true;
}

}  // namespace tcg::platform
