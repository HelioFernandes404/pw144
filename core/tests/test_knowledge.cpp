#include "config/knowledge.h"
#include "platform/files.h"

#include <unistd.h>
#include <catch_amalgamated.hpp>

using namespace tcg;
using Catch::Matchers::ContainsSubstring;

namespace {
const char* kGood = R"([pontos]
names = ["WB", "Bárbaro"]
classes = [4]
at = [[253, 645.5]]
text = "FOR e AGI no mínimo; o resto em VIT."
source = "user"
date = 2026-12-23
ref = "docs/knowledge.md#x"
)";

std::vector<config::KnowledgeEntry> parse(const std::string& text) { return config::parseKnowledge(text, "classes/wb"); }

std::string with(const std::string& from, const std::string& to) {
  std::string s = kGood;
  return s.replace(s.find(from), from.size(), to);
}

config::KnowledgeEntry entry(const std::string& id, std::vector<std::string> names, const std::string& text) {
  config::KnowledgeEntry e;
  e.id = id;
  e.names = std::move(names);
  e.text = text;
  e.source = "live";
  e.date = "2026-12-23";
  return e;
}
}  // namespace

TEST_CASE("knowledge: an entry reads back whole") {
  auto e = parse(kGood).at(0);
  CHECK(e.id == "classes/wb/pontos");
  CHECK(e.names == std::vector<std::string>{"WB", "Bárbaro"});
  CHECK(e.classes == std::vector<std::int64_t>{4});
  CHECK(e.at.at(0)[1] == 645.5);
  CHECK(e.date == "2026-12-23");
  CHECK(e.ref == "docs/knowledge.md#x");
}

TEST_CASE("knowledge: the format is strict") {
  CHECK_THROWS_WITH(parse(with("ref =", "reff =")), ContainsSubstring("unknown key 'reff'"));
  CHECK_THROWS_WITH(parse(with("\"user\"", "\"rumour\"")), ContainsSubstring("source"));
  CHECK_THROWS_WITH(parse(with("2026-12-23", "\"2026-12-23\"")), ContainsSubstring("date"));
  CHECK_THROWS_WITH(parse(with("2026-12-23", "2026-13-23")), ContainsSubstring("line 7"));
  CHECK_THROWS_WITH(parse(with("date = 2026-12-23\n", "")), ContainsSubstring("date is required"));
  CHECK_THROWS_WITH(parse(with("[4]", "[\"wb\"]")), ContainsSubstring("wrong type"));
  CHECK_THROWS_WITH(parse(with("[4]", "[12]")), ContainsSubstring("0..9"));
  CHECK_THROWS_WITH(parse(with("[253, 645.5]", "[-1441, 1399]")), ContainsSubstring("map coordinates"));
  CHECK_THROWS_WITH(parse(with("[pontos]", "[Pontos_1]")), ContainsSubstring("a-z"));
  CHECK_THROWS_WITH(parse("[x]\ntext = \"a\"\nsource = \"user\"\ndate = 2026-12-23\n"), ContainsSubstring("needs a key"));
  CHECK_THROWS_WITH(parse("loose = 1\n"), ContainsSubstring("[table]"));
  CHECK_THROWS_WITH(config::parseKnowledge(kGood, "gossip/wb"), ContainsSubstring("unknown branch"));
}

TEST_CASE("knowledge: search ignores case and accents, and wants every word") {
  std::vector<config::KnowledgeEntry> all{entry("classes/wb/pontos", {"WB", "distribuição"}, "O resto em VIT."),
                                          entry("quests/cultivo/tres", {"Princípio Lúcido"}, "Dá o cultivo 3."),
                                          entry("items/viagem/pedra", {"Pedra de Teleporte"}, "Serve ao WB na missão 922.")};
  all[1].quests = {922};
  auto ids = [&](std::vector<std::string> words) {
    std::vector<std::string> out;
    for (const auto& e : config::searchKnowledge(all, words).found) out.push_back(e.id);
    return out;
  };
  using Ids = std::vector<std::string>;
  CHECK(ids({"DISTRIBUICAO", "wb"}) == Ids{"classes/wb/pontos"});
  CHECK(ids({"princípio lucido"}) == Ids{"quests/cultivo/tres"});
  CHECK(ids({"922"}) == Ids{"quests/cultivo/tres", "items/viagem/pedra"});  // the id first, then the mention
  CHECK(ids({"missão", "922"}) == Ids{"quests/cultivo/tres", "items/viagem/pedra"});
  CHECK(ids({"92"}).empty());                                         // numbers match whole
  CHECK(ids({"pedras", "de", "tele"}) == Ids{"items/viagem/pedra"});  // plural, filler, start of a word
  CHECK(ids({"de"}).empty());
  auto miss = config::searchKnowledge(all, {"pedra", "dragao"});
  CHECK(miss.found.empty());
  CHECK(miss.partial.at(0).id == "items/viagem/pedra");
}

TEST_CASE("knowledge: add writes what reads back, and never over an entry") {
  auto root = std::filesystem::temp_directory_path() / ("tcg-know-" + std::to_string(::getpid()));
  auto e = entry("market/lojas/teste", {"a \"b\" \\ c"}, "Texto com \"aspas\".");
  e.at = {{253, 645.5}};
  e.tids = {33916};
  auto file = config::addKnowledge(root, e);
  CHECK(config::loadKnowledge(root).at(0).names == e.names);
  CHECK_THROWS_WITH(config::addKnowledge(root, e), ContainsSubstring("exists already"));
  e.id = "market/lojas/outro";
  e.text = "duas\nlinhas";
  auto before = platform::readFile(file);
  CHECK_THROWS(config::addKnowledge(root, e));
  CHECK(platform::readFile(file) == before);
  e.text = "Uma linha.";
  config::addKnowledge(root, e);
  auto all = config::loadKnowledge(root);
  REQUIRE(all.size() == 2);
  CHECK(all[1].text == "Texto com \"aspas\".");
  CHECK(all[1].at == e.at);
  std::filesystem::remove_all(root);
}

TEST_CASE("knowledge: the repository's own tree is valid and its links exist") {
  std::filesystem::path root = TCG_SOURCE_DIR;
  auto all = config::loadKnowledge(root);
  for (const auto& branch : config::knowledgeBranches()) {
    INFO(branch);
    CHECK(std::any_of(all.begin(), all.end(), [&](const auto& e) { return e.id.starts_with(branch + "/"); }));
  }
  for (const auto& e : all) {
    INFO(e.id << " -> " << e.ref);
    if (!e.ref.empty()) CHECK(std::filesystem::exists(root / e.ref.substr(0, e.ref.find('#'))));
  }
}
