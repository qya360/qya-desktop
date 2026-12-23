#include "app/pages/file_search_page.h"

#include "search/search_query.h"
#include "win32/clipboard_text.h"

#include <algorithm>
#include <cwctype>
#include <memory>
#include <string>
#include <utility>

namespace app {

using namespace ui;

class FileSearchPage::SuggestionModel : public ui::ItemModel {
public:
    void setItems(std::vector<std::wstring> items) { items_ = std::move(items); }
    const std::wstring& itemAt(int row) const
    {
        static const std::wstring empty;
        if (row < 0 || row >= static_cast<int>(items_.size())) {
            return empty;
        }
        return items_[static_cast<std::size_t>(row)];
    }
    int rowCount() const override { return static_cast<int>(items_.size()); }
    std::wstring data(int row, int, ui::ItemRole) const override { return itemAt(row); }

private:
    std::vector<std::wstring> items_;
};

namespace {

constexpr int kMaxServiceRestarts = 3;

const wchar_t* const kCategoryNames[8] = { L"全部", L"文档", L"图片", L"压缩包", L"视频", L"音频", L"文件夹", L"其他" };

std::wstring formatCount(std::uint64_t value)
{
    std::wstring digits = std::to_wstring(value);
    std::wstring out;
    out.reserve(digits.size() + digits.size() / 3);
    const std::size_t lead = digits.size() % 3 == 0 ? 3 : digits.size() % 3;
    for (std::size_t i = 0; i < digits.size(); ++i) {
        if (i == lead || (i > lead && (i - lead) % 3 == 0)) {
            out.push_back(L',');
        }
        out.push_back(digits[i]);
    }
    return out;
}

class FileSearchLayout : public Layout {
public:
    FileSearchLayout(SearchBox* search, NavList* categories, Divider* divider, Segmented* views,
                     Widget* viewHost, Label* status, Label* elapsed, Card* scopeCard, Label* scopeLabel,
                     IconButton* scopeClear)
        : search_(search), categories_(categories), divider_(divider), views_(views), viewHost_(viewHost),
          status_(status), elapsed_(elapsed), scopeCard_(scopeCard), scopeLabel_(scopeLabel),
          scopeClear_(scopeClear)
    {
    }

    void apply(Widget& host) const override
    {
        const float w = host.width();
        const float h = host.height();
        search_->setBounds(Rect{ 20.0f, 14.0f, w - 40.0f, 36.0f });
        const bool hasScope = scopeCard_ != nullptr && scopeCard_->visible();
        float contentTop = 64.0f;
        if (hasScope) {
            const float cardWidth = std::min(420.0f, std::max(120.0f, w - 40.0f));
            scopeCard_->setBounds(Rect{ 20.0f, 54.0f, cardWidth, 26.0f });
            if (scopeLabel_ != nullptr) {
                scopeLabel_->setBounds(Rect{ 10.0f, 0.0f, cardWidth - 38.0f, 26.0f });
            }
            if (scopeClear_ != nullptr) {
                scopeClear_->setBounds(Rect{ cardWidth - 28.0f, 3.0f, 20.0f, 20.0f });
            }
            contentTop = 86.0f;
        }
        categories_->setBounds(Rect{ 20.0f, contentTop, 150.0f, std::max(0.0f, h - contentTop - 42.0f) });
        divider_->setBounds(Rect{ 180.0f, contentTop, 1.0f, std::max(0.0f, h - contentTop - 40.0f) });
        views_->setBounds(Rect{ w - 270.0f, contentTop, 250.0f, 32.0f });
        viewHost_->setBounds(Rect{ 196.0f, contentTop + 42.0f, std::max(0.0f, w - 216.0f),
                                   std::max(0.0f, h - (contentTop + 42.0f) - 44.0f) });
        status_->setBounds(Rect{ 20.0f, h - 34.0f, 360.0f, 24.0f });
        elapsed_->setBounds(Rect{ w - 220.0f, h - 34.0f, 200.0f, 24.0f });
    }

    Size measure(const Widget& host) const override { return Size{ host.width(), host.height() }; }

private:
    SearchBox* search_ = nullptr;
    NavList* categories_ = nullptr;
    Divider* divider_ = nullptr;
    Segmented* views_ = nullptr;
    Widget* viewHost_ = nullptr;
    Label* status_ = nullptr;
    Label* elapsed_ = nullptr;
    Card* scopeCard_ = nullptr;
    Label* scopeLabel_ = nullptr;
    IconButton* scopeClear_ = nullptr;
};

} // namespace

FileSearchPage::FileSearchPage() : FeaturePage(L"文件搜索")
{
    suggestionModel_ = std::make_unique<SuggestionModel>();
    searchBox_ = body()->add<SearchBox>(L"搜索文件：空格多关键词，支持 * ?、ext:、size:、date:");
    searchBox_->setOnChanged([this](const std::wstring&) {
        if (searchBox_->inputFocused()) {
            showSuggestions();
        }
        // Coalesce keystrokes so a 2M-entry index is not scanned on every character.
        searchDebounce_.start(120, [this] {
            searchDebounce_.stop();
            runFilter();
        });
    });
    searchBox_->setOnFocusChanged([this](bool focused) {
        if (focused) {
            suggestionHideTimer_.stop();
            if (suppressFocusSuggestions_) {
                suppressFocusSuggestions_ = false;
                return;
            }
            showSuggestions();
        } else {
            suggestionHideTimer_.start(160, [this] {
                suggestionHideTimer_.stop();
                if (searchBox_ != nullptr && !searchBox_->inputFocused()) {
                    hideSuggestions();
                }
            });
        }
    });
    searchBox_->setOnSearch([this](const std::wstring&) {
        searchDebounce_.stop();
        if (suggestionPanel_ != nullptr && suggestionPanel_->visible() && suggestionList_ != nullptr &&
            suggestionList_->selectedIndex() >= 0) {
            applySuggestion(suggestionList_->selectedIndex());
            return;
        }
        commitHistory(searchBox_->text());
        hideSuggestions();
        updateSearchHighlight();
        requestSearchNow();
    });

    std::vector<NavItem> categoryItems;
    categoryItems.reserve(8);
    for (const wchar_t* name : kCategoryNames) {
        categoryItems.push_back(NavItem{ name, L"" });
    }
    categoryList_ = body()->add<NavList>(categoryItems);
    categoryList_->setSelectedIndex(0);
    categoryList_->setOnChanged([this](int index) {
        categoryIndex_ = index;
        hideSuggestions();
        searchDebounce_.stop();
        if (hasIndex_ && !indexing_ && !serviceFailed_) {
            requestSearchNow();
        } else {
            updateStatus();
        }
    });

    divider_ = body()->add<Divider>(Divider::Orientation::Vertical);

    viewSegment_ = body()->add<Segmented>(std::vector<std::wstring>{ L"列表", L"小图标", L"大图标" });
    viewSegment_->setSelectedIndex(0);
    viewSegment_->setOnChanged([this](int index) { setViewMode(index); });

    viewHost_ = body()->add<Widget>();
    auto stack = std::make_unique<StackLayout>(0);
    viewStack_ = stack.get();
    viewHost_->setLayout(std::move(stack));

    table_ = viewHost_->add<VirtualTable>(&model_);
    table_->setColumns({ { L"名称", 200.0f }, { L"路径", 0.0f }, { L"大小", 96.0f }, { L"修改时间", 130.0f } });
    table_->setOnActivated([this](int row) {
        const core::FileEntry* entry = model_.fileAt(row);
        if (entry != nullptr) {
            commitHistory(searchBox_->text());
            if (onOpenFile_) {
                onOpenFile_(entry->path);
            }
        }
    });
    table_->setOnReveal([this](int row) {
        const core::FileEntry* entry = model_.fileAt(row);
        if (entry != nullptr) {
            commitHistory(searchBox_->text());
            if (entry->isDirectory) {
                if (onOpenFile_) {
                    onOpenFile_(entry->path);
                }
            } else if (onRevealFile_) {
                onRevealFile_(entry->path);
            }
        }
    });
    table_->setOnCellHover([this](int sourceRow, int column, const Rect& cell) {
        if (column != 1 || sourceRow < 0 || viewMode_ != 0) {
            hidePathTooltip();
            return;
        }
        const std::wstring path = model_.data(sourceRow, column, ItemRole::Display);
        if (path.empty()) {
            hidePathTooltip();
            return;
        }
        const Rect tableAbs = table_->absoluteBounds();
        const Rect bodyAbs = body()->absoluteBounds();
        const float originX = tableAbs.x - bodyAbs.x;
        const float originY = tableAbs.y - bodyAbs.y;
        if (cell.y + cell.height < 0.0f || cell.y > table_->height()) {
            hidePathTooltip();
            return;
        }
        pathTooltip_->setMaxWidth(std::min(480.0f, std::max(160.0f, body()->width() - 16.0f)));
        pathTooltip_->setText(path);
        const Size tip = pathTooltip_->preferredSize();
        float x = originX + cell.x + 12.0f;
        x = std::min(x, std::max(8.0f, body()->width() - tip.width - 8.0f));
        x = std::max(8.0f, x);
        float y = originY + cell.y + cell.height + 4.0f;
        if (y + tip.height > body()->height() - 8.0f) {
            y = originY + cell.y - tip.height - 4.0f;
        }
        y = std::max(8.0f, std::min(y, std::max(8.0f, body()->height() - tip.height - 8.0f)));
        pathTooltip_->setBounds(Rect{ x, y, tip.width, tip.height });
        pathTooltip_->setVisible(true);
    });
    table_->setOnNearBottom([this] { requestMore(); });
    table_->setOnContextMenu([this](int row, const Point& point) {
        showContextMenuForRow(row, point, table_);
    });

    smallGrid_ = viewHost_->add<IconGrid>(&model_);
    smallGrid_->setCellSize(76.0f, 68.0f);
    smallGrid_->setIconSide(32.0f);
    smallGrid_->setOnActivated([this](int row) {
        const core::FileEntry* entry = model_.fileAt(row);
        if (entry != nullptr) {
            commitHistory(searchBox_->text());
            if (onOpenFile_) {
                onOpenFile_(entry->path);
            }
        }
    });
    smallGrid_->setOnReveal([this](int row) {
        const core::FileEntry* entry = model_.fileAt(row);
        if (entry != nullptr) {
            commitHistory(searchBox_->text());
            if (entry->isDirectory) {
                if (onOpenFile_) {
                    onOpenFile_(entry->path);
                }
            } else if (onRevealFile_) {
                onRevealFile_(entry->path);
            }
        }
    });
    smallGrid_->setOnNearBottom([this] { requestMore(); });
    smallGrid_->setOnContextMenu([this](int row, const Point& point) {
        showContextMenuForRow(row, point, smallGrid_);
    });

    largeGrid_ = viewHost_->add<IconGrid>(&model_);
    largeGrid_->setCellSize(116.0f, 96.0f);
    largeGrid_->setIconSide(48.0f);
    largeGrid_->setOnActivated([this](int row) {
        const core::FileEntry* entry = model_.fileAt(row);
        if (entry != nullptr) {
            commitHistory(searchBox_->text());
            if (onOpenFile_) {
                onOpenFile_(entry->path);
            }
        }
    });
    largeGrid_->setOnReveal([this](int row) {
        const core::FileEntry* entry = model_.fileAt(row);
        if (entry != nullptr) {
            commitHistory(searchBox_->text());
            if (entry->isDirectory) {
                if (onOpenFile_) {
                    onOpenFile_(entry->path);
                }
            } else if (onRevealFile_) {
                onRevealFile_(entry->path);
            }
        }
    });
    largeGrid_->setOnNearBottom([this] { requestMore(); });
    largeGrid_->setOnContextMenu([this](int row, const Point& point) {
        showContextMenuForRow(row, point, largeGrid_);
    });

    status_ = body()->add<Label>(L"", Label::TextType::Secondary);
    status_->setFontSize(12.0f);
    status_->setHitTransparent(true);

    elapsed_ = body()->add<Label>(L"", Label::TextType::Caption);
    elapsed_->setFontSize(11.0f);
    elapsed_->setTextAlign(TextAlign::Right);
    elapsed_->setHitTransparent(true);

    scopeCard_ = body()->add<Card>();
    scopeCard_->setVisible(false);
    scopeLabel_ = scopeCard_->add<Label>(L"", Label::TextType::Caption);
    scopeLabel_->setFontSize(11.0f);
    scopeLabel_->setHitTransparent(true);
    scopeLabel_->setEllipsis(true);
    scopeClear_ = scopeCard_->add<IconButton>(L"M6 6 L18 18 M18 6 L6 18", Button::Kind::Ghost);
    scopeClear_->setOnClicked([this] { clearScope(); });

    body()->setLayout(std::make_unique<FileSearchLayout>(searchBox_, categoryList_, divider_, viewSegment_,
                                                         viewHost_, status_, elapsed_, scopeCard_, scopeLabel_,
                                                         scopeClear_));
    suggestionPanel_ = body()->add<Tooltip>();
    suggestionPanel_->setVisible(false);
    suggestionList_ = suggestionPanel_->add<VirtualList>(suggestionModel_.get());
    suggestionList_->setOnSelectionChanged([this](int index) {
        if (suggestionDeleteButton_ != nullptr) {
            suggestionDeleteButton_->setEnabled(index >= 0);
        }
        if (!suggestionUpdating_ && index >= 0) {
            applySuggestion(index);
        }
    });
    suggestionHint_ = suggestionPanel_->add<Label>(L"", Label::TextType::Caption);
    suggestionHint_->setFontSize(10.5f);
    suggestionHint_->setHitTransparent(true);
    suggestionHint_->setEllipsis(true);
    suggestionDeleteButton_ = suggestionPanel_->add<Button>(L"删除此条", Button::Kind::Ghost);
    suggestionDeleteButton_->setTextSize(11.0f);
    suggestionDeleteButton_->setEnabled(false);
    suggestionDeleteButton_->setOnClicked([this] {
        suggestionHideTimer_.stop();
        if (suggestionList_ != nullptr && suggestionList_->selectedIndex() >= 0) {
            removeHistory(suggestionList_->selectedIndex());
        }
    });
    suggestionClearButton_ = suggestionPanel_->add<Button>(L"清空历史", Button::Kind::Ghost);
    suggestionClearButton_->setTextSize(11.0f);
    suggestionClearButton_->setOnClicked([this] {
        suggestionHideTimer_.stop();
        history_.clear();
        notifyHistoryChanged();
        hideSuggestions();
        searchBox_->focusInput();
    });

    pathTooltip_ = body()->add<Tooltip>();
    pathTooltip_->setVisible(false);
    contextMenu_ = body()->add<ContextMenu>();
    contextMenu_->setOnSelect([this](const std::wstring& key) {
        if (contextPath_.empty()) {
            return;
        }
        const std::wstring path = contextPath_;
        const bool isDirectory = contextIsDirectory_;
        contextPath_.clear();
        const std::size_t slash = path.find_last_of(L"\\/");
        const std::wstring fileName = slash == std::wstring::npos ? path : path.substr(slash + 1);
        if (key == L"copy-path") {
            infra::setSystemClipboardText(path);
        } else if (key == L"copy-name") {
            infra::setSystemClipboardText(fileName);
        } else if (key == L"open-file" && !isDirectory) {
            if (onOpenFile_) {
                onOpenFile_(path);
            }
        } else if (key == L"reveal-file" && !isDirectory) {
            if (onRevealFile_) {
                onRevealFile_(path);
            }
        } else if (key == L"open-folder" && isDirectory) {
            if (onOpenFile_) {
                onOpenFile_(path);
            }
        } else if (key == L"search-folder" && isDirectory) {
            setScopePath(path);
        } else if (key == L"open-with" && !isDirectory) {
            if (onOpenWith_) {
                onOpenWith_(path);
            }
        } else if (key == L"properties") {
            if (onShowProperties_) {
                onShowProperties_(path);
            }
        }
    });
    body()->applyLayout();
    setViewMode(0);
    updateStatus();
}

FileSearchPage::~FileSearchPage()
{
    pageActive_ = false;
    indexTimer_.stop();
    searchDebounce_.stop();
    suggestionHideTimer_.stop();
    client_.stop();
}

void FileSearchPage::setOnClose(std::function<void()> callback)
{
    onClose_ = callback;
    FeaturePage::setOnClose(std::move(callback));
}

void FileSearchPage::setOnOpenFile(std::function<void(const std::wstring&)> callback)
{
    onOpenFile_ = std::move(callback);
}

void FileSearchPage::setOnRevealFile(std::function<void(const std::wstring&)> callback)
{
    onRevealFile_ = std::move(callback);
}

void FileSearchPage::setOnOpenWith(std::function<void(const std::wstring&)> callback)
{
    onOpenWith_ = std::move(callback);
}

void FileSearchPage::setOnShowProperties(std::function<void(const std::wstring&)> callback)
{
    onShowProperties_ = std::move(callback);
}

void FileSearchPage::setOnHistoryChanged(std::function<void(const std::vector<std::wstring>&)> callback)
{
    onHistoryChanged_ = std::move(callback);
}

void FileSearchPage::setHistoryEnabled(bool enabled)
{
    historyEnabled_ = enabled;
    if (!enabled) {
        hideSuggestions();
    }
}

void FileSearchPage::setSearchHistory(std::vector<std::wstring> history)
{
    history_.clear();
    for (std::wstring& entry : history) {
        if (!entry.empty() && history_.size() < 12) {
            history_.push_back(std::move(entry));
        }
    }
}

void FileSearchPage::refresh()
{
    runFilter();
}

void FileSearchPage::activate()
{
    pageActive_ = true;
    searchBox_->focusInput();
    restartAttempts_ = 0;
    setViewMode(defaultView_);
    startIndexing();
    // focusInput() may run before the view/index reset hides the panel, so surface
    // matching history again once the page is ready.
    if (searchBox_->inputFocused()) {
        showSuggestions();
    }
}

void FileSearchPage::hidePathTooltip()
{
    if (pathTooltip_ != nullptr) {
        pathTooltip_->setVisible(false);
    }
}

void FileSearchPage::showContextMenuForRow(int row, const Point& localPoint, const Widget* source)
{
    if (source == nullptr || contextMenu_ == nullptr) {
        return;
    }
    const core::FileEntry* entry = model_.fileAt(row);
    if (entry == nullptr) {
        return;
    }
    contextPath_ = entry->path;
    contextIsDirectory_ = entry->isDirectory;
    std::vector<ui::CommandItem> items;
    if (entry->isDirectory) {
        items.push_back({ L"打开此目录", L"open-folder" });
        items.push_back({ L"在此目录中搜索", L"search-folder" });
        items.push_back({ L"复制路径", L"copy-path" });
        items.push_back({ L"复制文件名", L"copy-name" });
        items.push_back({ L"属性", L"properties" });
    } else {
        items.push_back({ L"打开", L"open-file" });
        items.push_back({ L"打开所在目录", L"reveal-file" });
        items.push_back({ L"打开方式", L"open-with" });
        items.push_back({ L"复制路径", L"copy-path" });
        items.push_back({ L"复制文件名", L"copy-name" });
        items.push_back({ L"属性", L"properties" });
    }
    contextMenu_->setItems(std::move(items));
    hidePathTooltip();
    const Rect sourceAbs = source->absoluteBounds();
    Page::ScreenAnchor anchor{};
    if (locateOnScreen(Rect{ sourceAbs.x + localPoint.x, sourceAbs.y + localPoint.y, 1.0f, 1.0f }, anchor)) {
        contextMenu_->openAtScreen(anchor.rect, anchor.scale);
    }
}

void FileSearchPage::clearResults()
{
    totalMatches_ = 0;
    appendInFlight_ = false;
    resultExhausted_ = false;
    hidePathTooltip();
    hideSuggestions();
    if (contextMenu_ != nullptr) {
        contextMenu_->close();
    }
    contextPath_.clear();
    model_.clear();
    table_->refresh();
    smallGrid_->setModel(&model_);
    largeGrid_->setModel(&model_);
    smallGrid_->invalidate();
    largeGrid_->invalidate();
}

void FileSearchPage::startIndexing()
{
    indexTimer_.stop();
    searchDebounce_.stop();
    client_.stop();
    indexing_ = true;
    hasIndex_ = false;
    serviceFailed_ = false;
    totalIndexed_ = 0;
    appendInFlight_ = false;
    resultExhausted_ = false;
    activeRequestId_ = 0;
    clearResults();
    elapsed_->setText(L"");
    indexStart_ = std::chrono::steady_clock::now();
    updateStatus();

    std::wstring error;
    if (!client_.start(error)) {
        indexing_ = false;
        serviceFailed_ = true;
        status_->setText(L"搜索服务不可用：" + error);
        status_->setColor(theme::tokens().danger);
        return;
    }
    if (!client_.requestIndex(0, excludeHiddenSystem_ ? 1u : 0u, databasePath_)) {
        client_.stop();
        indexing_ = false;
        serviceFailed_ = true;
        status_->setText(L"搜索服务不可用：无法发送索引请求");
        status_->setColor(theme::tokens().danger);
        return;
    }
    indexTimer_.start(30, [this] { pollEvents(); });
}

void FileSearchPage::pollEvents()
{
    std::vector<FileSearchClient::Event> events;
    client_.takeEvents(events);
    for (FileSearchClient::Event& event : events) {
        switch (event.type) {
        case FileSearchClient::EventType::IndexProgress: {
            // Progress is intentionally not surfaced as a scanned count: the
            // status stays "正在更新数据库…" until IndexReady/SearchResult
            // reports the final total.
            break;
        }
        case FileSearchClient::EventType::IndexReady: {
            const auto elapsed = std::chrono::steady_clock::now() - indexStart_;
            lastIndexMs_ = static_cast<long long>(
                std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
            (void)event.buildMs; // service-side timing is informational; UI elapsed matches the user wait
            indexing_ = false;
            hasIndex_ = true;
            restartAttempts_ = 0;
            totalIndexed_ = static_cast<int>(event.totalEntries);
            elapsed_->setText(L"索引更新耗时 " + std::to_wstring(lastIndexMs_) + L" ms");
            requestSearchNow();
            break;
        }
        case FileSearchClient::EventType::SearchResult: {
            if (event.requestId == activeRequestId_) {
                totalMatches_ = event.totalMatches;
                const bool append = appendInFlight_;
                const bool emptyPage = event.entries.empty();
                appendInFlight_ = false;
                if (append) {
                    model_.appendFiles(std::move(event.entries));
                    table_->refreshPreservingScroll();
                    smallGrid_->notifyRowsChanged();
                    largeGrid_->notifyRowsChanged();
                } else {
                    hidePathTooltip();
                    model_.setFiles(std::move(event.entries));
                    table_->refresh();
                    smallGrid_->setModel(&model_);
                    largeGrid_->setModel(&model_);
                }
                if (model_.rowCount() == 0 || static_cast<std::uint64_t>(model_.rowCount()) >= totalMatches_) {
                    resultExhausted_ = true;
                }
                if (emptyPage) {
                    resultExhausted_ = true;
                }
                updateStatus();
            }
            break;
        }
        case FileSearchClient::EventType::Error: {
            indexTimer_.stop();
            indexing_ = false;
            hasIndex_ = false;
            serviceFailed_ = true;
            client_.stop();
            status_->setText(L"搜索服务错误：" + event.message);
            status_->setColor(theme::tokens().danger);
            return;
        }
        case FileSearchClient::EventType::Disconnected: {
            handleServiceLost();
            return;
        }
        }
    }
}

void FileSearchPage::handleServiceLost()
{
    if (!pageActive_) {
        return;
    }
    indexTimer_.stop();
    client_.stop();
    if (restartAttempts_ >= kMaxServiceRestarts) {
        indexing_ = false;
        hasIndex_ = false;
        serviceFailed_ = true;
        status_->setText(L"搜索服务已停止，请关闭搜索窗口后重试");
        status_->setColor(theme::tokens().danger);
        return;
    }
    ++restartAttempts_;
    // The search service is an isolated helper process: killing it only loses the
    // index, so rebuild in a fresh process while this window stays open.
    startIndexing();
}

void FileSearchPage::requestSearchNow()
{
    if (!hasIndex_ || indexing_ || serviceFailed_ || searchBox_ == nullptr) {
        return;
    }
    appendInFlight_ = false;
    resultExhausted_ = false;
    hidePathTooltip();
    if (contextMenu_ != nullptr) {
        contextMenu_->close();
    }
    contextPath_.clear();
    updateSearchHighlight();
    activeRequestId_ = ++nextRequestId_;
    if (!client_.requestSearch(activeRequestId_, effectiveQuery(), static_cast<std::uint32_t>(categoryIndex_),
                               static_cast<std::uint32_t>(maxResults_), 0)) {
        handleServiceLost();
    }
}

void FileSearchPage::requestMore()
{
    if (!hasIndex_ || indexing_ || serviceFailed_ || searchBox_ == nullptr) {
        return;
    }
    if (appendInFlight_ || resultExhausted_ || totalMatches_ == 0) {
        return;
    }
    const std::size_t loaded = model_.rowCount();
    if (loaded == 0 || static_cast<std::uint64_t>(loaded) >= totalMatches_) {
        resultExhausted_ = true;
        return;
    }
    appendInFlight_ = true;
    hidePathTooltip();
    activeRequestId_ = ++nextRequestId_;
    if (!client_.requestSearch(activeRequestId_, effectiveQuery(), static_cast<std::uint32_t>(categoryIndex_),
                               static_cast<std::uint32_t>(maxResults_),
                               static_cast<std::uint32_t>(loaded))) {
        appendInFlight_ = false;
        handleServiceLost();
    }
}

void FileSearchPage::runFilter()
{
    if (indexing_) {
        updateStatus();
        return;
    }
    if (!hasIndex_ || serviceFailed_) {
        updateStatus();
        return;
    }
    requestSearchNow();
}

void FileSearchPage::setViewMode(int mode)
{
    hidePathTooltip();
    hideSuggestions();
    if (contextMenu_ != nullptr) {
        contextMenu_->close();
    }
    viewMode_ = mode < 0 || mode > 2 ? 0 : mode;
    viewSegment_->setSelectedIndex(viewMode_);
    if (viewStack_ != nullptr) {
        viewStack_->setCurrentIndex(viewMode_);
        viewHost_->applyLayout();
    }
}

void FileSearchPage::updateStatus()
{
    if (serviceFailed_) {
        return;
    }
    if (indexing_) {
        status_->setText(L"正在更新数据库…");
        status_->setColor(theme::tokens().accent);
        return;
    }
    status_->setColor(theme::tokens().textSecondary);
    if (!hasIndex_) {
        status_->setText(L"尚未更新数据库");
        return;
    }
    if (totalMatches_ == 0 && (!searchBox_->text().empty() || !scopePath_.empty())) {
        status_->setText(L"未找到匹配文件");
        return;
    }
    status_->setText(L"共 " + formatCount(totalMatches_) + L" 个文件");
}

std::wstring FileSearchPage::effectiveQuery() const
{
    std::wstring query = searchBox_ != nullptr ? searchBox_->text() : std::wstring();
    if (!scopePath_.empty()) {
        if (!query.empty()) {
            query.push_back(L' ');
        }
        query += L"path:\"";
        query += scopePath_;
        query.push_back(L'"');
    }
    return query;
}

void FileSearchPage::updateSearchHighlight()
{
    const core::SearchQuery parsed = core::parseSearchQuery(effectiveQuery());
    model_.setHighlightLiterals(core::queryHighlightLiterals(parsed));
}

void FileSearchPage::setScopePath(const std::wstring& path)
{
    if (path.empty()) {
        return;
    }
    scopePath_ = path;
    updateScopeBar();
    hideSuggestions();
    searchDebounce_.stop();
    if (hasIndex_ && !indexing_ && !serviceFailed_) {
        requestSearchNow();
    } else {
        updateStatus();
    }
    searchBox_->focusInput();
}

void FileSearchPage::clearScope()
{
    if (scopePath_.empty()) {
        return;
    }
    scopePath_.clear();
    updateScopeBar();
    searchDebounce_.stop();
    if (hasIndex_ && !indexing_ && !serviceFailed_) {
        requestSearchNow();
    } else {
        updateStatus();
    }
}

void FileSearchPage::updateScopeBar()
{
    if (scopeCard_ == nullptr) {
        return;
    }
    scopeCard_->setVisible(!scopePath_.empty());
    if (scopeLabel_ != nullptr && !scopePath_.empty()) {
        scopeLabel_->setText(L"搜索范围：" + scopePath_);
    }
    body()->applyLayout();
    if (suggestionPanel_ != nullptr && suggestionPanel_->visible()) {
        layoutSuggestions();
    }
    body()->invalidate();
}

void FileSearchPage::layoutSuggestions()
{
    if (suggestionPanel_ == nullptr || suggestionModel_ == nullptr) {
        return;
    }
    const theme::Tokens& t = theme::tokens();
    const int rows = std::max(1, std::min(suggestionModel_->rowCount(), 6));
    const float listHeight = static_cast<float>(rows) * t.itemHeight;
    const float panelWidth = std::max(260.0f, std::min(body()->width() - 40.0f, 620.0f));
    const float panelHeight = listHeight + 8.0f + 30.0f;
    const float top = scopeCard_ != nullptr && scopeCard_->visible() ? 84.0f : 54.0f;
    suggestionPanel_->setBounds(Rect{ 20.0f, top, panelWidth, panelHeight });
    if (suggestionList_ != nullptr) {
        suggestionList_->setBounds(Rect{ 6.0f, 6.0f, panelWidth - 12.0f, listHeight });
    }
    if (suggestionHint_ != nullptr) {
        suggestionHint_->setBounds(Rect{ 12.0f, listHeight + 10.0f, std::max(80.0f, panelWidth - 196.0f), 22.0f });
    }
    if (suggestionDeleteButton_ != nullptr) {
        suggestionDeleteButton_->setBounds(Rect{ panelWidth - 178.0f, listHeight + 9.0f, 78.0f, 24.0f });
    }
    if (suggestionClearButton_ != nullptr) {
        suggestionClearButton_->setBounds(Rect{ panelWidth - 94.0f, listHeight + 9.0f, 78.0f, 24.0f });
    }
}

void FileSearchPage::showSuggestions()
{
    if (!historyEnabled_ || history_.empty() || suggestionPanel_ == nullptr || suggestionModel_ == nullptr) {
        hideSuggestions();
        return;
    }
    const std::wstring& rawQuery = searchBox_->text();
    std::wstring query;
    core::appendLowerSearch(query, rawQuery);
    std::vector<std::wstring> items;
    items.reserve(history_.size());
    for (const std::wstring& entry : history_) {
        if (query.empty()) {
            items.push_back(entry);
        } else {
            std::wstring lower;
            core::appendLowerSearch(lower, entry);
            if (core::containsLower(lower, query)) {
                items.push_back(entry);
            }
        }
        if (items.size() >= 8) {
            break;
        }
    }
    if (items.empty() || (items.size() == 1 && items.front() == rawQuery)) {
        hideSuggestions();
        return;
    }
    suggestionModel_->setItems(std::move(items));
    if (suggestionList_ != nullptr) {
        suggestionList_->setModel(suggestionModel_.get());
        suggestionUpdating_ = true;
        suggestionList_->setSelectedIndex(-1);
        suggestionUpdating_ = false;
    }
    if (suggestionHint_ != nullptr) {
        suggestionHint_->setText(query.empty() ? L"最近搜索 · ↑↓ 选择 · Enter 搜索" : L"历史匹配 · ↑↓ 选择 · Enter 搜索");
    }
    if (suggestionDeleteButton_ != nullptr) {
        suggestionDeleteButton_->setEnabled(false);
    }
    layoutSuggestions();
    suggestionPanel_->setVisible(true);
    suggestionPanel_->invalidate();
    body()->invalidate();
}

void FileSearchPage::hideSuggestions()
{
    if (suggestionPanel_ != nullptr && suggestionPanel_->visible()) {
        suggestionPanel_->setVisible(false);
        body()->invalidate();
    }
}

void FileSearchPage::applySuggestion(int index)
{
    if (suggestionModel_ == nullptr) {
        return;
    }
    const std::wstring text = suggestionModel_->itemAt(index);
    if (text.empty()) {
        return;
    }
    suggestionHideTimer_.stop();
    searchDebounce_.stop();
    searchBox_->setText(text);
    hideSuggestions();
    commitHistory(text);
    // setText() does not emit onChanged; update highlight and results explicitly.
    updateSearchHighlight();
    runFilter();
    if (!searchBox_->inputFocused()) {
        suppressFocusSuggestions_ = true;
        searchBox_->focusInput();
    }
}

void FileSearchPage::commitHistory(const std::wstring& query)
{
    if (!historyEnabled_ || query.empty()) {
        return;
    }
    bool onlySpace = true;
    for (wchar_t ch : query) {
        if (std::iswspace(ch) == 0) {
            onlySpace = false;
            break;
        }
    }
    if (onlySpace) {
        return;
    }
    auto it = std::find(history_.begin(), history_.end(), query);
    if (it != history_.end()) {
        history_.erase(it);
    }
    history_.insert(history_.begin(), query);
    if (history_.size() > 12) {
        history_.resize(12);
    }
    notifyHistoryChanged();
}

void FileSearchPage::removeHistory(int index)
{
    if (index < 0 || index >= static_cast<int>(history_.size())) {
        return;
    }
    history_.erase(history_.begin() + index);
    notifyHistoryChanged();
    if (history_.empty()) {
        hideSuggestions();
    } else {
        showSuggestions();
    }
    if (!searchBox_->inputFocused()) {
        suppressFocusSuggestions_ = true;
        searchBox_->focusInput();
    }
}

void FileSearchPage::notifyHistoryChanged()
{
    if (onHistoryChanged_) {
        onHistoryChanged_(history_);
    }
}

void FileSearchPage::clearSearchText()
{
    searchBox_->setText(L"");
    hideSuggestions();
    searchDebounce_.stop();
    if (hasIndex_ && !indexing_ && !serviceFailed_) {
        requestSearchNow();
    } else {
        updateStatus();
    }
    if (!searchBox_->inputFocused()) {
        suppressFocusSuggestions_ = true;
        searchBox_->focusInput();
    }
    showSuggestions();
}

const core::FileEntry* FileSearchPage::selectedEntry() const
{
    if (viewMode_ == 0 && table_ != nullptr) {
        return model_.fileAt(table_->selectedRow());
    }
    if (viewMode_ == 1 && smallGrid_ != nullptr) {
        return model_.fileAt(smallGrid_->selectedIndex());
    }
    if (viewMode_ == 2 && largeGrid_ != nullptr) {
        return model_.fileAt(largeGrid_->selectedIndex());
    }
    return nullptr;
}

void FileSearchPage::focusResults()
{
    if (model_.rowCount() <= 0) {
        return;
    }
    if (viewMode_ == 0 && table_ != nullptr) {
        if (table_->selectedRow() < 0) {
            table_->setSelectedRow(0);
        }
        setFocus(table_);
    } else if (viewMode_ == 1 && smallGrid_ != nullptr) {
        if (smallGrid_->selectedIndex() < 0) {
            smallGrid_->setSelectedIndex(0);
        }
        setFocus(smallGrid_);
    } else if (viewMode_ == 2 && largeGrid_ != nullptr) {
        if (largeGrid_->selectedIndex() < 0) {
            largeGrid_->setSelectedIndex(0);
        }
        setFocus(largeGrid_);
    }
}

void FileSearchPage::copySelectedPath()
{
    const core::FileEntry* entry = selectedEntry();
    if (entry != nullptr) {
        infra::setSystemClipboardText(entry->path);
    }
}

void FileSearchPage::revealSelected()
{
    const core::FileEntry* entry = selectedEntry();
    if (entry == nullptr) {
        return;
    }
    commitHistory(searchBox_->text());
    if (entry->isDirectory) {
        if (onOpenFile_) {
            onOpenFile_(entry->path);
        }
    } else if (onRevealFile_) {
        onRevealFile_(entry->path);
    }
}

void FileSearchPage::onMouseDown(Event& event)
{
    if (event.button == MouseButton::Left && suggestionPanel_ != nullptr && suggestionPanel_->visible()) {
        const Point pagePoint{ event.x, event.y };
        const bool insideSearch = searchBox_ != nullptr && searchBox_->absoluteBounds().contains(pagePoint);
        const bool insideSuggestions = suggestionPanel_->absoluteBounds().contains(pagePoint);
        if (!insideSearch && !insideSuggestions) {
            suggestionHideTimer_.stop();
            hideSuggestions();
        }
    }
}

void FileSearchPage::onKeyDown(Event& event)
{
    if (event.key == Key::F && event.ctrl) {
        searchBox_->focusInput();
        showSuggestions();
        event.handled = true;
        return;
    }
    if (event.key == Key::Escape) {
        if (contextMenu_ != nullptr && contextMenu_->isOpen()) {
            contextMenu_->close();
        } else if (suggestionPanel_ != nullptr && suggestionPanel_->visible()) {
            hideSuggestions();
        } else if (searchBox_ != nullptr && !searchBox_->text().empty()) {
            clearSearchText();
        } else if (!scopePath_.empty()) {
            clearScope();
        } else if (onClose_) {
            onClose_();
        }
        event.handled = true;
        return;
    }
    if (suggestionPanel_ != nullptr && suggestionPanel_->visible() && suggestionList_ != nullptr) {
        const int count = suggestionModel_ != nullptr ? suggestionModel_->rowCount() : 0;
        int selected = suggestionList_->selectedIndex();
        if (event.key == Key::Down || event.key == Key::Up) {
            if (event.key == Key::Down) {
                selected = selected < 0 ? 0 : std::min(count - 1, selected + 1);
            } else {
                selected = selected < 0 ? count - 1 : std::max(0, selected - 1);
            }
            suggestionUpdating_ = true;
            suggestionList_->setSelectedIndex(selected);
            suggestionUpdating_ = false;
            if (suggestionDeleteButton_ != nullptr) {
                suggestionDeleteButton_->setEnabled(selected >= 0);
            }
            event.handled = true;
            return;
        }
    }
    if (event.key == Key::C && event.ctrl) {
        copySelectedPath();
        event.handled = true;
        return;
    }
    if (event.key == Key::Down && model_.rowCount() > 0 &&
        (suggestionPanel_ == nullptr || !suggestionPanel_->visible())) {
        focusResults();
        event.handled = true;
        return;
    }
}

} // namespace app