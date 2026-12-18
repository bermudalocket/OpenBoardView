#include "utils.h"
#include <SDL.h>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <locale>
#include <sstream>
#include <cstdint>

#ifndef _WIN32
#include <dirent.h>
#endif
#include <sys/stat.h>
#include <sys/types.h>

// Loads an entire file in to memory
std::vector<char> file_as_buffer(const filesystem::path &filepath, std::string &error_msg) {
	std::vector<char> data;

	if (!filesystem::is_regular_file(filepath)) {
		error_msg = "Not a regular file";
		SDL_LogError(SDL_LOG_CATEGORY_ERROR, "Error opening %s: %s", filepath.string().c_str(), error_msg.c_str());
		return data;
	}

	ifstream file;
	file.open(filepath, std::ios::in | std::ios::binary | std::ios::ate);

	if (!file.is_open()) {
		error_msg = strerror(errno);
		SDL_LogError(SDL_LOG_CATEGORY_ERROR, "Error opening %s: %s", filepath.string().c_str(), error_msg.c_str());
		return data;
	}

	file.seekg(0, std::ios_base::end);
	std::streampos sz = file.tellg();
	ENSURE(sz >= 0, error_msg);
	data.reserve(sz);
	file.seekg(0, std::ios_base::beg);
	data.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());

	ENSURE(data.size() == static_cast<unsigned int>(sz), error_msg);
	file.close();

	return data;
}

// Extract extension from filename and check against given fileext
// fileext must be lowercase
bool check_fileext(const filesystem::path &filepath, const std::string fileext) {
	std::string ext{filepath.extension().string()}; // extract file ext
	std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);                 // make ext lowercase
	return ext == fileext;
}

// Returns true if the given str was found in buf
bool find_str_in_buf(const std::string str, const std::vector<char> &buf) {
	return std::search(buf.begin(), buf.end(), str.begin(), str.end()) != buf.end();
}

// Case insensitive comparison of std::string
bool compare_string_insensitive(const std::string &str1, const std::string &str2) {
	return str1.size() == str2.size() && std::equal(str2.begin(), str2.end(), str1.begin(), [](const char &a, const char &b) {
		       return std::tolower(a) == std::tolower(b);
		   });
}

// Case insensitive lookup of a filename at the given path
filesystem::path lookup_file_insensitive(const filesystem::path &path, const std::string &filename, std::string &error_msg) {
	std::error_code ec;
	filesystem::directory_iterator di{path, ec};

	if (ec) {
		error_msg = "Error looking up '" + filename + "' in '" + path.string().c_str() + "': " + ec.message();
		SDL_LogError(SDL_LOG_CATEGORY_ERROR, "Error looking up '%s' in '%s': %d - %s", filename.c_str(), path.string().c_str(), ec.value(), ec.message().c_str());
		return {};
	}

	for(auto& p: filesystem::directory_iterator(path)) {
		if (compare_string_insensitive(p.path().filename().string(), filename)) {
			return p.path();
		}
	}
	error_msg = filename + ": file not found in '" + path.string() + "'.";
	return {};
}

// Split a string in a vector, delimiter is a space (stringstream iterator)
std::vector<std::string> split_string(const std::string str) {
	std::istringstream iss(str);
	return {std::istream_iterator<std::string>{iss}, std::istream_iterator<std::string>{}};
}

// Split a string in a vector with given delimiter
std::vector<std::string> split_string(const std::string &str, char delimeter) {
	std::istringstream iss(str);
	std::string item;
	std::vector<std::string> strs;
	while (std::getline(iss, item, delimeter)) {
		strs.push_back(item);
	}
	return strs;
}

std::string FormatVoltage(double volts) {
	std::ostringstream text;
	text.imbue(std::locale::classic());
	text << volts << " V";
	return text.str();
}

std::string FormatMeasurement(const std::string &raw) {
	// Trim leading/trailing whitespace
	size_t start = raw.find_first_not_of(" \t\r\n");
	if (start == std::string::npos) return raw;
	size_t end = raw.find_last_not_of(" \t\r\n");
	std::string s = raw.substr(start, end - start + 1);

	// Replace 'u'/'U' with UTF-8 μ (U+03BC = 0xCE 0xBC) when preceded by a digit
	// (ignoring spaces) and followed by a unit letter (e.g. 100uF, 4.7 uH), so
	// plain words like "buffer" or "UV" are not mangled.
	std::string result;
	result.reserve(s.size() + 4);
	for (size_t i = 0; i < s.size(); i++) {
		if ((s[i] == 'u' || s[i] == 'U') && i + 1 < s.size()) {
			size_t prev = i;
			while (prev > 0 && s[prev - 1] == ' ') --prev;
			const bool afterDigit = prev > 0 && isdigit((unsigned char)s[prev - 1]);
			char next = (char)toupper((unsigned char)s[i + 1]);
			if (afterDigit && (next == 'F' || next == 'H' || next == 'V' || next == 'A' || next == 'W')) {
				result += "\xCE\xBC";
				continue;
			}
		}
		result += s[i];
	}
	s = std::move(result);

	if (s.empty()) return s;

	// If it already ends with Ω (UTF-8 U+03A9 = 0xCE 0xA9), leave it
	if (s.size() >= 2 &&
	    (uint8_t)s[s.size() - 2] == 0xCE &&
	    (uint8_t)s[s.size() - 1] == 0xA9) return s;

	// If it ends with a known unit letter, leave it as-is
	char last = s.back();
	if (last == 'F' || last == 'H' || last == 'V' || last == 'A' || last == 'W') return s;
	if (last == 'f' || last == 'h' || last == 'v' || last == 'a' || last == 'w') return s;

	// If the string contains at least one digit and consists only of digits,
	// decimal points, spaces, and known SI prefix/resistance designators, treat
	// it as ohms and append Ω.
	bool has_digit = false;
	bool looks_like_resistance = true;
	for (size_t i = 0; i < s.size(); i++) {
		uint8_t c = (uint8_t)s[i];
		if (isdigit(c)) { has_digit = true; continue; }
		if (c == '.' || c == ',' || c == ' ') continue;
		if (c == 'k' || c == 'K' || c == 'M' || c == 'm') continue;
		if (c == 'n' || c == 'p' || c == 'R' || c == 'G' || c == 'T') continue;
		// μ is two bytes: 0xCE 0xBC
		if (c == 0xCE && i + 1 < s.size() && (uint8_t)s[i + 1] == 0xBC) { i++; continue; }
		looks_like_resistance = false;
		break;
	}

	if (has_digit && looks_like_resistance) s += "\xCE\xA9"; // Ω

	return s;
}
