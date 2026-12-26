#pragma once

namespace app::weather_glyph {

// 24x24 line glyphs shared by the home weather widget and the detail panel.
inline constexpr const wchar_t* kClear =
    L"M12 8a4 4 0 1 0 0 8 4 4 0 1 0 0-8z M12 2.5v2.2 M12 19.3v2.2 M2.5 12h2.2 M19.3 12h2.2 "
    L"M5.2 5.2l1.6 1.6 M17.2 17.2l1.6 1.6 M18.8 5.2l-1.6 1.6 M6.8 17.2l-1.6 1.6";
inline constexpr const wchar_t* kPartly =
    L"M8.2 4.2a3.4 3.4 0 1 0 0 6.8 3.4 3.4 0 1 0 0-6.8z M8.2 1.8v1.4 M3.8 5.8H2.4 M13 5.8h1.4 "
    L"M6.5 18.2h8.6a3.7 3.7 0 0 0 .7-7.35 5.2 5.2 0 0 0-9.9 1.5 3 3 0 0 0 .6 5.85z";
inline constexpr const wchar_t* kCloud =
    L"M7.5 18h9.2a4.3 4.3 0 0 0 .7-8.5A6 6 0 0 0 6 11.2 3.5 3.5 0 0 0 7.5 18z";
inline constexpr const wchar_t* kRain =
    L"M7.5 15.5h9.2a4.3 4.3 0 0 0 .7-8.5A6 6 0 0 0 6 8.7a3.5 3.5 0 0 0 1.5 6.8z "
    L"M8.5 18.2l-1 2.3 M12.5 18.2l-1 2.3 M16.5 18.2l-1 2.3";
inline constexpr const wchar_t* kSnow =
    L"M7.5 15.5h9.2a4.3 4.3 0 0 0 .7-8.5A6 6 0 0 0 6 8.7a3.5 3.5 0 0 0 1.5 6.8z "
    L"M8.5 18.4v2 M7.6 19.4h1.8 M12.5 18.4v2 M11.6 19.4h1.8 M16.5 18.4v2 M15.6 19.4h1.8";
inline constexpr const wchar_t* kThunder =
    L"M7.5 15.5h9.2a4.3 4.3 0 0 0 .7-8.5A6 6 0 0 0 6 8.7a3.5 3.5 0 0 0 1.5 6.8z "
    L"M12.8 16.5l-1.7 3h2.6l-1.7 3";
inline constexpr const wchar_t* kFog = L"M4.5 8h15 M3 12h18 M5 16h14 M7 20h10";
inline constexpr const wchar_t* kOffline =
    L"M7.5 17h9.2a4.3 4.3 0 0 0 .7-8.5A6 6 0 0 0 6 10.2 3.5 3.5 0 0 0 7.5 17z "
    L"M4 4l16 16";

inline const wchar_t* forCode(int code, bool available, bool offline)
{
    if (!available) {
        return offline ? kOffline : kCloud;
    }
    if (code == 0) {
        return kClear;
    }
    if (code == 1 || code == 2) {
        return kPartly;
    }
    if (code == 3) {
        return kCloud;
    }
    if (code == 45 || code == 48) {
        return kFog;
    }
    if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) {
        return kRain;
    }
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) {
        return kSnow;
    }
    if (code >= 95) {
        return kThunder;
    }
    return kCloud;
}

} // namespace app::weather_glyph