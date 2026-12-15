#include "config.h"

#include "util.h"

#include <cmath>
#include <cwchar>

namespace {

const char kBom[] = "\xEF\xBB\xBF";

std::string TrimA(std::string_view s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') ++a;
    while (b > a && (unsigned char)s[b - 1] <= ' ') --b;
    return std::string(s.substr(a, b - a));
}

std::string LowerA(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
}

std::vector<std::string> SplitLines(std::string_view raw) {
    std::vector<std::string> lines;
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t next = raw.find('\n', pos);
        if (next == std::string_view::npos) next = raw.size();
        std::string_view line = raw.substr(pos, next - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        lines.emplace_back(line);
        pos = next + 1;
    }
    return lines;
}

bool IsComment(const std::string& trimmed) { return trimmed.empty() || trimmed[0] == ';' || trimmed[0] == '#'; }

// Returns the lower-cased section name if the line is a "[section]" header.
bool ParseHeader(const std::string& trimmed, std::string& name) {
    if (trimmed.size() < 2 || trimmed[0] != '[') return false;
    const size_t end = trimmed.find(']');
    if (end == std::string::npos) return false;
    name = LowerA(TrimA(std::string_view(trimmed).substr(1, end - 1)));
    return true;
}

bool ParseKeyValue(const std::string& trimmed, std::string& key, std::string& value) {
    if (IsComment(trimmed)) return false;
    const size_t eq = trimmed.find('=');
    if (eq == std::string::npos) return false;
    key = LowerA(TrimA(std::string_view(trimmed).substr(0, eq)));
    value = TrimA(std::string_view(trimmed).substr(eq + 1));
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') value = value.substr(1, value.size() - 2);
    return !key.empty();
}

}  // namespace

bool Config::Load(const std::wstring& path) {
    path_ = path;
    data_.clear();
    std::string raw;
    if (!ReadFile8(path, raw)) return false;
    std::string_view view = raw;
    if (view.substr(0, 3) == kBom) view.remove_prefix(3);

    std::string section;
    for (const std::string& line : SplitLines(view)) {
        const std::string trimmed = TrimA(line);
        std::string name, key, value;
        if (ParseHeader(trimmed, name)) {
            section = name;
        } else if (ParseKeyValue(trimmed, key, value)) {
            data_[Utf8ToWide(section)][Utf8ToWide(key)] = Utf8ToWide(value);
        }
    }
    return true;
}

bool Config::Has(const std::wstring& section, const std::wstring& key) const {
    const auto s = data_.find(ToLower(section));
    if (s == data_.end()) return false;
    const auto k = s->second.find(ToLower(key));
    return k != s->second.end() && !k->second.empty();
}

std::wstring Config::Str(const std::wstring& section, const std::wstring& key, const std::wstring& def) const {
    const auto s = data_.find(ToLower(section));
    if (s == data_.end()) return def;
    const auto k = s->second.find(ToLower(key));
    if (k == s->second.end() || k->second.empty()) return def;
    return k->second;
}

int Config::Int(const std::wstring& section, const std::wstring& key, int def) const {
    return (int)std::lround(Num(section, key, def));
}

double Config::Num(const std::wstring& section, const std::wstring& key, double def) const {
    const std::wstring v = Str(section, key);
    if (v.empty()) return def;
    wchar_t* end = nullptr;
    const double d = wcstod(v.c_str(), &end);
    return end == v.c_str() ? def : d;
}

bool Config::Bool(const std::wstring& section, const std::wstring& key, bool def) const {
    const std::wstring v = ToLower(Str(section, key));
    if (v.empty()) return def;
    return v == L"1" || v == L"true" || v == L"yes" || v == L"on";
}

D2D1_COLOR_F Config::Color(const std::wstring& section, const std::wstring& key, const D2D1_COLOR_F& def) const {
    const std::vector<std::wstring> parts = Split(Str(section, key), L',');
    if (parts.size() < 3) return def;
    float c[4] = {0, 0, 0, 255};
    for (size_t i = 0; i < parts.size() && i < 4; ++i) {
        c[i] = (float)wcstod(parts[i].c_str(), nullptr);
        if (c[i] < 0) c[i] = 0;
        if (c[i] > 255) c[i] = 255;
    }
    return D2D1_COLOR_F{c[0] / 255.f, c[1] / 255.f, c[2] / 255.f, c[3] / 255.f};
}

void Config::SetMany(const std::wstring& section,
                     const std::vector<std::pair<std::wstring, std::wstring>>& values) {
    for (const auto& [k, v] : values) data_[ToLower(section)][ToLower(k)] = v;
    if (path_.empty()) return;

    std::string raw;
    ReadFile8(path_, raw);
    const bool hasBom = raw.compare(0, 3, kBom) == 0;
    const bool crlf = raw.empty() || raw.find("\r\n") != std::string::npos;
    std::vector<std::string> lines = SplitLines(std::string_view(raw).substr(hasBom ? 3 : 0));

    const std::string wantSection = LowerA(WideToUtf8(section));
    for (const auto& [wkey, wvalue] : values) {
        const std::string key = LowerA(WideToUtf8(wkey));
        const std::string newLine = WideToUtf8(wkey) + " = " + WideToUtf8(wvalue);

        // Locate the section: [begin, end) are the lines after its header.
        size_t begin = std::string::npos, end = lines.size();
        for (size_t i = 0; i < lines.size(); ++i) {
            std::string name;
            if (!ParseHeader(TrimA(lines[i]), name)) continue;
            if (begin == std::string::npos) {
                if (name == wantSection) begin = i + 1;
            } else {
                end = i;
                break;
            }
        }
        if (begin == std::string::npos) {
            if (!lines.empty() && !TrimA(lines.back()).empty()) lines.emplace_back();
            lines.push_back("[" + WideToUtf8(section) + "]");
            lines.push_back(newLine);
            continue;
        }

        bool replaced = false;
        size_t insertAt = begin;
        for (size_t i = begin; i < end; ++i) {
            const std::string trimmed = TrimA(lines[i]);
            if (!trimmed.empty()) insertAt = i + 1;
            std::string k, v;
            if (ParseKeyValue(trimmed, k, v) && k == key) {
                lines[i] = newLine;
                replaced = true;
                break;
            }
        }
        if (!replaced) lines.insert(lines.begin() + (ptrdiff_t)insertAt, newLine);
    }

    std::string out = hasBom ? kBom : "";
    const char* eol = crlf ? "\r\n" : "\n";
    for (const std::string& line : lines) {
        out += line;
        out += eol;
    }
    WriteFile8(path_, out);
}
