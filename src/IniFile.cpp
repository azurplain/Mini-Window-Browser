#include "IniFile.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <string_view>

namespace xiaochuang {
namespace {
constexpr DWORD kMaxIniSize = 64u * 1024 * 1024;

std::wstring Trim(std::wstring_view value) {
    const auto first = value.find_first_not_of(L" \t");
    if (first == value.npos) return {};
    return std::wstring(value.substr(first, value.find_last_not_of(L" \t") - first + 1));
}

std::wstring Key(std::wstring_view input) {
    auto key = Trim(input);
    for (auto& c : key) if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
    return key;
}

bool Indexed(std::wstring_view section, std::wstring_view key) {
    const auto numbered = [&](std::wstring_view prefix) {
        return key.starts_with(prefix) && key.size() > prefix.size() &&
            key.find_first_not_of(L"0123456789", prefix.size()) == key.npos;
    };
    if (section == L"session") return numbered(L"tabtitle") || numbered(L"taburl");
    if (section == L"bookmarks") return numbered(L"title") || numbered(L"url");
    return false;
}

bool DecodeBytes(std::string_view bytes, UINT cp, std::wstring& out) {
    if (bytes.empty()) { out.clear(); return true; }
    const int count = static_cast<int>(bytes.size());
    const int length = MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, bytes.data(), count, nullptr, 0);
    if (!length) return false;
    out.resize(length);
    return MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, bytes.data(), count, out.data(), length) == length;
}

bool EncodeString(const std::wstring& text, UINT cp, std::string& out) {
    if (text.empty()) { out.clear(); return true; }
    BOOL loss = FALSE;
    const bool utf8 = cp == CP_UTF8;
    const DWORD flags = utf8 ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS;
    const int count = static_cast<int>(text.size());
    const int length = WideCharToMultiByte(cp, flags, text.data(), count, nullptr, 0, nullptr, utf8 ? nullptr : &loss);
    if (!length || loss) return false;
    out.resize(length);
    return WideCharToMultiByte(cp, flags, text.data(), count, out.data(), length, nullptr, utf8 ? nullptr : &loss)
        == length && !loss;
}

bool ValidUtf16(const std::wstring& text) {
    for (size_t i = 0; i < text.size(); ++i) {
        if (!text[i] || IS_LOW_SURROGATE(text[i])) return false;
        if (IS_HIGH_SURROGATE(text[i]) && (++i == text.size() || !IS_LOW_SURROGATE(text[i]))) return false;
    }
    return true;
}

bool ReplaceContents(const std::filesystem::path& path, const std::string& bytes, bool exists) {
    // A new sibling file belongs to this transaction only. Never delete or
    // reuse somebody else's config.ini.tmp. Never replace a partially written file.
    const auto temp = path.wstring() + L".tmp-" + std::to_wstring(GetCurrentProcessId()) +
                      L"-" + std::to_wstring(GetTickCount64());
    HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool ok = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr)
        && written == bytes.size() && FlushFileBuffers(file);
    const bool closed = CloseHandle(file) != FALSE;
    if (ok && closed) {
        if (exists ? ReplaceFileW(path.c_str(), temp.c_str(), nullptr, 0, nullptr, nullptr) :
                     MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH)) return true;
    }
    DeleteFileW(temp.c_str());
    return false;
}

} // namespace

bool IniFile::Decode(std::wstring& text) {
    std::string_view bytes(original_);
    if (bytes.empty()) return true;
    if (bytes.starts_with("\xff\xfe")) {
        bytes.remove_prefix(2);
        if (bytes.size() % sizeof(wchar_t)) return false;
        text.resize(bytes.size() / sizeof(wchar_t));
        if (!bytes.empty()) std::memcpy(text.data(), bytes.data(), bytes.size());
    } else if (bytes.starts_with("\xfe\xff")) {
        return false;
    } else if (bytes.starts_with("\xef\xbb\xbf")) {
        encoding_ = Encoding::Utf8Bom;
        if (!DecodeBytes(bytes.substr(3), CP_UTF8, text)) return false;
    } else if (DecodeBytes(bytes, CP_UTF8, text)) {
        // ASCII-only files produced by the legacy profile API have no BOM.
        const bool ascii = std::all_of(text.begin(), text.end(), [](wchar_t c) { return c < 128; });
        encoding_ = ascii ? Encoding::Ansi : Encoding::Utf8;
    } else {
        encoding_ = Encoding::Ansi;
        std::string roundTrip;
        if (!DecodeBytes(bytes, GetACP(), text) || !EncodeString(text, GetACP(), roundTrip) ||
            roundTrip != original_) return false;
    }
    return ValidUtf16(text);
}

bool IniFile::Encode(const std::wstring& text, std::string& bytes) const {
    if (text.size() > kMaxIniSize || !ValidUtf16(text)) return false;
    if (encoding_ == Encoding::Utf8 || encoding_ == Encoding::Utf8Bom) {
        if (!EncodeString(text, CP_UTF8, bytes)) return false;
        if (encoding_ == Encoding::Utf8Bom) bytes.insert(0, "\xef\xbb\xbf");
    } else if (encoding_ == Encoding::Ansi && EncodeString(text, GetACP(), bytes)) {
        return bytes.size() <= kMaxIniSize;
    } else {
        // The Win32 profile API used by older versions recognizes UTF-16 LE
        // with a BOM. Use it for new files and if the legacy ACP would lose text.
        if (text.size() >= kMaxIniSize / sizeof(wchar_t)) return false;
        bytes.assign("\xff\xfe", 2);
        bytes.append(reinterpret_cast<const char*>(text.data()), text.size() * sizeof(wchar_t));
    }
    return bytes.size() <= kMaxIniSize;
}

bool IniFile::Read(const std::filesystem::path& path) {
    *this = {};
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
    exists_ = true;
    LARGE_INTEGER length{};
    DWORD read = 0;
    const bool sized = GetFileSizeEx(file, &length) && length.QuadPart >= 0 && length.QuadPart <= kMaxIniSize;
    if (sized) original_.resize(static_cast<size_t>(length.QuadPart));
    const bool ok = sized && (original_.empty() ||
        (ReadFile(file, original_.data(), length.LowPart, &read, nullptr) && read == length.LowPart));
    CloseHandle(file);
    if (!ok) return false;
    std::wstring text;
    if (!Decode(text)) return false;
    Parse(text);
    return true;
}

void IniFile::Parse(const std::wstring& text) {
    const auto lineBreak = text.find_first_of(L"\r\n");
    if (lineBreak != text.npos && text.compare(lineBreak, 2, L"\r\n") != 0)
        eol_ = text.substr(lineBreak, 1);
    sections_.emplace_back();
    for (size_t start = 0; start < text.size();) {
        const auto end = text.find_first_of(L"\r\n", start);
        const auto line = text.substr(start, end - start);
        const auto trimmed = Trim(line);
        if (trimmed.size() >= 2 && trimmed.front() == L'[' && trimmed.back() == L']') {
            auto& section = sections_.emplace_back();
            section.header = line;
            section.name = Key(trimmed.substr(1, trimmed.size()-2));
            names_.try_emplace(section.name, sections_.size()-1);
        } else {
            auto& section = sections_.back();
            auto& row = section.lines.emplace_back();
            row.text = line;
            const auto equal = line.find(L'=');
            if (!trimmed.empty() && trimmed.front() != L';' && trimmed.front() != L'#' && equal != line.npos) {
                row.key = Key(line.substr(0, equal));
                section.keys.try_emplace(row.key, section.lines.size()-1);
            }
        }
        if (end == text.npos) break;
        start = end + 1;
        if (text[end] == L'\r' && start < text.size() && text[start] == L'\n') ++start;
    }
}

bool IniFile::Contains(const wchar_t* section, const std::wstring& key) const {
    const auto group = names_.find(Key(section));
    return group != names_.end() && sections_[group->second].keys.contains(Key(key));
}

std::wstring IniFile::Get(const wchar_t* section, const std::wstring& key, const std::wstring& fallback) const {
    const auto group = names_.find(Key(section));
    if (group == names_.end()) return fallback;
    const auto& data = sections_[group->second];
    const auto entry = data.keys.find(Key(key));
    if (entry == data.keys.end()) return fallback;
    const auto& line = data.lines[entry->second].text;
    auto value = Trim(std::wstring_view(line).substr(line.find(L'=') + 1));
    if (value.size() >= 2 && value.front() == value.back() && (value[0] == L'"' || value[0] == L'\''))
        return value.substr(1, value.size()-2);
    return value;
}

void IniFile::Put(const wchar_t* section, const std::wstring& key, const std::wstring& value) {
    const auto [it, added] = names_.try_emplace(Key(section), sections_.size());
    if (added) {
        auto& group = sections_.emplace_back();
        group.name = it->first;
        group.header = std::wstring(L"[") + section + L"]";
    }
    auto& data = sections_[it->second];
    const auto [field, inserted] = data.keys.try_emplace(Key(key), data.lines.size());
    if (inserted) data.lines.emplace_back().key = field->first;
    auto& row = data.lines[field->second];
    row.written = true;
    std::wstring clean = value;
    for (auto& c : clean) if (!c || c == L'\r' || c == L'\n') c = L' ';
    const bool quoted = clean.size() >= 2 && clean.front() == clean.back() &&
                        (clean.front() == L'"' || clean.front() == L'\'');
    if (quoted || (!clean.empty() && (clean.find_first_of(L" \t") == 0 || clean.back() == L' ' || clean.back() == L'\t')))
        clean = L"\"" + clean + L"\"";
    row.text = key + L"=" + clean;
}

bool IniFile::Commit(const std::filesystem::path& path) const {
    std::wstring text;
    text.reserve(original_.size());
    for (const auto& section : sections_) {
        if (!section.header.empty()) text += section.header + eol_;
        for (const auto& line : section.lines) {
            if (!line.written && Indexed(section.name, line.key)) continue;
            if (!line.written && section.name == L"presets" && line.key.starts_with(L'p')) {
                const auto end = line.key.find_first_not_of(L"0123456789", 1);
                if (end != line.key.npos && end > 1 && line.key[end] == L'_') {
                    // Clear deleted presets and deleted tab URLs/titles only.
                    // A kept preset may have other keys from a newer version.
                    const auto name = section.keys.find(line.key.substr(0, end + 1) + L"name");
                    if (name == section.keys.end() || !section.lines[name->second].written) continue;
                    const auto field = std::wstring_view(line.key).substr(end + 1);
                    if (field.starts_with(L"tab")) {
                        const auto suffix = field.find_first_not_of(L"0123456789", 3);
                        if (suffix != field.npos && suffix > 3 &&
                            (field.substr(suffix) == L"_url" || field.substr(suffix) == L"_title" ||
                             field.substr(suffix) == L"url" || field.substr(suffix) == L"title")) continue;
                    }
                }
            }
            text += line.text;
            text += eol_;
        }
    }
    std::string bytes;
    if (!Encode(text, bytes)) return false;
    return bytes == original_ || ReplaceContents(path, bytes, exists_);
}

} // namespace xiaochuang
