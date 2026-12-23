#pragma once

#include <list>
#include <memory>
#include <string>
#include <unordered_map>

#include "qya/ui/ui.h"

namespace app {

// Resolves the real Windows Shell icon for a file/folder path and keeps a bounded
// LRU of converted bitmaps. Every file and folder goes through the same path-based
// Shell query; list / small / large views only differ in which system size bucket
// they request.
class FileIconService {
public:
    static constexpr std::size_t kMaxCachedIcons = 256;

    std::shared_ptr<const ui::Image> get(const std::wstring& path, bool isDirectory, int sizePx);
    void clear();

private:
    struct Entry {
        std::wstring key;
        std::shared_ptr<const ui::Image> image;
    };

    std::list<Entry> lru_; // most recently used at the front
    std::unordered_map<std::wstring, std::list<Entry>::iterator> index_;
};

} // namespace app