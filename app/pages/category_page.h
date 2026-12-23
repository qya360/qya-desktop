#pragma once

#include <functional>
#include <memory>
#include <vector>

#include "app/pages/common/feature_page.h"
#include "category/category_book.h"
#include "desktop/desktop_rules.h"

namespace app {

class FileIconService;

class CategoryPage : public FeaturePage {
public:
    static constexpr float kWidth = 620.0f;
    static constexpr float kHeight = 520.0f;

    CategoryPage();

    void setBook(core::CategoryBook* book);
    void setFiles(std::vector<core::DesktopItem> files);
    void setIconService(FileIconService* icons) { iconService_ = icons; }
    void setDisplayOptions(bool showEmpty, bool showUnclassifiedAsOther, int sortMode);
    void rebuild();

    void setOnPersist(std::function<void()> callback);
    void setOnOpenFile(std::function<void(const std::wstring&)> callback);
    void setOnRevealFile(std::function<void(const std::wstring&)> callback);
    void setOnCopyPath(std::function<void(const std::wstring&)> callback);

private:
    struct CardEntry {
        int categoryIndex = 0;
        ui::Widget* root = nullptr;
    };

    void openNewCategoryPopup();
    void openRenamePopup(int categoryIndex);
    void openFileMenu(int fileIndex, const ui::Point& pagePoint);
    void showCategoryPopup();

    core::CategoryBook* book_ = nullptr;
    FileIconService* iconService_ = nullptr;
    std::vector<core::DesktopItem> files_;
    ui::Button* addButton_ = nullptr;
    ui::ScrollArea* scroll_ = nullptr;
    ui::Widget* list_ = nullptr;
    ui::ContextMenu* contextMenu_ = nullptr;
    std::vector<CardEntry> cards_;

    ui::platform::PopupHost categoryPopup_;
    std::unique_ptr<ui::Page> categoryPopupPage_;
    int pendingFileIndex_ = -1;
    bool showEmptyCategories_ = false;
    bool showUnclassifiedAsOther_ = false;
    int sortMode_ = 0;
    bool otherFolded_ = false;

    std::function<void()> onPersist_;
    std::function<void(const std::wstring&)> onOpenFile_;
    std::function<void(const std::wstring&)> onRevealFile_;
    std::function<void(const std::wstring&)> onCopyPath_;
};

} // namespace app