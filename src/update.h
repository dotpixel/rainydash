#pragma once

#include <array>
#include <optional>
#include <string>
#include <string_view>

// Updates come from the project's GitHub releases. Besides the zip, a release
// carries rainydash.exe and rainydash.exe.sha256. Those two names and the
// address below are a contract with every copy already installed.
inline constexpr std::wstring_view kReleasesUrl = L"https://github.com/dotpixel/rainydash/releases";

// "1.2.3" -> {1, 2, 3}. Exactly three numbers of up to five digits.
inline bool ParseVersion(std::wstring_view s, std::array<int, 3>& out) {
    size_t i = 0;
    for (int part = 0; part < 3; ++part) {
        if (part > 0 && (i >= s.size() || s[i++] != L'.')) return false;
        const size_t start = i;
        int value = 0;
        while (i < s.size() && i - start < 5 && s[i] >= L'0' && s[i] <= L'9') value = value * 10 + (s[i++] - L'0');
        if (i == start) return false;
        out[part] = value;
    }
    return i == s.size();
}

// <releases>/latest redirects to <releases>/tag/v1.2.3. Returns "v1.2.3", or
// nothing if the target is anything else: the tag goes into a download address.
inline std::wstring ReleaseTag(std::wstring_view location) {
    const std::wstring prefix = std::wstring(kReleasesUrl) + L"/tag/";
    if (!location.starts_with(prefix)) return {};
    const std::wstring_view tag = location.substr(prefix.size());
    std::array<int, 3> version;
    if (tag.empty() || tag[0] != L'v' || !ParseVersion(tag.substr(1), version)) return {};
    return std::wstring(tag);
}

// Is the release "v1.3.0" newer than the build "1.2.0"?
inline bool IsNewerRelease(std::wstring_view tag, std::wstring_view current) {
    std::array<int, 3> a, b;
    if (tag.empty() || tag[0] != L'v' || !ParseVersion(tag.substr(1), a) || !ParseVersion(current, b)) return false;
    return a > b;
}

// The digest from "<64 hex digits>  rainydash.exe", in lower case. Empty if malformed.
inline std::string ParseSha256(std::string_view text) {
    std::string hex;
    for (const char c : text.substr(0, 64)) {
        const bool digit = c >= '0' && c <= '9';
        if (!digit && !(c >= 'a' && c <= 'f') && !(c >= 'A' && c <= 'F')) return {};
        hex += digit || c >= 'a' ? c : (char)(c - 'A' + 'a');
    }
    if (hex.size() != 64) return {};
    if (text.size() > 64 && text[64] != ' ' && text[64] != '\r' && text[64] != '\n') return {};
    return hex;
}

// One request to GitHub, without a response body. No answer: the request
// failed. Empty: this build is current. Otherwise the tag of the newer release.
std::optional<std::wstring> CheckForUpdate();

// Downloads the release executable, verifies its SHA-256 and stores it next to
// the running one as rainydash.exe.new. Blocking. Returns an error text, empty on success.
std::wstring DownloadUpdate(const std::wstring& tag);
// Renames the running executable to rainydash.exe.old and puts the downloaded
// one in its place. Windows allows renaming a running executable, not overwriting it.
bool SwapInUpdate();
// Undoes SwapInUpdate if the new executable did not start.
void RollBackUpdate();
// Deletes rainydash.exe.old and .new. False if one is still locked by the previous instance.
bool RemoveUpdateLeftovers();
