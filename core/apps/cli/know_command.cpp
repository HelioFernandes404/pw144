// tcg know: the knowledge tree (docs/knowledge.md), offline. Text for people, --json for programs.
#include "apps/cli/cli.h"
#include "config/knowledge.h"

#include <ctime>
#include <filesystem>
#include <iostream>
#include <set>
#include <sstream>

using nlohmann::json;

namespace tcg::cli {

namespace {

using config::KnowledgeEntry;

std::vector<std::string> split(const std::string& s, char by) {
  std::vector<std::string> out;
  std::stringstream in(s);
  for (std::string part; std::getline(in, part, by);)
    if (!part.empty()) out.push_back(part);
  return out;
}

double number(const std::string& s) {
  std::size_t used = 0;
  double v = 0;
  try {
    v = std::stod(s, &used);
  } catch (const std::exception&) {
    used = 0;
  }
  if (used == 0 || used != s.size()) throw std::runtime_error("not a number: " + s);
  return v;
}

std::vector<std::int64_t> numbers(const std::string& s) {
  std::vector<std::int64_t> out;
  for (const auto& part : split(s, ',')) out.push_back(static_cast<std::int64_t>(number(part)));
  return out;
}

std::string today() {
  auto now = std::time(nullptr);
  std::tm local{};
  localtime_r(&now, &local);
  char buf[16];
  std::strftime(buf, sizeof buf, "%Y-%m-%d", &local);
  return buf;
}

json toJson(const KnowledgeEntry& e) {
  json j{{"id", e.id}, {"text", e.text}, {"source", e.source}, {"date", e.date}};
  if (!e.names.empty()) j["names"] = e.names;
  if (!e.tids.empty()) j["tids"] = e.tids;
  if (!e.quests.empty()) j["quests"] = e.quests;
  if (!e.classes.empty()) j["classes"] = e.classes;
  if (!e.at.empty()) j["at"] = e.at;
  if (!e.ref.empty()) j["ref"] = e.ref;
  return j;
}

json listOf(const std::vector<KnowledgeEntry>& entries) {
  auto out = json::array();
  for (const auto& e : entries) out.push_back(toJson(e));
  return out;
}

const char* sourceName(const std::string& s) {
  if (s == "user") return "você disse";
  if (s == "live") return "visto no jogo";
  return s == "game-data" ? "dados do jogo" : "dedução";
}

void show(const KnowledgeEntry& e) {
  std::cout << e.id << "  [" << sourceName(e.source) << ", " << e.date << "]\n  " << e.text << "\n";
  std::string keys;
  auto add = [&](const char* label, const std::vector<std::int64_t>& ids) {
    for (std::size_t i = 0; i < ids.size(); ++i)
      keys += (i ? ", " : std::string(keys.empty() ? "" : " | ") + label + " ") + std::to_string(ids[i]);
  };
  add("ids", e.tids);
  add("missões", e.quests);
  for (std::size_t i = 0; i < e.at.size(); ++i) {
    std::ostringstream p;
    p << e.at[i][0] << "," << e.at[i][1];
    keys += (i ? "; " : std::string(keys.empty() ? "" : " | ") + "em ") + p.str();
  }
  if (!e.ref.empty()) keys += (keys.empty() ? "" : " | ") + std::string("ver ") + e.ref;
  if (!keys.empty()) std::cout << "  (" << keys << ")\n";
}

void showTree(const std::vector<KnowledgeEntry>& all) {
  std::string last;
  for (const auto& e : all) {
    auto cut = e.id.rfind('/');
    if (auto file = e.id.substr(0, cut); file != last) std::cout << (last.empty() ? "" : "\n") << (last = file) << ":";
    std::cout << " " << e.id.substr(cut + 1);
  }
  std::cout << "\n"
            << all.size() << " entries. tcg know WORDS... | tcg know add BRANCH/FILE/ENTRY --text T --source S --names A,B\n";
}

// tcg know add quests/recusadas/x --text T --source live [--names a,b] [--tids 1,2] [--quests 3] [--classes 4]
//   [--at "253,645;261,650"] [--date YYYY-MM-DD] [--ref re/notes/x.md]
int add(const Args& a, const std::filesystem::path& root) {
  static const std::set<std::string> known{"text", "source", "names", "tids", "quests", "classes",
                                           "at",   "date",   "ref",   "root", "json"};
  for (const auto& [k, v] : a.flags)
    if (!known.contains(k)) return print({{"error", "unknown option --" + k}});
  if (a.positional.size() != 3)
    return print({{"error", "usage: tcg know add BRANCH/FILE/ENTRY --text T --source S --names A,B"}});
  KnowledgeEntry e;
  e.id = a.positional[2];
  e.names = split(a.flag("names"), ',');
  e.tids = numbers(a.flag("tids"));
  e.quests = numbers(a.flag("quests"));
  e.classes = numbers(a.flag("classes"));
  for (const auto& p : split(a.flag("at"), ';')) {
    auto xz = split(p, ',');
    if (xz.size() != 2) return print({{"error", "--at takes \"x,z\" or \"x,z;x,z\""}});
    e.at.push_back({number(xz[0]), number(xz[1])});
  }
  e.text = a.flag("text");
  e.source = a.flag("source");
  e.date = a.flag("date", today());
  e.ref = a.flag("ref");
  auto file = config::addKnowledge(root, e);
  return print({{"added", e.id}, {"file", file.string()}});
}

}  // namespace

int knowCommand(const Args& a) {
  std::filesystem::path root = a.flag("root", std::filesystem::current_path().string());
  bool asJson = a.flags.contains("json");
  std::vector<std::string> words(a.positional.begin() + 1, a.positional.end());
  if (!words.empty() && words[0] == "add") return add(a, root);
  auto all = config::loadKnowledge(root);
  if (words.empty()) {
    if (asJson) return print({{"entries", listOf(all)}});
    showTree(all);
    return 0;
  }
  auto hits = config::searchKnowledge(all, words);
  if (asJson) {
    json out{{"entries", listOf(hits.found)}};
    if (hits.found.empty()) out["partial"] = listOf(hits.partial);
    std::cout << out.dump(2) << "\n";
    return hits.found.empty() ? 1 : 0;
  }
  for (const auto& e : hits.found) show(e);
  if (!hits.found.empty()) return 0;
  std::cout << "not found:";
  for (const auto& w : words) std::cout << " " << w;
  std::cout << "\n";
  if (!hits.partial.empty()) std::cout << "matching some of the words:\n";
  for (const auto& e : hits.partial) show(e);
  return 1;
}

}  // namespace tcg::cli
