#include "config/knowledge.h"

#include "platform/files.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>
#include <toml++/toml.hpp>

namespace tcg::config {

namespace fs = std::filesystem;

namespace {

constexpr std::size_t kMaxText = 700;    // longer: split it, or put the story in re/notes and link it
constexpr double kMapMax = 1200;         // the world map ends before this
constexpr std::int64_t kMaxPartial = 5;  // near misses worth showing

// The branches and what people call them.
const std::map<std::string, std::vector<std::string>>& branches() {
  static const std::map<std::string, std::vector<std::string>> table{
      {"classes", {"classe"}},          {"quests", {"missao", "missoes"}}, {"items", {"itens"}},
      {"places", {"lugar", "lugares"}}, {"market", {"mercado", "preco"}},  {"rules", {"regra"}},
      {"general", {"geral"}},
  };
  return table;
}

[[noreturn]] void bad(const std::string& where, const std::string& what) { throw std::runtime_error(where + ": " + what); }

bool isWord(const std::string& s) {
  return !s.empty() && s.front() != '-' && s.back() != '-' &&
         std::all_of(s.begin(), s.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; });
}

void checkId(const std::string& id) {
  auto a = id.find('/'), b = id.rfind('/');
  if (a == std::string::npos || a == b || id.find('/', a + 1) != b) bad(id, "an id is <branch>/<file>/<entry>");
  if (!branches().contains(id.substr(0, a))) bad(id, "unknown branch '" + id.substr(0, a) + "'");
  if (!isWord(id.substr(a + 1, b - a - 1)) || !isWord(id.substr(b + 1))) bad(id, "use a-z, 0-9 and '-' in names");
}

void check(const KnowledgeEntry& e) {
  static const std::set<std::string> sources{"user", "live", "game-data", "inferred"};
  checkId(e.id);
  if (e.names.empty() && e.tids.empty() && e.quests.empty() && e.classes.empty() && e.at.empty())
    bad(e.id, "needs a key: names, tids, quests, classes or at");
  if (std::any_of(e.names.begin(), e.names.end(), [](const auto& n) { return n.empty(); })) bad(e.id, "empty name");
  for (auto* list : {&e.tids, &e.quests})
    if (std::any_of(list->begin(), list->end(), [](auto v) { return v <= 0; })) bad(e.id, "ids are positive");
  if (std::any_of(e.classes.begin(), e.classes.end(), [](auto v) { return v < 0 || v > 9; })) bad(e.id, "classes are 0..9");
  for (const auto& p : e.at)
    if (p[0] < 0 || p[1] < 0 || p[0] > kMapMax || p[1] > kMapMax) bad(e.id, "at takes map coordinates, as the game shows them");
  if (e.text.empty()) bad(e.id, "text is required");
  if (e.text.size() > kMaxText) bad(e.id, "text over " + std::to_string(kMaxText) + " bytes: split it or link a note");
  if (!sources.contains(e.source)) bad(e.id, "source must be user, live, game-data or inferred");
  if (e.date.empty()) bad(e.id, "date is required, e.g. 2026-12-23");
}

std::string readString(const toml::table& t, const std::string& where, const char* key) {
  auto* n = t.get(key);
  if (!n) return {};
  auto v = n->value_exact<std::string>();
  if (!v) bad(where, std::string(key) + " must be a string");
  return *v;
}

template <class T>
std::vector<T> readList(const toml::table& t, const std::string& where, const char* key) {
  std::vector<T> out;
  auto* n = t.get(key);
  if (!n) return out;
  if (!n->as_array()) bad(where, std::string(key) + " must be a list");
  for (const auto& item : *n->as_array()) {
    auto v = item.value_exact<T>();
    if (!v) bad(where, std::string(key) + " has a value of the wrong type");
    out.push_back(*v);
  }
  return out;
}

std::vector<std::array<double, 2>> readPoints(const toml::table& t, const std::string& where) {
  std::vector<std::array<double, 2>> out;
  auto* n = t.get("at");
  if (!n) return out;
  if (!n->as_array()) bad(where, "at must be a list of [x, z]");
  for (const auto& item : *n->as_array()) {
    auto* p = item.as_array();
    auto x = p && p->size() == 2 ? (*p)[0].value<double>() : std::nullopt;
    auto z = p && p->size() == 2 ? (*p)[1].value<double>() : std::nullopt;
    if (!x || !z) bad(where, "at must be a list of [x, z]");
    out.push_back({*x, *z});
  }
  return out;
}

std::string readDate(const toml::table& t, const std::string& where) {
  auto* n = t.get("date");
  if (!n) return {};
  auto d = n->value_exact<toml::date>();
  if (!d) bad(where, "date must be a TOML date without quotes, e.g. 2026-12-23");
  char buf[24];
  std::snprintf(buf, sizeof buf, "%04d-%02d-%02d", int{d->year}, int{d->month}, int{d->day});
  return buf;
}

KnowledgeEntry readEntry(const toml::table& t, const std::string& id) {
  static const std::set<std::string_view> known{"names", "tids", "quests", "classes", "at", "text", "source", "date", "ref"};
  for (const auto& [k, v] : t)
    if (!known.contains(k.str())) bad(id, "unknown key '" + std::string(k.str()) + "'");
  KnowledgeEntry e;
  e.id = id;
  e.names = readList<std::string>(t, id, "names");
  e.tids = readList<std::int64_t>(t, id, "tids");
  e.quests = readList<std::int64_t>(t, id, "quests");
  e.classes = readList<std::int64_t>(t, id, "classes");
  e.at = readPoints(t, id);
  e.text = readString(t, id, "text");
  e.source = readString(t, id, "source");
  e.date = readDate(t, id);
  e.ref = readString(t, id, "ref");
  check(e);
  return e;
}

// ---- search

// Lower case without accents; whatever is neither a letter nor a digit separates words.
std::vector<std::string> wordsOf(const std::string& s) {
  // U+00C0..U+00FF, as UTF-8 0xC3 0x80..0xBF
  static constexpr std::string_view kPlain = "aaaaaaaceeeeiiiidnooooo ouuuuypsaaaaaaaceeeeiiiidnooooo ouuuuypy";
  std::vector<std::string> out(1);
  for (std::size_t i = 0; i < s.size(); ++i) {
    auto c = static_cast<unsigned char>(s[i]);
    char plain = ' ';
    if (c >= '0' && c <= '9')
      plain = static_cast<char>(c);
    else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))
      plain = static_cast<char>(c | 0x20);
    else if (c == 0xC3 && i + 1 < s.size())
      plain = kPlain[static_cast<unsigned char>(s[++i]) & 0x3F];
    if (plain != ' ')
      out.back() += plain;
    else if (!out.back().empty())
      out.emplace_back();
  }
  if (out.back().empty()) out.pop_back();
  return out;
}

bool isNumber(const std::string& w) {
  return std::all_of(w.begin(), w.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// A number matches whole; a word matches from its start, in the singular too.
bool matches(const std::string& word, const std::string& token) {
  if (isNumber(word)) return token == word;
  return token.starts_with(word) || (word.size() > 3 && word.back() == 's' && token == word.substr(0, word.size() - 1));
}

bool any(const std::string& word, const std::vector<std::string>& tokens) {
  return std::any_of(tokens.begin(), tokens.end(), [&](const auto& t) { return matches(word, t); });
}

struct Tokens {
  std::vector<std::string> keys, ids, text;
};

Tokens tokensOf(const KnowledgeEntry& e) {
  Tokens t{wordsOf(e.id), {}, wordsOf(e.text)};
  for (const auto& name : e.names)
    for (auto& w : wordsOf(name)) t.keys.push_back(std::move(w));
  if (auto b = branches().find(e.id.substr(0, e.id.find('/'))); b != branches().end())
    t.keys.insert(t.keys.end(), b->second.begin(), b->second.end());
  for (auto* list : {&e.tids, &e.quests})
    for (auto v : *list) t.ids.push_back(std::to_string(v));
  return t;
}

int score(const std::string& word, const Tokens& t) {
  if (any(word, t.ids)) return 5;
  if (any(word, t.keys)) return 3;
  return any(word, t.text) ? 1 : 0;
}

// ---- writing

std::string quoted(const std::string& s) {
  std::string out = "\"";
  for (char c : s) {
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) bad("text", "one line, without control characters");
    if (c == '"' || c == '\\') out += '\\';
    out += c;
  }
  return out + '"';
}

template <class T, class F>
std::string listLine(const char* key, const std::vector<T>& values, F&& show) {
  if (values.empty()) return {};
  std::string out = std::string(key) + " = [";
  for (std::size_t i = 0; i < values.size(); ++i) out += (i ? ", " : "") + show(values[i]);
  return out + "]\n";
}

std::string toToml(const KnowledgeEntry& e) {
  auto number = [](std::int64_t v) { return std::to_string(v); };
  auto point = [](const std::array<double, 2>& p) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "[%g, %g]", p[0], p[1]);
    return std::string(buf);
  };
  std::string out = "[" + e.id.substr(e.id.rfind('/') + 1) + "]\n";
  out += listLine("names", e.names, quoted) + listLine("tids", e.tids, number) + listLine("quests", e.quests, number);
  out += listLine("classes", e.classes, number) + listLine("at", e.at, point);
  out += "text = " + quoted(e.text) + "\nsource = " + quoted(e.source) + "\ndate = " + e.date + "\n";
  if (!e.ref.empty()) out += "ref = " + quoted(e.ref) + "\n";
  return out;
}

}  // namespace

const std::vector<std::string>& knowledgeBranches() {
  static const std::vector<std::string> names = [] {
    std::vector<std::string> out;
    for (const auto& [name, aliases] : branches()) out.push_back(name);
    return out;
  }();
  return names;
}

std::vector<KnowledgeEntry> parseKnowledge(const std::string& toml, const std::string& prefix) {
  toml::table doc;
  try {
    doc = toml::parse(toml);
  } catch (const toml::parse_error& e) {
    bad(prefix, "line " + std::to_string(e.source().begin.line) + ": " + std::string(e.description()));
  }
  std::vector<KnowledgeEntry> out;
  for (const auto& [name, node] : doc) {
    auto id = prefix + "/" + std::string(name.str());
    if (!node.is_table()) bad(id, "every entry is a [table]");
    out.push_back(readEntry(*node.as_table(), id));
  }
  return out;
}

std::vector<KnowledgeEntry> loadKnowledge(const fs::path& root) {
  auto base = root / "knowledge";
  if (!fs::is_directory(base)) bad(base.string(), "no knowledge tree here (run from the repository or pass --root)");
  std::vector<KnowledgeEntry> out;
  for (const auto& f : fs::recursive_directory_iterator(base)) {
    if (f.is_directory()) continue;
    auto rel = fs::relative(f.path(), base);
    if (rel.extension() != ".toml") bad(f.path().string(), "only .toml files belong in the tree");
    auto entries = parseKnowledge(platform::readFile(f.path()).value_or(""), rel.replace_extension().generic_string());
    std::move(entries.begin(), entries.end(), std::back_inserter(out));
  }
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
  return out;
}

KnowledgeHits searchKnowledge(const std::vector<KnowledgeEntry>& all, const std::vector<std::string>& words) {
  std::vector<std::string> query;
  static const std::set<std::string> filler{"a",   "o", "as", "os", "de", "da",   "do", "das",
                                            "dos", "e", "em", "no", "na", "para", "com"};
  for (const auto& w : words)
    for (auto& part : wordsOf(w))
      if (!filler.contains(part)) query.push_back(std::move(part));
  KnowledgeHits hits;
  if (query.empty()) return hits;
  std::vector<std::pair<int, const KnowledgeEntry*>> full, some;
  for (const auto& e : all) {
    auto tokens = tokensOf(e);
    int sum = 0;
    std::size_t matched = 0;
    for (const auto& w : query) {
      int s = score(w, tokens);
      sum += s;
      matched += s > 0;
    }
    if (matched == query.size()) full.emplace_back(sum, &e);
    // A near miss needs more than the branch's or a common word: its id, or most of the words.
    else if (matched * 2 >= query.size() && matched > 0)
      some.emplace_back(sum, &e);
  }
  auto best = [](const auto& a, const auto& b) { return a.first > b.first; };
  std::stable_sort(full.begin(), full.end(), best);
  std::stable_sort(some.begin(), some.end(), best);
  for (const auto& [s, e] : full) hits.found.push_back(*e);
  if (hits.found.empty())
    for (const auto& [s, e] : some)
      if (std::ssize(hits.partial) < kMaxPartial) hits.partial.push_back(*e);
  return hits;
}

fs::path addKnowledge(const fs::path& root, const KnowledgeEntry& e) {
  check(e);
  auto prefix = e.id.substr(0, e.id.rfind('/'));
  auto file = root / "knowledge" / (prefix + ".toml");
  auto text = platform::readFile(file).value_or("");
  for (const auto& old : parseKnowledge(text, prefix))
    if (old.id == e.id) bad(e.id, "exists already: edit " + file.string());
  if (!text.empty()) text += text.back() == '\n' ? "\n" : "\n\n";
  text += toToml(e);
  parseKnowledge(text, prefix);  // what is written must read back
  fs::create_directories(file.parent_path());
  platform::atomicWrite(file, text);
  return file;
}

}  // namespace tcg::config
