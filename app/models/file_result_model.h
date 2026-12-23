#pragma once

#include <string>
#include <vector>

#include "search/file_entry.h"
#include "qya/ui/ui.h"

namespace app {

class FileIconService;

// ItemModel adapter for file search results: four columns
// (name, path, size, modified time). Owns the rows it presents.
class FileResultModel : public ui::ItemModel {
public:
    static constexpr int kColumnCount = 4;

    void setFiles(std::vector<core::FileEntry> files);
    void appendFiles(std::vector<core::FileEntry> files);
    void clear();
    void setIconService(FileIconService* service) { iconService_ = service; }
    void setHighlightLiterals(std::vector<std::wstring> literals);
    const core::FileEntry* fileAt(int row) const;

    int rowCount() const override;
    int columnCount() const override { return kColumnCount; }
    std::wstring data(int row, int column, ui::ItemRole role) const override;
    std::shared_ptr<const ui::Image> image(int row, int column, float sizePx) const override;
    std::vector<ui::TextRange> highlightRanges(int row, int column) const override;

    static std::wstring formatSize(const core::FileEntry& entry);
    static std::wstring formatModified(long long modifiedSinceEpoch);

private:
    unsigned long long resolveSize(int row, const core::FileEntry& entry) const;

    std::vector<core::FileEntry> files_;
    mutable std::vector<unsigned long long> resolvedSizes_;
    std::vector<std::wstring> highlightLiterals_;
    FileIconService* iconService_ = nullptr;
};

} // namespace app