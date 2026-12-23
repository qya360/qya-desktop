#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "app/models/file_result_model.h"
#include "app/pages/common/feature_page.h"
#include "app/services/file_search_client.h"
#include "search/file_entry.h"
#include "qya/ui/ui.h"

namespace app {

// File search window: top search box, left category list, right result area with
// list / small icon / large icon views, and a bottom status line. The index and
// queries run in a separate search service process (FileSearchClient), so closing
// this window terminates the service and releases all of its memory; a crash or
// force-kill of the service never takes down the main assistant.
class FileSearchPage : public FeaturePage {
public:
    class SuggestionModel;
    static constexpr float kDefaultWidth = 760.0f;
    static constexpr float kDefaultHeight = 540.0f;

    FileSearchPage();
    ~FileSearchPage() override;

    void setIconService(FileIconService* icons) { model_.setIconService(icons); }
    void setDefaultView(int view) { defaultView_ = view < 0 || view > 2 ? 0 : view; }
    void setMaxResults(int maxResults) { maxResults_ = maxResults > 0 ? maxResults : 5000; }
    void setExcludeHiddenSystem(bool exclude) { excludeHiddenSystem_ = exclude; }
    void setDatabasePath(std::wstring path) { databasePath_ = std::move(path); }
    void setHistoryEnabled(bool enabled);
    void setSearchHistory(std::vector<std::wstring> history);
    void setOnClose(std::function<void()> callback);
    void setOnOpenFile(std::function<void(const std::wstring&)> callback);
    void setOnRevealFile(std::function<void(const std::wstring&)> callback);
    void setOnOpenWith(std::function<void(const std::wstring&)> callback);
    void setOnShowProperties(std::function<void(const std::wstring&)> callback);
    void setOnHistoryChanged(std::function<void(const std::vector<std::wstring>&)> callback);

    void refresh();
    void activate();
    int totalIndexedFiles() const { return totalIndexed_; }

    void onKeyDown(ui::Event& event) override;
    void onMouseDown(ui::Event& event) override;

private:
    void startIndexing();
    void pollEvents();
    void handleServiceLost();
    void requestSearchNow();
    void requestMore();
    void hidePathTooltip();
    void showContextMenuForRow(int row, const ui::Point& localPoint, const ui::Widget* source);
    std::wstring effectiveQuery() const;
    void updateSearchHighlight();
    void updateStatus();
    void clearResults();
    void runFilter();
    void setViewMode(int mode);
    void setScopePath(const std::wstring& path);
    void clearScope();
    void updateScopeBar();
    void layoutSuggestions();
    void showSuggestions();
    void hideSuggestions();
    void applySuggestion(int index);
    void commitHistory(const std::wstring& query);
    void removeHistory(int index);
    void notifyHistoryChanged();
    void clearSearchText();
    const core::FileEntry* selectedEntry() const;
    void focusResults();
    void copySelectedPath();
    void revealSelected();

    FileResultModel model_;
    FileSearchClient client_;
    ui::platform::Timer indexTimer_;
    ui::platform::Timer searchDebounce_;
    ui::platform::Timer suggestionHideTimer_;
    bool indexing_ = false;
    bool hasIndex_ = false;
    bool serviceFailed_ = false;
    bool pageActive_ = false;
    int restartAttempts_ = 0;
    int totalIndexed_ = 0;
    std::chrono::steady_clock::time_point indexStart_{};
    long long lastIndexMs_ = 0;
    int categoryIndex_ = 0;
    int viewMode_ = 0;
    int defaultView_ = 0;
    int maxResults_ = 5000;
    std::uint32_t nextRequestId_ = 0;
    std::uint32_t activeRequestId_ = 0;
    std::uint64_t totalMatches_ = 0;
    bool appendInFlight_ = false;
    bool resultExhausted_ = false;
    bool excludeHiddenSystem_ = false;
    std::wstring databasePath_;
    std::wstring scopePath_;
    bool historyEnabled_ = true;
    std::vector<std::wstring> history_;
    bool suggestionUpdating_ = false;
    bool suppressFocusSuggestions_ = false;

    ui::SearchBox* searchBox_ = nullptr;
    ui::NavList* categoryList_ = nullptr;
    ui::Divider* divider_ = nullptr;
    ui::Segmented* viewSegment_ = nullptr;
    ui::Widget* viewHost_ = nullptr;
    ui::StackLayout* viewStack_ = nullptr;
    ui::VirtualTable* table_ = nullptr;
    ui::IconGrid* smallGrid_ = nullptr;
    ui::IconGrid* largeGrid_ = nullptr;
    ui::Label* status_ = nullptr;
    ui::Label* elapsed_ = nullptr;
    ui::Card* scopeCard_ = nullptr;
    ui::Label* scopeLabel_ = nullptr;
    ui::IconButton* scopeClear_ = nullptr;
    ui::Tooltip* suggestionPanel_ = nullptr;
    ui::VirtualList* suggestionList_ = nullptr;
    ui::Label* suggestionHint_ = nullptr;
    ui::Button* suggestionDeleteButton_ = nullptr;
    ui::Button* suggestionClearButton_ = nullptr;
    std::unique_ptr<SuggestionModel> suggestionModel_;
    ui::Tooltip* pathTooltip_ = nullptr;
    ui::ContextMenu* contextMenu_ = nullptr;
    std::wstring contextPath_;
    bool contextIsDirectory_ = false;

    std::function<void()> onClose_;
    std::function<void(const std::wstring&)> onOpenFile_;
    std::function<void(const std::wstring&)> onRevealFile_;
    std::function<void(const std::wstring&)> onOpenWith_;
    std::function<void(const std::wstring&)> onShowProperties_;
    std::function<void(const std::vector<std::wstring>&)> onHistoryChanged_;
};

} // namespace app