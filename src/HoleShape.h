#pragma once
#include <windows.h>

namespace xiaochuang {
// Only the ellipse is reusable. The caller transfers each successful result
// to Windows via SetWindowRgn and retains ownership on failure.
class HoleShape {
    HRGN ellipse_ = nullptr;
    POINT center_{};
    int radius_ = 0;
public:
    HoleShape() = default;
    HoleShape(const HoleShape&) = delete;
    HoleShape& operator=(const HoleShape&) = delete;
    ~HoleShape() { Reset(); }

    void Reset() {
        if (ellipse_) DeleteObject(ellipse_);
        ellipse_ = nullptr;
    }

    HRGN Cut(const RECT& bounds, POINT center, int radius) {
        if (radius <= 0) return nullptr;
        if (!ellipse_ || radius_ != radius) {
            Reset();
            ellipse_ = CreateEllipticRgn(center.x - radius, center.y - radius,
                                         center.x + radius, center.y + radius);
            if (!ellipse_) return nullptr;
            radius_ = radius;
        } else if ((center.x != center_.x || center.y != center_.y) &&
                   OffsetRgn(ellipse_, center.x - center_.x, center.y - center_.y) == ERROR) {
            Reset();
            return nullptr;
        }
        center_ = center;
        HRGN result = CreateRectRgnIndirect(&bounds);
        if (result && CombineRgn(result, result, ellipse_, RGN_DIFF) == ERROR) {
            DeleteObject(result);
            return nullptr;
        }
        return result;
    }
};
} // namespace xiaochuang
