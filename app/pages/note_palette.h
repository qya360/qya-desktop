#pragma once

#include "base/color.h"

namespace app {

// Shared note color palette (0 default deep blue, 1 warm yellow, 2 green,
// 3 pink, 4 purple, 5 orange). Used by the note list, editor tint and the
// always-on-top desktop sticky card so a chosen color stays consistent.
inline ui::Color noteTintBg(int color)
{
    switch (color) {
    case 1: return ui::Color::rgb(58, 51, 39);
    case 2: return ui::Color::rgb(33, 56, 49);
    case 3: return ui::Color::rgb(57, 40, 52);
    case 4: return ui::Color::rgb(43, 40, 64);
    case 5: return ui::Color::rgb(60, 46, 36);
    default: return ui::Color();
    }
}

inline ui::Color noteTintBorder(int color)
{
    switch (color) {
    case 1: return ui::Color::rgb(116, 98, 62);
    case 2: return ui::Color::rgb(70, 118, 96);
    case 3: return ui::Color::rgb(116, 76, 98);
    case 4: return ui::Color::rgb(92, 82, 134);
    case 5: return ui::Color::rgb(124, 90, 62);
    default: return ui::Color();
    }
}

inline ui::Color noteAccentColor(int color)
{
    switch (color) {
    case 1: return ui::Color::rgb(202, 166, 84);
    case 2: return ui::Color::rgb(94, 168, 132);
    case 3: return ui::Color::rgb(198, 108, 138);
    case 4: return ui::Color::rgb(134, 114, 186);
    case 5: return ui::Color::rgb(205, 130, 78);
    default: return ui::Color::rgb(86, 126, 190);
    }
}

} // namespace app