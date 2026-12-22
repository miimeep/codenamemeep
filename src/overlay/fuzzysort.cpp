#include "overlay/fuzzysort.h"

#include <algorithm>
#include <cctype>

namespace codenamemeep {

namespace {

constexpr const char* kSpaces = " \t\r\n";

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

struct Target {
    std::string lower;
    std::vector<size_t> next;  // _nextBeginningIndexes
};

struct Match {
    double score = 0;
    std::vector<size_t> indexes;
};

// prepareNextBeginningIndexes
std::vector<size_t> nextBeginnings(const std::string& target) {
    std::vector<size_t> beginnings;
    bool wasUpper = false;
    bool wasAlnum = false;
    for (size_t i = 0; i < target.size(); ++i) {
        const char c = target[i];
        const bool upper = c >= 'A' && c <= 'Z';
        const bool alnum = upper || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if ((upper && !wasUpper) || !wasAlnum || !alnum) beginnings.push_back(i);
        wasUpper = upper;
        wasAlnum = alnum;
    }
    std::vector<size_t> next(target.size(), target.size());
    size_t b = 0;
    for (size_t i = 0; i < target.size(); ++i) {
        while (b < beginnings.size() && beginnings[b] <= i) ++b;
        if (b < beginnings.size()) next[i] = beginnings[b];
    }
    return next;
}

// algorithm(); `search` is lower case and not empty.
std::optional<Match> match(const std::string& search, const Target& target) {
    const std::string& text = target.lower;
    const std::vector<size_t>& next = target.next;
    const size_t n = search.size();

    // Every character in sequence, or no match at all.
    std::vector<size_t> simple;
    for (size_t t = 0; simple.size() < n; ++t) {
        if (t >= text.size()) return std::nullopt;
        if (search[simple.size()] == text[t]) simple.push_back(t);
    }

    // Stricter: consecutive characters or beginnings only.
    std::vector<size_t> strict;
    bool isStrict = false;
    size_t t = simple[0] == 0 ? 0 : next[simple[0] - 1];
    int backtracks = 0;
    while (t != text.size() || !strict.empty()) {
        if (t >= text.size()) {
            if (strict.empty() || ++backtracks > 200) break;
            t = next[strict.back()];
            strict.pop_back();
        } else if (search[strict.size()] == text[t]) {
            strict.push_back(t);
            if (strict.size() == n) {
                isStrict = true;
                break;
            }
            ++t;
        } else {
            t = next[t];
        }
        if (t >= text.size() && strict.empty()) break;
    }

    size_t at = n <= 1 ? std::string::npos : text.find(search, simple[0]);
    const bool substring = at != std::string::npos;
    bool beginning = substring && (at == 0 || next[at - 1] == at);
    if (substring && !beginning) {
        for (size_t i = 0; i < text.size(); i = next[i]) {
            if (i <= at || text.compare(i, n, search) != 0) continue;
            at = i;
            beginning = true;
            break;
        }
    }
    if (isStrict ? beginning : substring) {
        for (size_t i = 0; i < n; ++i) simple[i] = at + i;
    }
    Match m;
    m.indexes = isStrict && !beginning ? strict : simple;

    double score = 0;
    int groups = 0;
    for (size_t i = 1; i < n; ++i) {
        if (m.indexes[i] - m.indexes[i - 1] == 1) continue;
        score -= static_cast<double>(m.indexes[i]);
        ++groups;
    }
    const double first = static_cast<double>(m.indexes.front());
    score -= (12 + static_cast<double>(m.indexes.back()) - first - static_cast<double>(n - 1)) * groups;
    score -= first * first * 0.2;
    if (!isStrict) {
        score *= 1000;
    } else {
        int unique = 1;
        for (size_t i = next[0]; i < text.size(); i = next[i]) ++unique;
        if (unique > 24) score *= (unique - 24) * 10;
    }
    const double extra = (static_cast<double>(text.size()) - static_cast<double>(n)) / 2;
    const double bonus = 1 + static_cast<double>(n * n);
    score -= extra;
    if (substring) score /= bonus;
    if (beginning) score /= bonus;
    m.score = score - extra;
    return m;
}

struct Search {
    std::string whole;                // trimmed, lower case
    std::vector<std::string> words;  // distinct; only for a search with spaces
};

Search prepareSearch(const std::string& search) {
    Search s;
    const size_t a = search.find_first_not_of(kSpaces);
    if (a == std::string::npos) return s;
    const std::string trimmed = search.substr(a, search.find_last_not_of(kSpaces) - a + 1);
    s.whole = lower(trimmed);
    if (trimmed.find(' ') == std::string::npos) return s;
    std::vector<std::string> seen;  // compared before lowering, as new Set() does
    for (size_t i = 0; i < trimmed.size();) {
        const size_t end = std::min(trimmed.find_first_of(kSpaces, i), trimmed.size());
        const std::string word = trimmed.substr(i, end - i);
        if (!word.empty() && std::find(seen.begin(), seen.end(), word) == seen.end()) {
            seen.push_back(word);
            s.words.push_back(lower(word));
        }
        i = end + 1;
    }
    return s;
}

// algorithmSpaces() for a search with spaces.
std::optional<double> score(const Search& search, const std::string& text) {
    if (search.whole.empty() || text.empty()) return std::nullopt;
    Target target{lower(text), nextBeginnings(text)};
    if (search.words.empty()) {
        const auto m = match(search.whole, target);
        return m ? std::optional(m->score) : std::nullopt;
    }
    const std::vector<size_t> original = target.next;
    double total = 0;
    size_t lastFirst = 0;
    for (size_t w = 0; w < search.words.size(); ++w) {
        const auto m = match(search.words[w], target);
        if (!m) return std::nullopt;
        const size_t first = m->indexes.front();
        const size_t last = m->indexes.back();
        if (w + 1 < search.words.size() && last - first + 1 == m->indexes.size()) {
            // The rest after a consecutive match counts as a beginning.
            const size_t replaced = target.next[last];
            for (size_t i = last + 1; i-- > 0 && target.next[i] == replaced;) target.next[i] = last + 1;
        }
        total += m->score / static_cast<double>(search.words.size());
        if (first < lastFirst) total -= static_cast<double>(lastFirst - first) * 2;
        lastFirst = first;
    }
    target.next = original;
    const auto whole = match(search.whole, target);
    return whole && whole->score > total ? whole->score : total;
}

}  // namespace

std::optional<double> fuzzyScore(const std::string& search, const std::string& target) {
    return score(prepareSearch(search), target);
}

std::vector<int> fuzzyGo(const std::string& search, const std::vector<std::string>& targets) {
    // The library's FastPriorityQueue, smallest first; go() fills its results
    // from the end as it polls, and the sifting decides between equal scores.
    struct Item {
        double score;
        int index;
    };
    const Search prepared = prepareSearch(search);
    std::vector<Item> heap;
    for (size_t i = 0; i < targets.size(); ++i) {
        const auto s = score(prepared, targets[i]);
        if (!s) continue;
        const Item item{*s, static_cast<int>(i)};
        size_t a = heap.size();
        heap.push_back(item);
        for (; a > 0 && item.score < heap[(a - 1) / 2].score; a = (a - 1) / 2) heap[a] = heap[(a - 1) / 2];
        heap[a] = item;
    }
    std::vector<int> out(heap.size());
    for (size_t size = heap.size(); size > 0;) {
        out[size - 1] = heap[0].index;
        const Item item = heap[--size];
        if (size == 0) break;
        size_t a = 0;
        for (size_t c = 1; c < size; c = 2 * a + 1) {
            a = c + 1 < size && heap[c + 1].score < heap[c].score ? c + 1 : c;
            heap[(a - 1) / 2] = heap[a];
        }
        for (; a > 0 && item.score < heap[(a - 1) / 2].score; a = (a - 1) / 2) heap[a] = heap[(a - 1) / 2];
        heap[a] = item;
    }
    return out;
}

int fuzzyBest(const std::string& search, const std::vector<std::string>& targets) {
    const std::vector<int> all = fuzzyGo(search, targets);
    return all.empty() ? -1 : all.front();
}

}  // namespace codenamemeep
