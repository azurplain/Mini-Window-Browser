#pragma once

#include "ThemeManager.h"

#include <memory>

namespace xiaochuang {

// The two codes are read from the application's own resources on first paint.
// Only their square viewports are displayed. Never open an external URL.
class SupportCodes {
public:
    static constexpr int Width = 552;
    static constexpr int Height = 316;

    bool Draw(HMODULE module, const ThemeManager& theme, HDC dc, int width, int height, HFONT font);

private:
    struct Key {
        HMODULE module{};
        HFONT font{};
        int width{}, height{};
        bool dark{};
        bool operator==(const Key&) const = default;
    };
    Key key_{};
    std::unique_ptr<PaintSurface> frame_;
};

} // namespace xiaochuang
