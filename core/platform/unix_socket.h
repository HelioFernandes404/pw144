#pragma once
// Line-oriented (JSON lines) Unix domain socket server and client, non-blocking, poll-driven.
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace tcg::platform {

struct IncomingLine {
  int client;
  std::string line;
};

class UnixServer {
 public:
  explicit UnixServer(std::filesystem::path path);
  ~UnixServer();
  UnixServer(const UnixServer&) = delete;
  UnixServer& operator=(const UnixServer&) = delete;

  // Accepts clients and reads complete lines; waits at most timeoutMs.
  std::vector<IncomingLine> poll(int timeoutMs);
  bool send(int client, const std::string& line);  // appends '\n'
  void close(int client);
  std::vector<int> clients() const;
  // Clients that disconnected since the last call.
  std::vector<int> takeClosed();

 private:
  std::filesystem::path path_;
  int listenFd_ = -1;
  std::map<int, std::string> buffers_;
  std::vector<int> closed_;
};

class UnixClient {
 public:
  explicit UnixClient(const std::filesystem::path& path);  // throws on failure
  ~UnixClient();
  UnixClient(const UnixClient&) = delete;
  UnixClient& operator=(const UnixClient&) = delete;
  bool send(const std::string& line);
  // Next complete line, or empty when the timeout expires / connection closes.
  std::string readLine(int timeoutMs);

 private:
  int fd_ = -1;
  std::string buffer_;
};

}  // namespace tcg::platform
