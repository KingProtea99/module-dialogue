#pragma once

#include "dialogue/editor/StoryText.h"

#include <optional>

// The project's texts beside the story: a line may hold a key of assets/strings/<language>.txt instead of words. The graph shows the words, and
// changing them there changes one line of that file. No ImGui here (tests/StoryTests.cpp).
namespace dialogue::story {

// One language's file, "key = text" per line (engine mealkit/loc/Strings.h)
struct Words {
    std::string language, path;
    bool crlf = false;
    std::vector<std::string> lines;
    std::map<std::string, size_t, std::less<>> at; // key -> line

    void read(std::string_view text) {
        crlf = text.find("\r\n") != std::string_view::npos;
        lines.clear();
        while (!text.empty()) {
            const size_t end = text.find('\n');
            std::string_view line = text.substr(0, end);
            if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
            lines.emplace_back(line);
            text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
        }
        index();
    }
    std::string write() const {
        std::string out;
        for (const std::string& line : lines) out += line + (crlf ? "\r\n" : "\n");
        return out;
    }
    std::optional<std::string> get(std::string_view key) const {
        const auto it = at.find(key);
        if (it == at.end()) return std::nullopt;
        const std::string& line = lines[it->second];
        return std::string(trimmed(std::string_view(line).substr(line.find('=') + 1)));
    }
    // Nothing: the line goes
    void set(const std::string& key, const std::optional<std::string>& value) {
        const auto it = at.find(key);
        if (!value) {
            if (it != at.end()) lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(it->second));
        } else {
            std::string line = key + " = ";
            for (const char c : *value) line += c == '\n' ? std::string("\\n") : c == '\r' ? std::string() : std::string(1, c);
            if (it != at.end()) lines[it->second] = std::move(line);
            else lines.push_back(std::move(line));
        }
        index();
    }

private:
    static std::string_view trimmed(std::string_view s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
        return s;
    }
    void index() {
        at.clear();
        for (size_t i = 0; i < lines.size(); ++i) {
            const std::string_view line = trimmed(lines[i]);
            const size_t eq = line.find('=');
            if (line.empty() || line[0] == '#' || line[0] == '@' || eq == std::string_view::npos) continue;
            at.emplace(std::string(trimmed(line.substr(0, eq))), i);
        }
    }
};

} // namespace dialogue::story
