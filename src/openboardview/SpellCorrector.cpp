#include "SpellCorrector.h"
#include <cctype>

namespace {
std::string Lowercase(std::string word) {
	std::transform(word.begin(), word.end(), word.begin(), [](unsigned char ch) {
		return static_cast<char>(std::tolower(ch));
	});
	return word;
}
}

void SpellCorrector::setDictionary(const std::vector<std::string>& dictionary) {
	this->dictionary.clear();
	this->dictionary.reserve(dictionary.size());
	for (const auto &word : dictionary) this->dictionary.emplace_back(word, Lowercase(word));
}

/**
 * From https://en.wikibooks.org/wiki/Algorithm_Implementation/Strings/Levenshtein_distance#C.2B.2B
 * Added a limit parameter to limit the machting to n characters of the second string.
 */
unsigned int SpellCorrector::levenshtein_distance(const std::string& s1, const std::string& s2, size_t limit) {
	const std::size_t len1 = s1.size(), len2 = s2.size();
	limit = std::min(limit, len2);
	std::vector<unsigned int> col(limit+1), prevCol(limit+1);

	for (unsigned int i = 0; i < prevCol.size(); i++)
		prevCol[i] = i;
	for (unsigned int i = 0; i < len1; i++) {
		col[0] = i+1;
		for (unsigned int j = 0; j < limit; j++)
			col[j+1] = std::min({ prevCol[1 + j] + 1, col[j] + 1, prevCol[j] + (s1[i]==s2[j] ? 0 : 1) });
		col.swap(prevCol);
	}
	return prevCol[limit];
}

/**
 * Compute the levenshtein distance with a limit to s1 length + 1 character.
 * Returns 0 (meaning not matched) when the distance is above the threshold.
 */
unsigned int SpellCorrector::fuzzy_match(const std::string& s1, const std::string& s2) {
	unsigned int score = levenshtein_distance(s1, s2, s1.size() + 1);
	if (score > this->threshold) return 0;
	return threshold - score;
}

std::vector<std::string> SpellCorrector::suggest(const std::string &word, size_t limit) {
	const auto query = Lowercase(word);
	std::vector<std::pair<const std::string *, unsigned int>> scores;
	for (const auto &entry : dictionary) {
		const auto score = fuzzy_match(query, entry.second);
		if (score) scores.emplace_back(&entry.first, score);
	}

	const auto count = std::min(limit, scores.size());
	std::partial_sort(scores.begin(), scores.begin() + count, scores.end(),
	    [](const std::pair<const std::string *, unsigned int> &a,
	       const std::pair<const std::string *, unsigned int> &b) {
		    if (a.second != b.second) return a.second > b.second;
		    return *a.first < *b.first;
	    });
	std::vector<std::string> suggestions;
	suggestions.reserve(count);
	for (size_t i = 0; i < count; ++i) suggestions.push_back(*scores[i].first);
	return suggestions;
}
