#pragma once

#include <memory>
#include <string>
#include <vector>

#include "app/pages/category_page.h"
#include "app/pages/common/weather_detail_panel.h"
#include "app/pages/eye_care_page.h"
#include "app/pages/file_search_page.h"
#include "app/pages/home_page.h"
#include "app/pages/items_page.h"
#include "app/pages/note_card_page.h"
#include "app/pages/settings_page.h"
#include "app/partition/partition_overlay.h"
#include "app/services/file_icon_service.h"
#include "app/services/weather_service.h"
#include "category/category_book.h"
#include "desktop/partition_book.h"
#include "notes/items_store.h"
#include "settings/app_settings.h"
#include "qya/ui/ui.h"
#include "recycle_main_page.h"

#include "capture_overlay.h"
#include "desktop_layer_host.h"
#include "pin_window_host.h"

namespace infra {
class TrayIcon;
class ScreenSnapshot;
class GlobalHotkey;
}

namespace app {

// Product shell: owns the resident home panel and lazily creates independent feature
// windows on demand. All cross-module wiring lives here; pages stay pure composition.
class AppHost {
public:
    AppHost();
    ~AppHost();

    AppHost(const AppHost&) = delete;
    AppHost& operator=(const AppHost&) = delete;

    bool start(bool openNewPartition = false);
    void shutdown();

private:
    void handleHomeAction(HomePage::Action action);
    void handleHomeMenu(const std::wstring& key);
    void handleTrayAction(const std::wstring& key);

    void openCategory();
    void closeCategory();
    void openEyeCare();
    void closeEyeCare();
    void openItems(int tab);
    void closeItems();
    void openSettings(int section = -1);
    void closeSettings();
    void openFileSearch();
    void closeFileSearch();
    void openRecycle();
    void closeRecycle();
    void refreshSearchSettingsStatus();
    void showAbout();
    void onWeatherHover(bool hover, const ui::Rect& anchor);
    void applyWeather(const WeatherData& data);

    void refreshCategoryFiles();
    void applyEyeSettings();
    void refreshEyeFromSystem();
    void persistSettings();
    void persistCategories();
    void persistTodos();
    void persistNotes();
    void persistPartitions();
    void checkItemReminders();
    void pollToastActivation();
    void syncStickyCard(std::uint32_t noteId);
    void closeStickyCard(std::uint32_t noteId, bool clearStickyFlag);
    void refreshStickyCards();
    struct StickyCard {
        std::uint32_t noteId = 0;
        std::unique_ptr<ui::ext::GlassWindowHost> window;
        std::unique_ptr<NoteCardPage> page;
    };
    StickyCard* findStickyCard(std::uint32_t noteId);
    void runOrganizeNow(bool manual);
    void updateReminderTimer();
    void showReminder();
    void showToast(const std::wstring& text, int durationMs);

    void startScreenshot();
    void finishScreenshot(bool cancelled);
    void handleCaptureFinish(std::shared_ptr<const ui::Image> image, ui::ext::CaptureAction action);
    void startPrivacyScan(std::shared_ptr<const ui::Image> image);
    void startLongCapture(const ui::Rect& physicalRegion);
    void tickLongCapture();
    void requestLongFinish(bool cancelled);
    void finishLongCapture(bool cancelled);
    void sendLongScroll();
    void showLongHud();
    void destroyLongHud();
    std::vector<ui::Rect> collectCaptureTargets(const ui::Point& local) const;
    void copyTextToClipboard(const std::wstring& text);
    void requestExit();

    std::unique_ptr<ui::ext::GlassWindowHost> createFeatureWindow(const wchar_t* id, float width, float height,
                                                                  const std::wstring& title,
                                                                  ui::Page* page);
    void centerOnWorkArea(ui::platform::WindowHost& window, float width, float height, float margin);
    bool activateExisting(const wchar_t* id);
    // Feature windows may be closed from their own header button or by the OS
    // (Alt+F4). Both paths are funnelled through a queued message to the home
    // window so page/window teardown never runs inside a widget callback.
    void postFeatureClosed(const wchar_t* id);
    void handleFeatureClosed(const wchar_t* id);

    static constexpr const wchar_t* kHomeWindowId = L"home";
    static constexpr const wchar_t* kSearchWindowId = L"file-search";
    static constexpr const wchar_t* kCategoryWindowId = L"category";
    static constexpr const wchar_t* kEyeWindowId = L"eye-care";
    static constexpr const wchar_t* kItemsWindowId = L"items";
    static constexpr const wchar_t* kSettingsWindowId = L"settings";
    static constexpr const wchar_t* kRecycleWindowId = L"recycle";

    core::AppSettings settings_;
    core::CategoryBook categoryBook_;
    core::ItemsStore itemsStore_;
    core::PartitionBook partitionBook_;
    PartitionController partitions_{ &partitionBook_ };

    std::unique_ptr<ui::ext::GlassWindowHost> homeWindow_;
    HomePage home_;
    std::unique_ptr<ui::ext::HoverTipHost> hoverTip_;
    std::unique_ptr<WeatherDetailHost> weatherPanel_;
    ui::platform::WindowManager windows_;
    ui::platform::Timer clockTimer_;
    ui::platform::Timer itemsReminderTimer_;
    std::unique_ptr<infra::TrayIcon> tray_;
    std::unique_ptr<WeatherService> weatherService_;
    ui::platform::Timer weatherTimer_;
    unsigned long desktopWatchRegistration_ = 0;
    void* desktopWatchPidl_ = nullptr;
    ui::platform::Timer desktopWatchTimer_;
    unsigned long long lastOrganizeTick_ = 0;
    unsigned int weatherMessage_ = 0;
    WeatherData weather_;
    bool weatherHovering_ = false;
    int weatherTicks_ = 0;
    ui::Rect weatherHoverAnchor_;
    std::unique_ptr<infra::GlobalHotkey> hotkey_;
    std::unique_ptr<infra::GlobalHotkey> quickNoteHotkey_;
    std::unique_ptr<infra::GlobalHotkey> longEscHotkey_;

    // File search (index rebuilt on every activation, released on close).
    FileIconService fileIcons_;
    std::unique_ptr<ui::ext::GlassWindowHost> searchWindow_;
    std::unique_ptr<FileSearchPage> searchPage_;

    std::unique_ptr<ui::ext::GlassWindowHost> categoryWindow_;
    std::unique_ptr<CategoryPage> categoryPage_;

    std::unique_ptr<ui::ext::GlassWindowHost> eyeWindow_;
    std::unique_ptr<EyeCarePage> eyePage_;

    std::unique_ptr<ui::ext::GlassWindowHost> itemsWindow_;
    std::unique_ptr<ItemsPage> itemsPage_;
    std::vector<std::unique_ptr<StickyCard>> stickyCards_;
    ui::platform::Timer stickyCloseTimer_;

    std::unique_ptr<ui::ext::GlassWindowHost> settingsWindow_;
    std::unique_ptr<SettingsPage> settingsPage_;

    // Recycle Bin cleaner (embedded module, shares code with the standalone build).
    std::unique_ptr<ui::ext::GlassWindowHost> recycleWindow_;
    std::unique_ptr<recycleui::RecycleMainPage> recyclePage_;

    // About popup (recreated per open).
    ui::platform::PopupHost aboutPopup_;
    std::unique_ptr<ui::Page> aboutPage_;

    // Rest reminder toast window owned by the shell.
    ui::platform::Timer reminderTimer_;
    ui::platform::Timer reminderHideTimer_;
    std::unique_ptr<ui::ext::GlassWindowHost> reminderWindow_;
    std::unique_ptr<ui::Page> reminderPage_;
    ui::Label* reminderLabel_ = nullptr;

    // Screenshot overlay.
    std::unique_ptr<ui::ext::DesktopLayerHost> captureLayer_;
    std::unique_ptr<ui::Page> capturePage_;
    ui::ext::CaptureOverlay* captureOverlay_ = nullptr;
    int captureOriginX_ = 0;
    int captureOriginY_ = 0;
    float captureScale_ = 1.0f;
    std::unique_ptr<infra::ScreenSnapshot> captureSnapshot_;
    std::vector<std::unique_ptr<ui::ext::PinWindowHost>> pinWindows_;
    std::shared_ptr<struct CaptureOcrJob> captureOcrJob_;
    ui::platform::Timer captureOcrPollTimer_;
    std::shared_ptr<struct CapturePrivacyJob> capturePrivacyJob_;
    ui::platform::Timer capturePrivacyPollTimer_;

    // Scrolling long screenshot.
    std::shared_ptr<struct LongCaptureState> longCapture_;
    ui::platform::Timer longCaptureTimer_;
    ui::platform::Timer longCaptureFinishTimer_;
    std::unique_ptr<ui::ext::GlassWindowHost> longHudWindow_;
    std::unique_ptr<ui::Page> longHudPage_;
    ui::Label* longHudStatus_ = nullptr;
    ui::Label* longHudHint_ = nullptr;

    unsigned int featureClosedMessage_ = 0;
    bool started_ = false;
    bool exiting_ = false;
};

} // namespace app