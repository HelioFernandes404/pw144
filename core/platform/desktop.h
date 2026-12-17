#pragma once
#include <optional>
#include <string>

namespace tcg::platform {

// Desktop notification for the user (notify-send). Never used as a signal by the system.
void notify(const std::string& title, const std::string& body);
// Secret from the keyring: secret-tool lookup app <app> campo <field>.
std::optional<std::string> keyringLookup(const std::string& app, const std::string& field);
// One left click inside the first visible X11 window of `windowClass` (window-relative).
// Only used for the login server list ("Escolher"), see re/notes/session-markers.md.
bool clickWindow(const std::string& windowClass, int x, int y);

}  // namespace tcg::platform
