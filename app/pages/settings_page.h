#pragma once

#include <functional>
#include <string>

#include "app/pages/common/feature_page.h"
#include "recycle_settings_panel.h"
#include "settings/app_settings.h"

namespace app {

class SettingsPage : public FeaturePage {
public:
    static constexpr float kWidth = 720.0f;
    static constexpr float kHeight = 560.0f;

    SettingsPage();

    void bind(core::AppSettings* settings);
    void refreshFromSettings();
    void selectSection(int index);
    void setOrganizeStatus(const std::wstring& text);

    void setOnPersist(std::function<void()> callback);
    void setOnAutoStartChanged(std::function<void(bool)> callback);
    void setOnHomeVisibleChanged(std::function<void(bool)> callback);
    void setOnEyeChanged(std::function<void()> callback);
    void setOnOrganizeRequested(std::function<void()> callback);
    void setOnNewPartitionRequested(std::function<void()> callback);
    void setOnCategoryDisplayChanged(std::function<void()> callback);
    void setOnChangeScreenshotDir(std::function<void()> callback);
    void setOnScreenshotHotkeyChanged(std::function<bool(const std::wstring& hotkey)> callback);
    void setOnEnableElevatedSearch(std::function<void()> callback);
    void setOnChangeSearchDatabaseDir(std::function<void()> callback);
    void setOnSearchHistoryEnabledChanged(std::function<void(bool)> callback);
    void setOnRecycleChanged(std::function<void()> callback);
    void setSearchElevationStatus(bool ready, const std::wstring& message = {});
    void setSearchDatabaseStatus(const std::wstring& text);
    void setSearchActionStatus(const std::wstring& text);
    bool isHotkeyEditing() const { return hotkeyEditing_; }
    void cancelHotkeyEdit();

private:
    void buildGeneral(ui::Widget* page);
    void buildOrganize(ui::Widget* page);
    void updateOrganizeDescription(int mode);
    void applyOrganizeModeUi(int mode);
    void buildCategory(ui::Widget* page);
    void buildFileSearch(ui::Widget* page);
    void buildEye(ui::Widget* page);
    void buildScreenshot(ui::Widget* page);
    void buildRecycle(ui::Widget* page);
    void buildAbout(ui::Widget* page);
    void persist();
    void applyEye();
    void updateScreenshotVisibility();
    void updateHotkeyControls();
    void setHotkeyEditing(bool editing);
    void confirmHotkeyEdit();

    core::AppSettings* settings_ = nullptr;
    ui::NavList* nav_ = nullptr;
    ui::Divider* navDivider_ = nullptr;
    ui::Widget* content_ = nullptr;
    ui::StackLayout* stack_ = nullptr;

    // General
    ui::Switch* autoStartSwitch_ = nullptr;
    ui::Switch* widgetSwitch_ = nullptr;
    ui::Switch* autoOrganizeSwitch_ = nullptr;

    // Organize
    ui::Radio* organizeMode_[3] = {};
    ui::Label* organizeHint_ = nullptr;
    ui::Checkbox* typeChecks_[9] = {};
    ui::Button* organizeButton_ = nullptr;
    ui::Button* newPartitionButton_ = nullptr;
    ui::Label* organizeStatus_ = nullptr;

    // Eye
    ui::Switch* eyeSwitch_ = nullptr;
    ui::Switch* nightSwitch_ = nullptr;
    ui::Slider* brightnessSlider_ = nullptr;
    ui::Label* brightnessLabel_ = nullptr;

    // Category
    ui::Switch* categoryShowEmptySwitch_ = nullptr;
    ui::Segmented* categoryUnclassifiedSeg_ = nullptr;
    ui::Segmented* categorySortSeg_ = nullptr;

    // Screenshot
    ui::Label* hotkeyValue_ = nullptr;
    ui::Button* hotkeyModifyButton_ = nullptr;
    ui::Label* hotkeyPrefix_ = nullptr;
    ui::Select* hotkeySelect_ = nullptr;
    ui::Button* hotkeyOkButton_ = nullptr;
    ui::Button* hotkeyCancelButton_ = nullptr;
    ui::Label* hotkeyError_ = nullptr;
    ui::Label* saveDirLabel_ = nullptr;
    ui::Switch* saveSwitch_ = nullptr;
    ui::Input* dirInput_ = nullptr;
    ui::Button* chooseDirButton_ = nullptr;
    bool hotkeyEditing_ = false;

    // File search
    ui::Segmented* searchDefaultView_ = nullptr;
    ui::Segmented* searchMaxResults_ = nullptr;
    ui::Switch* searchExcludeHiddenSystem_ = nullptr;
    ui::Switch* searchHistoryEnabled_ = nullptr;
    ui::Button* enableElevatedButton_ = nullptr;
    ui::Button* changeDatabaseDirButton_ = nullptr;
    ui::Label* searchElevatedStatus_ = nullptr;
    ui::Label* searchDatabaseStatus_ = nullptr;
    ui::Label* searchActionStatus_ = nullptr;

    // Recycle Bin cleaner (shared with the standalone product).
    recycleui::RecycleSettingsPanel* recyclePanel_ = nullptr;

    std::function<void()> onPersist_;
    std::function<void(bool)> onAutoStartChanged_;
    std::function<void(bool)> onHomeVisibleChanged_;
    std::function<void()> onEyeChanged_;
    std::function<void()> onOrganizeRequested_;
    std::function<void()> onNewPartitionRequested_;
    std::function<void()> onCategoryDisplayChanged_;
    std::function<void()> onChangeScreenshotDir_;
    std::function<bool(const std::wstring&)> onScreenshotHotkeyChanged_;
    std::function<void()> onEnableElevatedSearch_;
    std::function<void()> onChangeSearchDatabaseDir_;
    std::function<void(bool)> onSearchHistoryEnabledChanged_;
    std::function<void()> onRecycleChanged_;
};

} // namespace app