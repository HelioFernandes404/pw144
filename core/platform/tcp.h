#pragma once
// Loopback TCP server for the Payload: one peer at a time, length-prefixed frames
// (u32 little-endian length of [u8 type][body]), non-blocking.
#include <cstdint>
#include <string>
#include <vector>

namespace tcg::platform {

struct Frame {
  std::uint8_t type = 0;
  std::string body;
};

class TcpFrameServer {
 public:
  explicit TcpFrameServer(std::uint16_t port);  // binds 127.0.0.1 only; throws
  ~TcpFrameServer();
  TcpFrameServer(const TcpFrameServer&) = delete;
  TcpFrameServer& operator=(const TcpFrameServer&) = delete;

  // Accepts (replacing any previous peer) and returns complete frames. Never blocks.
  std::vector<Frame> poll();
  bool send(std::uint8_t type, const std::string& body);
  bool connected() const { return peer_ >= 0; }
  // Increments every time a new peer connects.
  std::uint64_t generation() const { return generation_; }

 private:
  void dropPeer();
  int listen_ = -1;
  int peer_ = -1;
  std::string buffer_;
  std::uint64_t generation_ = 0;
};

std::string encodeFrame(std::uint8_t type, const std::string& body);

}  // namespace tcg::platform
