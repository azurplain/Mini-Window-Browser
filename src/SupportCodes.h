#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <array>
#include <vector>

namespace xiaochuang {

class ThemeManager;

// The two codes are read from the application's own resources on first paint.
// Only their square viewports are displayed. Never open an external URL.
class SupportCodes {
public:
    static constexpr int Width = 552;
    static constexpr int Height = 316;

    bool Draw(HMODULE module, const ThemeManager& theme, HDC dc, int width, int height, HFONT font);

private:
    bool Load(HMODULE module, int side);
    int size_ = 0;
    std::array<std::vector<DWORD>, 2> pixels_;
};

} // namespace xiaochuang
