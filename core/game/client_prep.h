#pragma once
// Builds/refreshes an Account's Client copy from the untouched original install:
// copy (reflink), patch the executable (Pickup arity + navigator MoveTo), register the Lua
// Bridge window in interfaces.pck, enable scripts in configs.pck, install the Bridge script.
// The original install is only ever read.
#include <filesystem>
#include <string>
#include <vector>

namespace tcg::game {

struct PrepareOptions {
  std::filesystem::path original;   // "The Classic PW 1.4.4"
  std::filesystem::path copy;       // per-Account copy
  std::filesystem::path bridgeLua;  // bridge/autogather.lua
  std::filesystem::path bridgeXml;  // bridge/interfaces/autogather.xml
  // Set: install this Payload (VERSION.dll) and leave the Lua Bridge out. Empty: Lua Bridge.
  std::filesystem::path payloadDll;
  // Swap trees.pck and grasses.pck in the copy: most trees lose their collision (the old
  // community trick). NPCs lose theirs too, so it is off. Off: the copy keeps the original archives.
  bool swapTreesGrasses = false;
};

struct PrepareReport {
  bool copied = false;
  std::vector<std::string> steps;
};

std::string sha256Hex(const std::vector<std::byte>& data);
// Applies both executable patches; throws when the image does not match build 2457.
std::vector<std::byte> patchExecutable(const std::vector<std::byte>& original);
PrepareReport prepareClient(const PrepareOptions& options);

}  // namespace tcg::game
