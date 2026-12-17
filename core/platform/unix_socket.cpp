#include "platform/unix_socket.h"

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace tcg::platform {

namespace {
sockaddr_un address(const std::filesystem::path& path) {
  sockaddr_un a{};
  a.sun_family = AF_UNIX;
  auto s = path.string();
  if (s.size() >= sizeof a.sun_path) throw std::runtime_error("socket path too long: " + s);
  std::memcpy(a.sun_path, s.c_str(), s.size() + 1);
  return a;
}

bool writeAll(int fd, const std::string& data) {
  std::size_t done = 0;
  while (done < data.size()) {
    ssize_t n = ::send(fd, data.data() + done, data.size() - done, MSG_NOSIGNAL);
    if (n < 0 && errno == EINTR) continue;
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      pollfd p{fd, POLLOUT, 0};
      if (::poll(&p, 1, 1000) <= 0) return false;
      continue;
    }
    if (n <= 0) return false;
    done += static_cast<std::size_t>(n);
  }
  return true;
}
}  // namespace

UnixServer::UnixServer(std::filesystem::path path) : path_(std::move(path)) {
  std::filesystem::create_directories(path_.parent_path());
  ::unlink(path_.c_str());
  listenFd_ = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (listenFd_ < 0) throw std::runtime_error("socket: " + std::string(std::strerror(errno)));
  auto a = address(path_);
  if (::bind(listenFd_, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || ::listen(listenFd_, 8) != 0)
    throw std::runtime_error("bind " + path_.string() + ": " + std::strerror(errno));
  ::chmod(path_.c_str(), 0600);
}

UnixServer::~UnixServer() {
  for (auto& [fd, buf] : buffers_) ::close(fd);
  if (listenFd_ >= 0) ::close(listenFd_);
  ::unlink(path_.c_str());
}

std::vector<IncomingLine> UnixServer::poll(int timeoutMs) {
  std::vector<pollfd> fds{{listenFd_, POLLIN, 0}};
  for (auto& [fd, buf] : buffers_) fds.push_back({fd, POLLIN, 0});
  std::vector<IncomingLine> out;
  if (::poll(fds.data(), fds.size(), timeoutMs) <= 0) return out;
  if (fds[0].revents & POLLIN) {
    while (true) {
      int c = ::accept4(listenFd_, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
      if (c < 0) break;
      buffers_[c] = {};
    }
  }
  for (std::size_t i = 1; i < fds.size(); ++i) {
    if (!fds[i].revents) continue;
    int fd = fds[i].fd;
    char buf[8192];
    bool dead = false;
    while (true) {
      ssize_t n = ::recv(fd, buf, sizeof buf, 0);
      if (n > 0) {
        buffers_[fd].append(buf, static_cast<std::size_t>(n));
        continue;
      }
      if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) dead = true;
      break;
    }
    auto& b = buffers_[fd];
    std::size_t pos;
    while ((pos = b.find('\n')) != std::string::npos) {
      out.push_back({fd, b.substr(0, pos)});
      b.erase(0, pos + 1);
    }
    if (b.size() > (1u << 20)) dead = true;  // runaway client
    if (dead) close(fd);
  }
  return out;
}

bool UnixServer::send(int client, const std::string& line) {
  if (!buffers_.count(client)) return false;
  if (!writeAll(client, line + "\n")) {
    close(client);
    return false;
  }
  return true;
}

void UnixServer::close(int client) {
  if (buffers_.erase(client)) {
    ::close(client);
    closed_.push_back(client);
  }
}

std::vector<int> UnixServer::clients() const {
  std::vector<int> c;
  for (auto& [fd, b] : buffers_) c.push_back(fd);
  return c;
}

std::vector<int> UnixServer::takeClosed() { return std::exchange(closed_, {}); }

UnixClient::UnixClient(const std::filesystem::path& path) {
  fd_ = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  auto a = address(path);
  if (fd_ < 0 || ::connect(fd_, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0)
    throw std::runtime_error("connect " + path.string() + ": " + std::strerror(errno));
}

UnixClient::~UnixClient() {
  if (fd_ >= 0) ::close(fd_);
}

bool UnixClient::send(const std::string& line) { return writeAll(fd_, line + "\n"); }

std::string UnixClient::readLine(int timeoutMs) {
  while (true) {
    auto pos = buffer_.find('\n');
    if (pos != std::string::npos) {
      auto line = buffer_.substr(0, pos);
      buffer_.erase(0, pos + 1);
      return line;
    }
    pollfd p{fd_, POLLIN, 0};
    if (::poll(&p, 1, timeoutMs) <= 0) return {};
    char buf[8192];
    ssize_t n = ::recv(fd_, buf, sizeof buf, 0);
    if (n <= 0) return {};
    buffer_.append(buf, static_cast<std::size_t>(n));
  }
}

}  // namespace tcg::platform
