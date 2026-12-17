#include "platform/desktop.h"

#include "platform/process.h"

#include <sstream>

namespace tcg::platform {

void notify(const std::string& title, const std::string& body) {
  run({"notify-send", "-a", "tcg", title, body}, std::chrono::seconds(3));
}

std::optional<std::string> keyringLookup(const std::string& app, const std::string& field) {
  auto r = run({"secret-tool", "lookup", "app", app, "campo", field}, std::chrono::seconds(5));
  if (r.exitCode != 0 || r.output.empty()) return std::nullopt;
  while (!r.output.empty() && (r.output.back() == '\n' || r.output.back() == '\r')) r.output.pop_back();
  return r.output;
}

bool clickWindow(const std::string& windowClass, int x, int y) {
  auto r = run({"xdotool", "search", "--onlyvisible", "--class", windowClass}, std::chrono::seconds(3));
  std::istringstream ss(r.output);
  std::string wid;
  if (!(ss >> wid)) return false;
  auto c = run({"xdotool", "mousemove", "--window", wid, std::to_string(x), std::to_string(y), "sleep", "0.3", "click", "1"},
               std::chrono::seconds(5));
  return c.exitCode == 0;
}

}  // namespace tcg::platform
