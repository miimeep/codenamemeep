// The scoring of fuzzysort (https://github.com/farzher/fuzzysort, MIT License,
// Copyright (c) 2018 Stephen Kamenar), as the rice's Fuzzy.go uses it: one key
// per target, no threshold. Bytes stand for UTF-16 units; accents are not
// stripped.
#pragma once

#include <optional>
#include <string>
#include <vector>

namespace codenamemeep {

// Higher is better; nothing when `target` does not match.
std::optional<double> fuzzyScore(const std::string& search, const std::string& target);
// Fuzzy.go(search, targets, {all: true}) for a non-empty search: the indexes
// of the matching targets, best first.
std::vector<int> fuzzyGo(const std::string& search, const std::vector<std::string>& targets);
// Fuzzy.go(search, targets)[0]: the index of the best target, or -1.
int fuzzyBest(const std::string& search, const std::vector<std::string>& targets);

}  // namespace codenamemeep
