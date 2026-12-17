#pragma once
// Native Client calls (re/notes/native-calls.md). Call ONLY on the Client's UI thread.
#include <string>

namespace tcg::payload {

// Checks code bytes and globals of build 2457 before any call is allowed.
bool verifyBuild(std::string& why);

bool moveTo(float x, float z, float y, std::string& error);
bool gather(int mineId, std::string& error);
bool stopMove(std::string& error);
bool setItemText(const char* dialog, const char* item, const char* utf8Text, std::string& error);
bool dialogCommand(const char* dialog, const char* command, std::string& error);
bool dialogVisible(const char* dialog);
// C2S 1120: ask the server for the map Mine list of a world rect (re/notes/map-materials.md).
// Revive in town (C2S command 4); only while the host is dead.
bool reviveInTown(std::string& error);
bool requestMapMines(int xMin, int zMin, int xMax, int zMax, std::string& error);

}  // namespace tcg::payload
