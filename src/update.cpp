#include "update.h"

#include <windows.h>

#include <bcrypt.h>

#include "http.h"
#include "util.h"

namespace {

std::string Sha256Hex(std::string_view data) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return {};
    unsigned char hash[32];
    const NTSTATUS status = BCryptHash(algorithm, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())),
                                       (ULONG)data.size(), hash, sizeof(hash));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (status != 0) return {};
    std::string hex;
    for (const unsigned char byte : hash) {
        hex += "0123456789abcdef"[byte >> 4];
        hex += "0123456789abcdef"[byte & 15];
    }
    return hex;
}

std::wstring NewPath() { return ExePath() + L".new"; }
std::wstring OldPath() { return ExePath() + L".old"; }

bool Remove(const std::wstring& path) {
    return DeleteFileW(path.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND;
}

}  // namespace

std::optional<std::wstring> CheckForUpdate() {
    const HttpResult r = HttpProbe(std::wstring(kReleasesUrl) + L"/latest", 8000);
    const std::wstring tag = ReleaseTag(r.location);
    if (tag.empty()) {
        Log(L"update: check failed: %s", r.status ? Fmt(L"HTTP %u", r.status).c_str() : r.error.c_str());
        return std::nullopt;
    }
    const bool newer = IsNewerRelease(tag, Utf8ToWide(RAINYDASH_VERSION));
    Log(L"update: latest release is %s%s", tag.c_str(), newer ? L", newer than this build" : L"");
    return newer ? tag : std::wstring();
}

std::wstring DownloadUpdate(const std::wstring& tag) {
    // The address is built from constants and a tag that passed ReleaseTag;
    // nothing else from a server response decides where the download comes from.
    const std::wstring url = std::wstring(kReleasesUrl) + L"/download/" + tag + L"/rainydash.exe";

    const HttpResult sum = HttpGet(url + L".sha256");
    if (!sum.ok) return L"checksum: " + sum.error;
    const std::string expected = ParseSha256(sum.body);
    if (expected.empty()) return L"checksum: unexpected format";

    const HttpResult exe = HttpGet(url);
    if (!exe.ok) return L"download: " + exe.error;
    if (Sha256Hex(exe.body) != expected) return L"download: checksum mismatch";

    if (!WriteFile8(NewPath(), exe.body)) {
        DeleteFileW(NewPath().c_str());
        return L"cannot write to " + ExeDir();
    }
    return {};
}

bool SwapInUpdate() {
    const std::wstring exe = ExePath();
    if (!MoveFileExW(exe.c_str(), OldPath().c_str(), MOVEFILE_REPLACE_EXISTING)) return false;
    if (MoveFileExW(NewPath().c_str(), exe.c_str(), 0)) return true;
    MoveFileExW(OldPath().c_str(), exe.c_str(), 0);
    return false;
}

void RollBackUpdate() { MoveFileExW(OldPath().c_str(), ExePath().c_str(), MOVEFILE_REPLACE_EXISTING); }

bool RemoveUpdateLeftovers() {
    const bool removedOld = Remove(OldPath());
    return Remove(NewPath()) && removedOld;
}
