#pragma once
#include <windows.h>

#include <d2d1.h>

#include <map>
#include <string>
#include <utility>
#include <vector>

// UTF-8 INI file. Section and key names are case-insensitive.
// Lines starting with ';' or '#' are comments; there are no inline comments.
class Config {
public:
    bool Load(const std::wstring& path);
    const std::wstring& Path() const { return path_; }

    bool Has(const std::wstring& section, const std::wstring& key) const;
    std::wstring Str(const std::wstring& section, const std::wstring& key, const std::wstring& def = L"") const;
    int Int(const std::wstring& section, const std::wstring& key, int def) const;
    double Num(const std::wstring& section, const std::wstring& key, double def) const;
    bool Bool(const std::wstring& section, const std::wstring& key, bool def) const;
    // "r,g,b" or "r,g,b,a" with 0-255 components.
    D2D1_COLOR_F Color(const std::wstring& section, const std::wstring& key, const D2D1_COLOR_F& def) const;

    // Updates values in memory and rewrites only the affected lines of the file,
    // keeping comments and everything else intact.
    void SetMany(const std::wstring& section, const std::vector<std::pair<std::wstring, std::wstring>>& values);

private:
    std::wstring path_;
    std::map<std::wstring, std::map<std::wstring, std::wstring>> data_;
};
