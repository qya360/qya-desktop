#include "app/pages/category_page.h"

#include <windows.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

#include "app/services/file_icon_service.h"

namespace app {

using namespace ui;

namespace {

const wchar_t* const kIconChevronUp = L"M6 15 L12 9 L18 15";
const wchar_t* const kIconChevronDown = L"M6 9 L12 15 L18 9";
const wchar_t* const kIconLockClosed = L"M7 10 V7 a5 5 0 0 1 10 0 v3 M5 10 h14 v10 H5 z";
const wchar_t* const kIconLockOpen = L"M7 10 V7 a5 5 0 0 1 9 -3 M5 10 h14 v10 H5 z";
const wchar_t* const kIconMenu = L"M4 7 h16 M4 12 h16 M4 17 h16";

class FileTileButton : public Button {
public:
    explicit FileTileButton(std::wstring text) : Button(std::move(text), Kind::Ghost)
    {
        setIconGap(0.0f);
        setTextSize(16.0f);
    }

    std::function<void()> onActivate;
    std::function<void(const Point&)> onContext;

    void onDoubleClick(Event& event) override
    {
        event.handled = true;
        if (onActivate) {
            onActivate();
        }
    }

    void onMouseDown(Event& event) override
    {
        if (event.button == MouseButton::Right) {
            event.handled = true;
            if (onContext) {
                onContext(Point{ event.x, event.y });
            }
            return;
        }
        Button::onMouseDown(event);
    }
};

class EditableTitleLabel : public Label {
public:
    explicit EditableTitleLabel(std::wstring text) : Label(std::move(text), TextType::Body) {}

    std::function<void()> onTitleDoubleClick;

    void onDoubleClick(Event& event) override
    {
        event.handled = true;
        if (onTitleDoubleClick) {
            onTitleDoubleClick();
        }
    }
};

// Children of a card root:
// [0] Card background, [1] title, [2] count, [3] fold, [4] lock, [5] menu,
// [6.. ] alternating tile button and file name label.
class CardInnerLayout : public Layout {
public:
    CardInnerLayout(int fileCount, bool folded) : fileCount_(fileCount), folded_(folded) {}

    void apply(Widget& host) const override
    {
        const auto& kids = host.children();
        if (kids.size() < 6) {
            return;
        }
        const float w = host.width();
        const float h = host.height();
        kids[0]->setBounds(Rect{ 0.0f, 0.0f, w, h });
        kids[1]->setBounds(Rect{ 14.0f, 0.0f, 132.0f, 32.0f });
        kids[2]->setBounds(Rect{ 148.0f, 0.0f, 150.0f, 32.0f });
        kids[3]->setBounds(Rect{ w - 86.0f, 0.0f, 28.0f, 32.0f });
        kids[4]->setBounds(Rect{ w - 58.0f, 0.0f, 28.0f, 32.0f });
        kids[5]->setBounds(Rect{ w - 30.0f, 0.0f, 28.0f, 32.0f });
        if (folded_) {
            return;
        }
        const float colWidth = (w - 44.0f) / 5.0f;
        for (int k = 0; k < fileCount_; ++k) {
            const std::size_t tileIndex = static_cast<std::size_t>(6 + k * 2);
            if (tileIndex + 1 >= kids.size()) {
                break;
            }
            const int col = k % 5;
            const int row = k / 5;
            const float colX = 22.0f + static_cast<float>(col) * colWidth;
            const float y = 32.0f + 12.0f + static_cast<float>(row) * 66.0f;
            kids[tileIndex]->setBounds(Rect{ colX + (colWidth - 40.0f) * 0.5f, y, 40.0f, 40.0f });
            kids[tileIndex + 1]->setBounds(Rect{ colX, y + 42.0f, colWidth, 18.0f });
        }
    }

    Size measure(const Widget&) const override
    {
        if (folded_) {
            return Size{ 0.0f, 32.0f };
        }
        const int rows = (fileCount_ + 4) / 5;
        return Size{ 0.0f, 32.0f + 16.0f + static_cast<float>(rows) * 66.0f + 12.0f };
    }

private:
    int fileCount_ = 0;
    bool folded_ = false;
};

class CategoryCardsLayout : public Layout {
public:
    void apply(Widget& host) const override
    {
        float y = 0.0f;
        const float w = host.width();
        for (const auto& child : host.children()) {
            if (!child->visible()) {
                continue;
            }
            const float h = child->preferredSize().height;
            child->setBounds(Rect{ 0.0f, y, w, h });
            y += h + 12.0f;
        }
    }

    Size measure(const Widget& host) const override
    {
        float y = 0.0f;
        for (const auto& child : host.children()) {
            if (!child->visible()) {
                continue;
            }
            y += child->preferredSize().height + 12.0f;
        }
        return Size{ host.width(), std::max(0.0f, y - 12.0f) };
    }
};

class NewCategoryPopup : public Page {
public:
    using Confirm = std::function<void(const std::wstring&, std::uint32_t)>;

    NewCategoryPopup(Confirm onConfirm, std::function<void()> onCancel)
        : onConfirm_(std::move(onConfirm)), onCancel_(std::move(onCancel))
    {
        setLayout(std::make_unique<PopupLayout>());
        title_ = add<Label>(L"新建分类", Label::TextType::Heading);
        title_->setFontSize(14.0f);
        title_->setHitTransparent(true); // drag handle for the dialog
        nameInput_ = add<Input>();
        nameInput_->setPlaceholder(L"分类名称");
        for (int i = 0; i < 9; ++i) {
            checks_[i] = add<Checkbox>(core::fileKindLabel(static_cast<core::FileKind>(i)), i == 1 || i == 3);
        }
        cancel_ = add<Button>(L"取消", Button::Kind::Default);
        cancel_->setOnClicked([this] {
            if (onCancel_) {
                onCancel_();
            }
        });
        confirm_ = add<Button>(L"创建", Button::Kind::Primary);
        confirm_->setOnClicked([this] {
            const std::wstring name = nameInput_->text();
            if (name.empty()) {
                return;
            }
            std::uint32_t mask = 0;
            for (int i = 0; i < 9; ++i) {
                if (checks_[i]->checked()) {
                    mask |= core::kindBit(static_cast<core::FileKind>(i));
                }
            }
            if (mask == 0) {
                return;
            }
            if (onConfirm_) {
                onConfirm_(name, mask);
            }
        });
    }

    Size preferredSize() const override
    {
        return Size{ 320.0f, 356.0f };
    }

private:
    class PopupLayout : public Layout {
    public:
        void apply(Widget& host) const override
        {
            const auto& kids = host.children();
            if (kids.size() != 13) {
                return;
            }
            kids[0]->setBounds(Rect{ 18.0f, 14.0f, 200.0f, 24.0f });
            kids[1]->setBounds(Rect{ 18.0f, 44.0f, 284.0f, 32.0f });
            for (int i = 0; i < 9; ++i) {
                const int col = i % 3;
                const int row = i / 3;
                kids[2 + i]->setBounds(Rect{ 18.0f + static_cast<float>(col) * 96.0f,
                                             86.0f + static_cast<float>(row) * 30.0f, 92.0f, 26.0f });
            }
            kids[11]->setBounds(Rect{ 160.0f, 304.0f, 64.0f, 32.0f });
            kids[12]->setBounds(Rect{ 234.0f, 304.0f, 68.0f, 32.0f });
        }
        Size measure(const Widget&) const override { return Size{ 320.0f, 356.0f }; }
    };

    Label* title_ = nullptr;
    Input* nameInput_ = nullptr;
    Checkbox* checks_[9] = {};
    Button* cancel_ = nullptr;
    Button* confirm_ = nullptr;
    Confirm onConfirm_;
    std::function<void()> onCancel_;
};

class RenamePopup : public Page {
public:
    RenamePopup(const std::wstring& initial, std::function<void(const std::wstring&)> onConfirm,
                std::function<void()> onCancel)
        : onConfirm_(std::move(onConfirm)), onCancel_(std::move(onCancel))
    {
        setLayout(std::make_unique<PopupLayout>());
        title_ = add<Label>(L"重命名分类", Label::TextType::Heading);
        title_->setFontSize(14.0f);
        title_->setHitTransparent(true); // drag handle for the dialog
        input_ = add<Input>(initial);
        input_->setMaxLength(24);
        cancel_ = add<Button>(L"取消", Button::Kind::Default);
        cancel_->setOnClicked([this] {
            if (onCancel_) {
                onCancel_();
            }
        });
        confirm_ = add<Button>(L"确定", Button::Kind::Primary);
        confirm_->setOnClicked([this] {
            const std::wstring value = input_->text();
            if (value.empty()) {
                return;
            }
            if (onConfirm_) {
                onConfirm_(value);
            }
        });
        input_->setOnSubmit([this](const std::wstring& value) {
            if (!value.empty() && onConfirm_) {
                onConfirm_(value);
            }
        });
    }

    Size preferredSize() const override { return Size{ 300.0f, 146.0f }; }

private:
    class PopupLayout : public Layout {
    public:
        void apply(Widget& host) const override
        {
            const auto& kids = host.children();
            if (kids.size() != 4) {
                return;
            }
            kids[0]->setBounds(Rect{ 18.0f, 14.0f, 200.0f, 24.0f });
            kids[1]->setBounds(Rect{ 18.0f, 42.0f, 264.0f, 32.0f });
            kids[2]->setBounds(Rect{ 140.0f, 96.0f, 64.0f, 32.0f });
            kids[3]->setBounds(Rect{ 214.0f, 96.0f, 68.0f, 32.0f });
        }
        Size measure(const Widget&) const override { return Size{ 300.0f, 146.0f }; }
    };

    Label* title_ = nullptr;
    Input* input_ = nullptr;
    Button* cancel_ = nullptr;
    Button* confirm_ = nullptr;
    std::function<void(const std::wstring&)> onConfirm_;
    std::function<void()> onCancel_;
};

class CategoryPageLayout : public Layout {
public:
    void apply(Widget& host) const override
    {
        const auto& kids = host.children();
        if (kids.size() < 3) {
            return;
        }
        const float w = host.width();
        const float h = host.height();
        kids[0]->setBounds(Rect{ w - 18.0f - 92.0f, 8.0f, 92.0f, 32.0f });
        kids[1]->setBounds(Rect{ 18.0f, 50.0f, std::max(0.0f, w - 28.0f), std::max(0.0f, h - 66.0f) });
        kids[2]->setBounds(Rect{ 0.0f, 0.0f, 0.0f, 0.0f });
    }
    Size measure(const Widget& host) const override { return Size{ host.width(), host.height() }; }
};

} // namespace

CategoryPage::CategoryPage() : FeaturePage(L"分类管理")
{
    body()->setLayout(std::make_unique<CategoryPageLayout>());

    addButton_ = body()->add<Button>(L"+ 新建分类", Button::Kind::Ghost);
    addButton_->setTextSize(12.0f);
    addButton_->setOnClicked([this] { openNewCategoryPopup(); });

    scroll_ = body()->add<ScrollArea>();
    list_ = scroll_->setContent(std::make_unique<Widget>());
    list_->setLayout(std::make_unique<CategoryCardsLayout>());

    contextMenu_ = body()->add<ContextMenu>();
    contextMenu_->setItems({ { L"打开", L"open" }, { L"打开所在文件夹", L"reveal" }, { L"复制路径", L"copy" } });
    contextMenu_->setOnSelect([this](const std::wstring& key) {
        if (pendingFileIndex_ < 0 || pendingFileIndex_ >= static_cast<int>(files_.size())) {
            return;
        }
        const std::wstring& path = files_[static_cast<std::size_t>(pendingFileIndex_)].path;
        if (key == L"open" && onOpenFile_) {
            onOpenFile_(path);
        } else if (key == L"reveal" && onRevealFile_) {
            onRevealFile_(path);
        } else if (key == L"copy" && onCopyPath_) {
            onCopyPath_(path);
        }
    });
}

void CategoryPage::setBook(core::CategoryBook* book)
{
    book_ = book;
    rebuild();
}

void CategoryPage::setFiles(std::vector<core::DesktopItem> files)
{
    files_ = std::move(files);
    rebuild();
}

void CategoryPage::setOnPersist(std::function<void()> callback)
{
    onPersist_ = std::move(callback);
}

void CategoryPage::setOnOpenFile(std::function<void(const std::wstring&)> callback)
{
    onOpenFile_ = std::move(callback);
}

void CategoryPage::setOnRevealFile(std::function<void(const std::wstring&)> callback)
{
    onRevealFile_ = std::move(callback);
}

void CategoryPage::setOnCopyPath(std::function<void(const std::wstring&)> callback)
{
    onCopyPath_ = std::move(callback);
}

void CategoryPage::setDisplayOptions(bool showEmpty, bool showUnclassifiedAsOther, int sortMode)
{
    const int clampedSort = std::clamp(sortMode, 0, 2);
    if (showEmptyCategories_ == showEmpty && showUnclassifiedAsOther_ == showUnclassifiedAsOther &&
        sortMode_ == clampedSort) {
        return;
    }
    showEmptyCategories_ = showEmpty;
    showUnclassifiedAsOther_ = showUnclassifiedAsOther;
    sortMode_ = clampedSort;
    rebuild();
}

void CategoryPage::rebuild()
{
    list_->clearChildren();
    cards_.clear();
    if (book_ == nullptr) {
        return;
    }

    struct CardSpec {
        int categoryIndex = -1; // -1 for the synthetic unclassified card
        std::wstring name;
        bool locked = false;
        bool folded = false;
        std::vector<int> fileIndices;
        int originalOrder = 0;
    };

    auto buildCard = [this](const CardSpec& spec) {
        const bool isOther = spec.categoryIndex < 0;
        const int i = spec.categoryIndex;
        Widget* root = list_->add<Widget>();
        root->add<Card>();

        auto* title = root->add<EditableTitleLabel>(spec.name);
        title->setFontSize(13.0f);
        title->setColor(theme::tokens().textPrimary);
        if (!isOther) {
            title->onTitleDoubleClick = [this, i] { openRenamePopup(i); };
        }

        auto* count = root->add<Label>(
            std::to_wstring(spec.fileIndices.size()) + L" 个" + (spec.locked ? L" · 已锁定" : L""),
            Label::TextType::Caption);
        count->setFontSize(11.0f);
        count->setHitTransparent(true);

        auto* fold = root->add<IconButton>(spec.folded ? kIconChevronDown : kIconChevronUp, Button::Kind::Ghost);
        fold->setIconSize(13.0f);
        if (isOther) {
            fold->setOnClicked([this] {
                otherFolded_ = !otherFolded_;
                rebuild();
            });
        } else {
            fold->setOnClicked([this, i] {
                if (book_ != nullptr && book_->toggleFolded(i)) {
                    if (onPersist_) {
                        onPersist_();
                    }
                    rebuild();
                }
            });
        }

        auto* lock = root->add<IconButton>(spec.locked ? kIconLockClosed : kIconLockOpen, Button::Kind::Ghost);
        lock->setIconSize(14.0f);
        if (isOther) {
            lock->setVisible(false);
        } else {
            lock->setOnClicked([this, i] {
                if (book_ != nullptr && book_->toggleLocked(i)) {
                    if (onPersist_) {
                        onPersist_();
                    }
                    rebuild();
                }
            });
        }

        auto* menu = root->add<Menu>(kIconMenu,
                                     std::vector<Menu::Item>{ { L"重命名", L"rename" }, { L"删除分类", L"remove" } });
        menu->setTriggerIconSize(13.0f);
        if (isOther) {
            menu->setVisible(false);
        } else {
            menu->setOnSelect([this, i](const std::wstring& key) {
                if (book_ == nullptr) {
                    return;
                }
                if (key == L"rename") {
                    openRenamePopup(i);
                } else if (key == L"remove") {
                    const auto& cats = book_->categories();
                    if (i >= 0 && i < static_cast<int>(cats.size()) && cats[static_cast<std::size_t>(i)].locked) {
                        return;
                    }
                    if (book_->removeCategory(i)) {
                        if (onPersist_) {
                            onPersist_();
                        }
                        rebuild();
                    }
                }
            });
        }

        if (!spec.folded) {
            for (int fileIndex : spec.fileIndices) {
                const core::DesktopItem& file = files_[static_cast<std::size_t>(fileIndex)];
                const std::wstring glyph = file.name.empty() ? L"?" : file.name.substr(0, 1);
                auto* tile = root->add<FileTileButton>(L"");
                tile->setIconGap(0.0f);
                tile->setIconSize(32.0f);
                std::shared_ptr<const Image> icon;
                if (iconService_ != nullptr) {
                    icon = iconService_->get(file.path, file.isDirectory, 32);
                }
                if (icon) {
                    tile->setImage(icon);
                } else {
                    tile->setText(glyph);
                    tile->setTextSize(16.0f);
                }
                tile->setOnClicked([this, fileIndex] {
                    pendingFileIndex_ = fileIndex;
                });
                tile->onActivate = [this, fileIndex] {
                    if (onOpenFile_ && fileIndex >= 0 && fileIndex < static_cast<int>(files_.size())) {
                        onOpenFile_(files_[static_cast<std::size_t>(fileIndex)].path);
                    }
                };
                tile->onContext = [this, tile, fileIndex](const Point& local) {
                    pendingFileIndex_ = fileIndex;
                    const Rect tileAbs = tile->absoluteBounds();
                    Page::ScreenAnchor anchor{};
                    if (locateOnScreen(Rect{ tileAbs.x + local.x, tileAbs.y + local.y, 1.0f, 1.0f }, anchor)) {
                        contextMenu_->openAtScreen(anchor.rect, anchor.scale);
                    }
                };
                auto* name = root->add<Label>(file.name, Label::TextType::Caption);
                name->setFontSize(10.0f);
                name->setTextAlign(TextAlign::Center);
                name->setEllipsis(true);
                name->setHitTransparent(true);
            }
        }

        root->setLayout(std::make_unique<CardInnerLayout>(spec.folded ? 0 : static_cast<int>(spec.fileIndices.size()),
                                                          spec.folded));
        cards_.push_back(CardEntry{ i, root });
    };

    std::vector<CardSpec> specs;
    const auto& categories = book_->categories();
    for (int i = 0; i < static_cast<int>(categories.size()); ++i) {
        const core::Category& category = categories[static_cast<std::size_t>(i)];
        CardSpec spec;
        spec.categoryIndex = i;
        spec.name = category.name;
        spec.locked = category.locked;
        spec.folded = category.folded;
        spec.fileIndices = book_->fileIndices(i, files_);
        spec.originalOrder = i;
        if (spec.fileIndices.empty() && !showEmptyCategories_) {
            continue;
        }
        specs.push_back(std::move(spec));
    }

    if (showUnclassifiedAsOther_) {
        CardSpec other;
        other.categoryIndex = -1;
        other.name = L"其他";
        other.folded = otherFolded_;
        other.fileIndices = book_->unclassifiedFileIndices(files_);
        other.originalOrder = static_cast<int>(categories.size());
        if (!other.fileIndices.empty() || showEmptyCategories_) {
            specs.push_back(std::move(other));
        }
    }

    auto compareName = [](const CardSpec& a, const CardSpec& b) {
        const int cmp = CompareStringEx(L"zh-CN", NORM_IGNORECASE, a.name.c_str(), static_cast<int>(a.name.size()),
                                        b.name.c_str(), static_cast<int>(b.name.size()), nullptr, nullptr, 0);
        if (cmp == CSTR_LESS_THAN) {
            return -1;
        }
        if (cmp == CSTR_GREATER_THAN) {
            return 1;
        }
        return 0;
    };

    if (sortMode_ == 1) {
        std::stable_sort(specs.begin(), specs.end(), [&compareName](const CardSpec& a, const CardSpec& b) {
            const int cmp = compareName(a, b);
            if (cmp != 0) {
                return cmp < 0;
            }
            return a.originalOrder < b.originalOrder;
        });
    } else if (sortMode_ == 2) {
        std::stable_sort(specs.begin(), specs.end(), [](const CardSpec& a, const CardSpec& b) {
            if (a.fileIndices.size() != b.fileIndices.size()) {
                return a.fileIndices.size() > b.fileIndices.size();
            }
            return a.originalOrder < b.originalOrder;
        });
    }

    for (const CardSpec& spec : specs) {
        buildCard(spec);
    }
    list_->applyLayout();
    scroll_->applyLayout();
    if (scroll_->content() != nullptr) {
        scroll_->scrollToTop();
    }
}

void CategoryPage::showCategoryPopup()
{
    if (categoryPopupPage_ == nullptr) {
        return;
    }
    const Rect buttonRect = addButton_->absoluteBounds();
    Page::ScreenAnchor anchor{};
    if (!locateOnScreen(buttonRect, anchor)) {
        return;
    }
    categoryPopup_.open(categoryPopupPage_.get(), anchor.rect, anchor.scale, platform::PopupHost::HorizontalAlign::End, 6.0f,
                        true);
}

void CategoryPage::openNewCategoryPopup()
{
    auto page = std::make_unique<NewCategoryPopup>(
        [this](const std::wstring& name, std::uint32_t mask) {
            if (book_ != nullptr && book_->addCategory(name, mask)) {
                if (onPersist_) {
                    onPersist_();
                }
                rebuild();
            }
            categoryPopup_.close();
        },
        [this] { categoryPopup_.close(); });
    categoryPopupPage_ = std::move(page);
    showCategoryPopup();
}

void CategoryPage::openRenamePopup(int categoryIndex)
{
    if (book_ == nullptr || categoryIndex < 0 ||
        categoryIndex >= static_cast<int>(book_->categories().size())) {
        return;
    }
    const core::Category& category = book_->categories()[static_cast<std::size_t>(categoryIndex)];
    if (category.locked) {
        return;
    }
    auto page = std::make_unique<RenamePopup>(
        category.name,
        [this, categoryIndex](const std::wstring& name) {
            if (book_ != nullptr && book_->renameCategory(categoryIndex, name)) {
                if (onPersist_) {
                    onPersist_();
                }
                rebuild();
            }
            categoryPopup_.close();
        },
        [this] { categoryPopup_.close(); });
    categoryPopupPage_ = std::move(page);
    showCategoryPopup();
}

void CategoryPage::openFileMenu(int fileIndex, const Point& pagePoint)
{
    pendingFileIndex_ = fileIndex;
    Page::ScreenAnchor anchor{};
    if (locateOnScreen(Rect{ pagePoint.x, pagePoint.y, 1.0f, 1.0f }, anchor)) {
        contextMenu_->openAtScreen(anchor.rect, anchor.scale);
    }
}

} // namespace app