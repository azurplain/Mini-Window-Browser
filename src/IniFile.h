#pragma once

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace xiaochuang {

// One in-memory transaction per load/save. Keep the INI keys, comments and
// unrelated sections, including settings from newer or older builds.
class IniFile {
public:
    bool Read(const std::filesystem::path& path);
    bool Contains(const wchar_t* section, const std::wstring& key) const;
    std::wstring Get(const wchar_t* section, const std::wstring& key, const std::wstring& fallback = {}) const;
    void Put(const wchar_t* section, const std::wstring& key, const std::wstring& value);
    bool Commit(const std::filesystem::path& path) const;

private:
    struct Line {
        std::wstring text;
        std::wstring key;
        bool written = false;
    };
    struct Section {
        std::wstring header;
        std::wstring name;
        std::vector<Line> lines;
        std::unordered_map<std::wstring, size_t> keys;
    };

    enum class Encoding { Utf16, Utf8Bom, Utf8, Ansi };
    Encoding encoding_ = Encoding::Utf16;
    bool exists_ = false;
    std::wstring eol_ = L"\r\n";
    std::string original_;
    std::vector<Section> sections_;
    std::unordered_map<std::wstring, size_t> names_;
    bool Decode(std::wstring& text);
    bool Encode(const std::wstring& text, std::string& bytes) const;
    void Parse(const std::wstring& text);
};

} // namespace xiaochuang
