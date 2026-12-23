#include "app/services/file_icon_service.h"

#include <windows.h>

#include "shell/shell_icons.h"

namespace app {

void FileIconService::clear()
{
    lru_.clear();
    index_.clear();
}

std::shared_ptr<const ui::Image> FileIconService::get(const std::wstring& path, bool isDirectory, int sizePx)
{
    const int bucket = infra::shellIconBucket(sizePx);
    const std::wstring key = std::to_wstring(bucket) + L"|" + (isDirectory ? L"D|" : L"F|") + path;

    auto found = index_.find(key);
    if (found != index_.end()) {
        lru_.splice(lru_.begin(), lru_, found->second);
        return found->second->image;
    }

    void* hicon = infra::extractShellIcon(path, isDirectory, bucket);
    std::shared_ptr<const ui::Image> image;
    if (hicon != nullptr) {
        image = ui::Image::fromHIcon(hicon);
        DestroyIcon(static_cast<HICON>(hicon));
    }

    lru_.push_front(Entry{ key, image });
    index_[key] = lru_.begin();
    while (lru_.size() > kMaxCachedIcons) {
        index_.erase(lru_.back().key);
        lru_.pop_back();
    }
    return image;
}

} // namespace app