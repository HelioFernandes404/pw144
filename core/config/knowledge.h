#pragma once
// The knowledge tree: what people and agents learned about the game that its own data does not say.
// knowledge/<branch>/<file>.toml, one table per entry; format: docs/knowledge.md. No Daemon needed.
#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace tcg::config {

struct KnowledgeEntry {
  std::string id;                  // <branch>/<file>/<entry>
  std::vector<std::string> names;  // what one would call it, in Portuguese or as the game writes it
  std::vector<std::int64_t> tids, quests, classes;
  std::vector<std::array<double, 2>> at;  // map coordinates, as the game shows them
  std::string text;
  std::string source;  // user | live | game-data | inferred
  std::string date;    // YYYY-MM-DD: when it was said, seen or read
  std::string ref;     // file of the repository, "#section" optional
};

struct KnowledgeHits {
  std::vector<KnowledgeEntry> found;    // every word matches, best first
  std::vector<KnowledgeEntry> partial;  // filled only when nothing was found
};

const std::vector<std::string>& knowledgeBranches();

// Entries of one file, whose id starts with prefix ("classes/wb"). Throws on anything the format does not know.
std::vector<KnowledgeEntry> parseKnowledge(const std::string& toml, const std::string& prefix);
// The whole tree, in id order. Throws with the file's name.
std::vector<KnowledgeEntry> loadKnowledge(const std::filesystem::path& root);
KnowledgeHits searchKnowledge(const std::vector<KnowledgeEntry>& all, const std::vector<std::string>& words);
// Validates, refuses an id that exists, and appends to the entry's file. Returns the file.
std::filesystem::path addKnowledge(const std::filesystem::path& root, const KnowledgeEntry& e);

}  // namespace tcg::config
