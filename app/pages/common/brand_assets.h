#pragma once

#include <windows.h>

#include <memory>
#include <string>

#include "render/image.h"

namespace app::brand {

// Product artwork shipped with the desktop assistant. Loaded once per module from
// the installed resources folder, falling back to the executable's icon resource.
inline std::shared_ptr<const ui::Image> productIcon()
{
    static std::shared_ptr<const ui::Image> cached = []() -> std::shared_ptr<const ui::Image> {
        wchar_t exePath[MAX_PATH] = {};
        const DWORD length = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        if (length > 0 && length < MAX_PATH) {
            std::wstring path(exePath, length);
            const std::size_t slash = path.find_last_of(L"\\/");
            if (slash != std::wstring::npos) {
                path.resize(slash + 1);
                path += L"resources\\qya-desktop-256.png";
                auto fromFile = ui::Image::fromFile(path);
                if (fromFile && fromFile->valid()) {
                    return fromFile;
                }
            }
        }
        HICON icon = static_cast<HICON>(LoadImageW(nullptr, MAKEINTRESOURCEW(101), IMAGE_ICON, 256, 256,
                                                   LR_DEFAULTCOLOR));
        if (icon == nullptr) {
            icon = static_cast<HICON>(LoadImageW(nullptr, MAKEINTRESOURCEW(101), IMAGE_ICON, 64, 64,
                                                 LR_DEFAULTCOLOR));
        }
        if (icon == nullptr) {
            icon = LoadIconW(nullptr, IDI_APPLICATION);
            if (icon != nullptr) {
                auto image = ui::Image::fromHIcon(icon);
                return image;
            }
            return {};
        }
        auto image = ui::Image::fromHIcon(icon);
        DestroyIcon(icon);
        return image;
    }();
    return cached;
}

} // namespace app::brand