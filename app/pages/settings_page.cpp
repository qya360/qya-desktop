#include "app/pages/settings_page.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "desktop/desktop_rules.h"
#include "capture/screen_capture.h"

namespace app {

using namespace ui;

namespace {

const wchar_t* const kLogoPath =
    L"M12 20 C12 12 7 7 2 5 C2 13 7 18 12 19 M12 19 C12 11 17 6 22 4 C22 12 17 17 12 19 M12 14 V22 M8 22 H16";

wchar_t hotkeyLetterFrom(const std::wstring& hotkey)
{
    for (auto it = hotkey.rbegin(); it != hotkey.rend(); ++it) {
        wchar_t ch = *it;
        if (ch >= L'a' && ch <= L'z') {
            ch = static_cast<wchar_t>(ch - L'a' + L'A');
        }
        if (ch >= L'A' && ch <= L'Z') {
            return ch;
        }
    }
    return L'Z';
}

std::wstring makeHotkey(const wchar_t letter)
{
    return std::wstring(L"Ctrl+Alt+") + letter;
}

class FormLayout : public Layout {
public:
    struct Row {
        Widget* label = nullptr;
        Widget* control = nullptr;
        float x = 0.0f; // used only when alignRight is false
        float width = 150.0f;
        float height = 32.0f;
        float labelWidth = 250.0f;
        bool alignRight = true;
        float rightOffset = 0.0f; // extra space reserved right of this control
    };
    struct Extra {
        Widget* widget = nullptr;
        Rect bounds;
        float row = 0.0f; // unused when absolute bounds are supplied
    };

    Label* title = nullptr;
    std::vector<Row> rows;
    std::vector<Extra> extras;
    float rowGap = 52.0f;

    void apply(Widget& host) const override
    {
        const float w = host.width();
        constexpr float kPadding = 10.0f;
        const float rightEdge = w - kPadding;
        if (title != nullptr) {
            title->setBounds(Rect{ kPadding, 14.0f, std::max(0.0f, w - kPadding * 2.0f), 26.0f });
        }
        float y = 60.0f;
        for (const auto& row : rows) {
            const float rowY = y;
            if (row.label != nullptr) {
                row.label->setBounds(Rect{ kPadding, rowY, row.labelWidth, 32.0f });
            }
            if (row.control != nullptr) {
                const float controlX = row.alignRight ? rightEdge - row.rightOffset - row.width : row.x;
                row.control->setBounds(Rect{ controlX, rowY + (32.0f - row.height) * 0.5f, row.width, row.height });
            }
            y += rowGap;
        }
        for (const auto& extra : extras) {
            if (extra.widget != nullptr) {
                extra.widget->setBounds(extra.bounds);
            }
        }
    }

    Size measure(const Widget& host) const override { return Size{ host.width(), host.height() }; }
};

class SettingsShellLayout : public Layout {
public:
    void apply(Widget& host) const override
    {
        const auto& kids = host.children();
        if (kids.size() < 3) {
            return;
        }
        const float w = host.width();
        const float h = host.height();
        kids[0]->setBounds(Rect{ 0.0f, 0.0f, 180.0f, h });
        kids[1]->setBounds(Rect{ 180.0f, 0.0f, 1.0f, h });
        kids[2]->setBounds(Rect{ 200.0f, 0.0f, std::max(0.0f, w - 220.0f), h });
    }
    Size measure(const Widget& host) const override { return Size{ host.width(), host.height() }; }
};

} // namespace

SettingsPage::SettingsPage() : FeaturePage(L"设置中心")
{
    body()->setLayout(std::make_unique<SettingsShellLayout>());

    nav_ = body()->add<NavList>(std::vector<NavItem>{
        { L"常规设置", L"" }, { L"桌面整理", L"" }, { L"分类管理", L"" }, { L"文件搜索", L"" },
        { L"护眼管理", L"" }, { L"截图设置", L"" }, { L"关于", L"" } });
    nav_->setSelectedIndex(0);

    navDivider_ = body()->add<Divider>(Divider::Orientation::Vertical);
    content_ = body()->add<Widget>();
    auto stack = std::make_unique<StackLayout>(0);
    stack_ = stack.get();
    content_->setLayout(std::move(stack));

    Widget* general = content_->add<Widget>();
    Widget* organize = content_->add<Widget>();
    Widget* category = content_->add<Widget>();
    Widget* search = content_->add<Widget>();
    Widget* eye = content_->add<Widget>();
    Widget* screenshot = content_->add<Widget>();
    Widget* about = content_->add<Widget>();
    buildGeneral(general);
    buildOrganize(organize);
    buildCategory(category);
    buildFileSearch(search);
    buildEye(eye);
    buildScreenshot(screenshot);
    buildAbout(about);

    nav_->setOnChanged([this](int index) {
        if (stack_ != nullptr) {
            stack_->setCurrentIndex(index);
            content_->applyLayout();
        }
    });
    body()->applyLayout();
    content_->applyLayout();
}

void SettingsPage::bind(core::AppSettings* settings)
{
    settings_ = settings;
    refreshFromSettings();
}

void SettingsPage::buildGeneral(Widget* page)
{
    auto layout = std::make_unique<FormLayout>();
    layout->title = page->add<Label>(L"常规设置", Label::TextType::Heading);

    auto* l1 = page->add<Label>(L"开机自动启动", Label::TextType::Body);
    l1->setFontSize(13.0f);
    l1->setHitTransparent(true);
    autoStartSwitch_ = page->add<Switch>(false);
    autoStartSwitch_->setOnChanged([this](bool checked) {
        if (settings_ == nullptr) {
            return;
        }
        settings_->autoStart = checked;
        persist();
        if (onAutoStartChanged_) {
            onAutoStartChanged_(checked);
        }
    });

    auto* l2 = page->add<Label>(L"显示主界面", Label::TextType::Body);
    l2->setFontSize(13.0f);
    l2->setHitTransparent(true);
    widgetSwitch_ = page->add<Switch>(true);
    widgetSwitch_->setOnChanged([this](bool checked) {
        if (settings_ == nullptr) {
            return;
        }
        settings_->showDesktopWidget = checked;
        persist();
        if (onHomeVisibleChanged_) {
            onHomeVisibleChanged_(checked);
        }
    });

    auto* l3 = page->add<Label>(L"自动整理桌面", Label::TextType::Body);
    l3->setFontSize(13.0f);
    l3->setHitTransparent(true);
    autoOrganizeSwitch_ = page->add<Switch>(true);
    autoOrganizeSwitch_->setOnChanged([this](bool checked) {
        if (settings_ == nullptr) {
            return;
        }
        settings_->autoOrganize = checked;
        persist();
    });

    auto* l4 = page->add<Label>(L"语言", Label::TextType::Body);
    l4->setFontSize(13.0f);
    l4->setHitTransparent(true);
    auto* v4 = page->add<Label>(L"简体中文", Label::TextType::Secondary);
    v4->setFontSize(13.0f);
    v4->setTextAlign(TextAlign::Right);
    v4->setHitTransparent(true);

    auto* l5 = page->add<Label>(L"主题", Label::TextType::Body);
    l5->setFontSize(13.0f);
    l5->setHitTransparent(true);
    auto* v5 = page->add<Label>(L"深色玻璃", Label::TextType::Secondary);
    v5->setFontSize(13.0f);
    v5->setTextAlign(TextAlign::Right);
    v5->setHitTransparent(true);

    layout->rows = {
        { l1, autoStartSwitch_, 0.0f, 44.0f, 22.0f },
        { l2, widgetSwitch_, 0.0f, 44.0f, 22.0f },
        { l3, autoOrganizeSwitch_, 0.0f, 44.0f, 22.0f },
        { l4, v4, 0.0f, 200.0f, 22.0f },
        { l5, v5, 0.0f, 200.0f, 22.0f },
    };
    page->setLayout(std::move(layout));
}

void SettingsPage::buildOrganize(Widget* page)
{
    auto layout = std::make_unique<FormLayout>();
    layout->title = page->add<Label>(L"桌面整理", Label::TextType::Heading);

    auto* modeLabel = page->add<Label>(L"整理模式", Label::TextType::Body);
    modeLabel->setFontSize(13.0f);
    modeLabel->setHitTransparent(true);
    auto* modeGroup = page->add<Widget>();
    modeGroup->setLayout(std::make_unique<HBoxLayout>(18.0f, Padding(0.0f)));
    static constexpr const wchar_t* kModeNames[3] = { L"系统默认", L"自定义排序", L"自定义分区" };
    for (int i = 0; i < 3; ++i) {
        organizeMode_[i] = modeGroup->add<Radio>(kModeNames[i], i == 0);
        organizeMode_[i]->setOnChanged([this, i](bool checked) {
            if (!checked || organizeMode_[i] == nullptr || !organizeMode_[i]->checked()) {
                return;
            }
            applyOrganizeModeUi(i);
            if (settings_ == nullptr) {
                return;
            }
            settings_->organizeMode = i;
            persist();
        });
    }

    organizeHint_ = page->add<Label>(L"", Label::TextType::Secondary);
    organizeHint_->setFontSize(12.0f);
    organizeHint_->setHitTransparent(true);
    organizeHint_->setEllipsis(true);

    constexpr float checkX = 10.0f;
    constexpr float checkY = 172.0f;
    for (int i = 0; i < 9; ++i) {
        typeChecks_[i] = page->add<Checkbox>(core::fileKindLabel(static_cast<core::FileKind>(i)), false);
        typeChecks_[i]->setOnChanged([this, i](bool checked) {
            if (settings_ == nullptr) {
                return;
            }
            settings_->typeRules[static_cast<std::size_t>(i)] = checked;
            persist();
        });
        const int col = i % 3;
        const int row = i / 3;
        layout->extras.push_back(FormLayout::Extra{ typeChecks_[i],
                                                    Rect{ checkX + static_cast<float>(col) * 160.0f,
                                                          checkY + static_cast<float>(row) * 34.0f, 150.0f, 26.0f } });
    }

    organizeButton_ = page->add<Button>(L"立即整理桌面", Button::Kind::Primary);
    organizeButton_->setTextSize(13.0f);
    organizeButton_->setOnClicked([this] {
        if (onOrganizeRequested_) {
            onOrganizeRequested_();
        }
    });
    newPartitionButton_ = page->add<Button>(L"+ 新建分框", Button::Kind::Ghost);
    newPartitionButton_->setTextSize(12.5f);
    newPartitionButton_->setOnClicked([this] {
        if (onNewPartitionRequested_) {
            onNewPartitionRequested_();
        }
    });
    organizeStatus_ = page->add<Label>(L"", Label::TextType::Caption);
    organizeStatus_->setFontSize(12.0f);
    organizeStatus_->setHitTransparent(true);

    layout->rows = { { modeLabel, modeGroup, 120.0f, 300.0f, 32.0f } };
    // 480 logical px stays inside the 500 px settings content column.
    layout->extras.push_back(FormLayout::Extra{ organizeHint_, Rect{ 10.0f, 132.0f, 480.0f, 24.0f } });
    layout->extras.push_back(FormLayout::Extra{ organizeButton_, Rect{ 10.0f, 304.0f, 140.0f, 34.0f } });
    layout->extras.push_back(FormLayout::Extra{ newPartitionButton_, Rect{ 160.0f, 304.0f, 100.0f, 34.0f } });
    layout->extras.push_back(FormLayout::Extra{ organizeStatus_, Rect{ 10.0f, 348.0f, 480.0f, 24.0f } });
    applyOrganizeModeUi(0);
    page->setLayout(std::move(layout));
}

void SettingsPage::updateOrganizeDescription(int mode)
{
    // Each mode owns one short description; switching modes replaces it instead of
    // stacking every mode's copy in a single overlong line.
    static constexpr const wchar_t* kHints[3] = {
        L"按 Windows 系统网格方式整理桌面图标，不修改系统排列设置。",
        L"勾选的类型会按顺序集中排列到桌面，未勾选的保持原位。",
        L"桌面右下角显示分区框，可拖动、缩放、折叠、锁定。",
    };
    static constexpr const wchar_t* kStatusHints[3] = {
        L"点击「立即整理桌面」按系统默认方式排列图标。",
        L"点击「立即整理桌面」按已勾选的类型整理桌面图标。",
        L"自定义分区会按类型把桌面文件归入右侧分框。",
    };
    const int index = std::clamp(mode, 0, 2);
    if (organizeHint_ != nullptr) {
        organizeHint_->setText(kHints[index]);
    }
    if (organizeStatus_ != nullptr) {
        organizeStatus_->setText(kStatusHints[index]);
    }
}

void SettingsPage::applyOrganizeModeUi(int mode)
{
    const int index = std::clamp(mode, 0, 2);
    for (int i = 0; i < 3; ++i) {
        if (organizeMode_[i] != nullptr) {
            organizeMode_[i]->setChecked(i == index);
        }
    }
    for (auto* check : typeChecks_) {
        if (check != nullptr) {
            check->setEnabled(index == 1);
            check->setVisible(index == 1);
        }
    }
    if (organizeButton_ != nullptr) {
        organizeButton_->setVisible(true);
    }
    if (newPartitionButton_ != nullptr) {
        newPartitionButton_->setVisible(index == 2);
    }
    updateOrganizeDescription(index);
}

void SettingsPage::buildCategory(Widget* page)
{
    auto layout = std::make_unique<FormLayout>();
    layout->title = page->add<Label>(L"分类管理", Label::TextType::Heading);

    auto* emptyLabel = page->add<Label>(L"显示空分类", Label::TextType::Body);
    emptyLabel->setFontSize(13.0f);
    emptyLabel->setHitTransparent(true);
    categoryShowEmptySwitch_ = page->add<Switch>(false);
    categoryShowEmptySwitch_->setOnChanged([this](bool checked) {
        if (settings_ == nullptr) {
            return;
        }
        settings_->categoryShowEmpty = checked;
        persist();
        if (onCategoryDisplayChanged_) {
            onCategoryDisplayChanged_();
        }
    });

    auto* unclassifiedLabel = page->add<Label>(L"未归类文件", Label::TextType::Body);
    unclassifiedLabel->setFontSize(13.0f);
    unclassifiedLabel->setHitTransparent(true);
    categoryUnclassifiedSeg_ = page->add<Segmented>(std::vector<std::wstring>{ L"不显示", L"归入“其他”" });
    categoryUnclassifiedSeg_->setOnChanged([this](int index) {
        if (settings_ == nullptr) {
            return;
        }
        settings_->categoryShowUnclassifiedAsOther = index == 1;
        persist();
        if (onCategoryDisplayChanged_) {
            onCategoryDisplayChanged_();
        }
    });

    auto* sortLabel = page->add<Label>(L"分类排序", Label::TextType::Body);
    sortLabel->setFontSize(13.0f);
    sortLabel->setHitTransparent(true);
    categorySortSeg_ = page->add<Segmented>(
        std::vector<std::wstring>{ L"默认顺序", L"按名称", L"按文件数量" });
    categorySortSeg_->setOnChanged([this](int index) {
        if (settings_ == nullptr) {
            return;
        }
        settings_->categorySortMode = std::clamp(index, 0, 2);
        persist();
        if (onCategoryDisplayChanged_) {
            onCategoryDisplayChanged_();
        }
    });

    layout->rows = {
        { emptyLabel, categoryShowEmptySwitch_, 0.0f, 44.0f, 22.0f },
        { unclassifiedLabel, categoryUnclassifiedSeg_, 0.0f, 240.0f, 28.0f },
        { sortLabel, categorySortSeg_, 0.0f, 300.0f, 28.0f },
    };
    page->setLayout(std::move(layout));
}

void SettingsPage::buildFileSearch(Widget* page)
{
    auto layout = std::make_unique<FormLayout>();
    layout->title = page->add<Label>(L"文件搜索", Label::TextType::Heading);

    auto* viewLabel = page->add<Label>(L"默认结果视图", Label::TextType::Body);
    viewLabel->setFontSize(13.0f);
    viewLabel->setHitTransparent(true);
    searchDefaultView_ = page->add<Segmented>(std::vector<std::wstring>{ L"列表", L"小图标", L"大图标" });
    searchDefaultView_->setOnChanged([this](int index) {
        if (settings_ == nullptr) {
            return;
        }
        settings_->searchDefaultView = index < 0 || index > 2 ? 0 : index;
        persist();
    });

    auto* maxLabel = page->add<Label>(L"每批加载数量", Label::TextType::Body);
    maxLabel->setFontSize(13.0f);
    maxLabel->setHitTransparent(true);
    searchMaxResults_ = page->add<Segmented>(
        std::vector<std::wstring>{ L"1,000 条", L"5,000 条", L"10,000 条" });
    searchMaxResults_->setOnChanged([this](int index) {
        if (settings_ == nullptr) {
            return;
        }
        static constexpr int kLimits[3] = { 1000, 5000, 10000 };
        settings_->searchMaxResults = kLimits[index < 0 ? 0 : (index > 2 ? 2 : index)];
        persist();
    });

    auto* hiddenLabel = page->add<Label>(L"排除隐藏和系统文件", Label::TextType::Body);
    hiddenLabel->setFontSize(13.0f);
    hiddenLabel->setHitTransparent(true);
    searchExcludeHiddenSystem_ = page->add<Switch>(false);
    searchExcludeHiddenSystem_->setOnChanged([this](bool checked) {
        if (settings_ == nullptr) {
            return;
        }
        settings_->searchExcludeHiddenSystem = checked;
        persist();
    });

    auto* historyLabel = page->add<Label>(L"记录搜索历史", Label::TextType::Body);
    historyLabel->setFontSize(13.0f);
    historyLabel->setHitTransparent(true);
    searchHistoryEnabled_ = page->add<Switch>(true);
    searchHistoryEnabled_->setOnChanged([this](bool checked) {
        if (settings_ == nullptr) {
            return;
        }
        settings_->searchHistoryEnabled = checked;
        persist();
        if (onSearchHistoryEnabledChanged_) {
            onSearchHistoryEnabledChanged_(checked);
        }
    });

    auto* elevatedLabel = page->add<Label>(L"极速索引", Label::TextType::Body);
    elevatedLabel->setFontSize(13.0f);
    elevatedLabel->setHitTransparent(true);
    enableElevatedButton_ = page->add<Button>(L"启用极速索引", Button::Kind::Primary);
    enableElevatedButton_->setTextSize(12.5f);
    enableElevatedButton_->setOnClicked([this] {
        if (onEnableElevatedSearch_) {
            onEnableElevatedSearch_();
        }
    });

    auto* databaseLabel = page->add<Label>(L"索引数据库目录", Label::TextType::Body);
    databaseLabel->setFontSize(13.0f);
    databaseLabel->setHitTransparent(true);
    changeDatabaseDirButton_ = page->add<Button>(L"更改目录", Button::Kind::Ghost);
    changeDatabaseDirButton_->setTextSize(12.5f);
    changeDatabaseDirButton_->setOnClicked([this] {
        if (onChangeSearchDatabaseDir_) {
            onChangeSearchDatabaseDir_();
        }
    });

    searchElevatedStatus_ = page->add<Label>(L"", Label::TextType::Secondary);
    searchElevatedStatus_->setFontSize(12.0f);
    searchElevatedStatus_->setHitTransparent(true);
    searchElevatedStatus_->setEllipsis(true);

    searchDatabaseStatus_ = page->add<Label>(L"", Label::TextType::Secondary);
    searchDatabaseStatus_->setFontSize(12.0f);
    searchDatabaseStatus_->setHitTransparent(true);
    searchDatabaseStatus_->setEllipsis(true);

    searchActionStatus_ = page->add<Label>(L"", Label::TextType::Caption);
    searchActionStatus_->setFontSize(12.0f);
    searchActionStatus_->setHitTransparent(true);
    searchActionStatus_->setEllipsis(true);
    searchActionStatus_->setColor(theme::tokens().accent);

    layout->rowGap = 48.0f;
    layout->rows = {
        { viewLabel, searchDefaultView_, 170.0f, 300.0f, 32.0f },
        { maxLabel, searchMaxResults_, 170.0f, 300.0f, 32.0f },
        { hiddenLabel, searchExcludeHiddenSystem_, 360.0f, 44.0f, 32.0f },
        { historyLabel, searchHistoryEnabled_, 360.0f, 44.0f, 32.0f },
        { elevatedLabel, enableElevatedButton_, 360.0f, 120.0f, 32.0f },
        { databaseLabel, changeDatabaseDirButton_, 360.0f, 120.0f, 32.0f },
    };
    layout->extras = {
        { searchElevatedStatus_, Rect{ 10.0f, 346.0f, 480.0f, 22.0f } },
        { searchDatabaseStatus_, Rect{ 10.0f, 374.0f, 480.0f, 22.0f } },
        { searchActionStatus_, Rect{ 10.0f, 402.0f, 480.0f, 22.0f } },
    };
    page->setLayout(std::move(layout));
}

void SettingsPage::buildEye(Widget* page)
{
    auto layout = std::make_unique<FormLayout>();
    layout->title = page->add<Label>(L"护眼管理", Label::TextType::Heading);

    auto* l1 = page->add<Label>(L"护眼模式", Label::TextType::Body);
    l1->setFontSize(13.0f);
    l1->setHitTransparent(true);
    eyeSwitch_ = page->add<Switch>(true);
    eyeSwitch_->setOnChanged([this](bool checked) {
        if (settings_ == nullptr) {
            return;
        }
        settings_->eyeCareEnabled = checked;
        if (checked) {
            settings_->nightModeEnabled = false;
            nightSwitch_->setChecked(false);
        }
        applyEye();
    });

    auto* l2 = page->add<Label>(L"夜间模式", Label::TextType::Body);
    l2->setFontSize(13.0f);
    l2->setHitTransparent(true);
    nightSwitch_ = page->add<Switch>(false);
    nightSwitch_->setOnChanged([this](bool checked) {
        if (settings_ == nullptr) {
            return;
        }
        settings_->nightModeEnabled = checked;
        if (checked) {
            settings_->eyeCareEnabled = false;
            eyeSwitch_->setChecked(false);
        }
        applyEye();
    });

    auto* l3 = page->add<Label>(L"屏幕亮度", Label::TextType::Body);
    l3->setFontSize(13.0f);
    l3->setHitTransparent(true);
    brightnessSlider_ = page->add<Slider>(20.0f, 100.0f, 70.0f);
    brightnessSlider_->setStep(1.0f);
    brightnessLabel_ = page->add<Label>(L"70%", Label::TextType::Secondary);
    brightnessLabel_->setFontSize(12.0f);
    brightnessLabel_->setTextAlign(TextAlign::Right);
    brightnessLabel_->setHitTransparent(true);
    brightnessSlider_->setOnChanged([this](float value) {
        if (settings_ == nullptr) {
            return;
        }
        settings_->brightness = static_cast<int>(value + 0.5f);
        brightnessLabel_->setText(std::to_wstring(settings_->brightness) + L"%");
        applyEye();
    });

    // Eye page: switches right-align at contentRight-10; the slider and its
    // percentage label form one group whose outer right edge matches them.
    layout->rows = {
        { l1, eyeSwitch_, 0.0f, 44.0f, 22.0f },
        { l2, nightSwitch_, 0.0f, 44.0f, 22.0f },
        { l3, brightnessSlider_, 0.0f, 130.0f, 22.0f, 250.0f, true, 64.0f },
    };
    layout->extras = { { brightnessLabel_, Rect{ 436.0f, 166.0f, 54.0f, 24.0f } } };
    page->setLayout(std::move(layout));
}

void SettingsPage::buildScreenshot(Widget* page)
{
    auto layout = std::make_unique<FormLayout>();
    layout->title = page->add<Label>(L"截图设置", Label::TextType::Heading);

    auto* l1 = page->add<Label>(L"截图快捷键", Label::TextType::Body);
    l1->setFontSize(13.0f);
    l1->setHitTransparent(true);

    // Default state: plain read-only text showing the complete shortcut. Only clicking
    // "修改" reveals the fixed Ctrl+Alt prefix plus the final-letter dropdown.
    hotkeyValue_ = page->add<Label>(L"Ctrl+Alt+Z", Label::TextType::Body);
    hotkeyValue_->setFontSize(14.0f);
    hotkeyValue_->setTextAlign(TextAlign::Right);
    hotkeyValue_->setHitTransparent(true);
    hotkeyModifyButton_ = page->add<Button>(L"修改", Button::Kind::Ghost);
    hotkeyModifyButton_->setTextSize(12.5f);
    hotkeyModifyButton_->setOnClicked([this] { setHotkeyEditing(true); });

    hotkeyPrefix_ = page->add<Label>(L"Ctrl + Alt +", Label::TextType::Body);
    hotkeyPrefix_->setFontSize(13.5f);
    hotkeyPrefix_->setHitTransparent(true);
    std::vector<std::wstring> letters;
    for (wchar_t ch = L'A'; ch <= L'Z'; ++ch) {
        letters.emplace_back(1, ch);
    }
    hotkeySelect_ = page->add<Select>(L"Z");
    hotkeySelect_->setOptions(std::move(letters));
    hotkeySelect_->setSelectedIndex(25);
    hotkeySelect_->setOnChanged([this](int) {
        if (hotkeyError_ != nullptr) {
            hotkeyError_->setVisible(false);
        }
    });
    hotkeyOkButton_ = page->add<Button>(L"确定", Button::Kind::Primary);
    hotkeyOkButton_->setTextSize(12.5f);
    hotkeyOkButton_->setOnClicked([this] { confirmHotkeyEdit(); });
    hotkeyCancelButton_ = page->add<Button>(L"取消", Button::Kind::Ghost);
    hotkeyCancelButton_->setTextSize(12.5f);
    hotkeyCancelButton_->setOnClicked([this] { cancelHotkeyEdit(); });

    hotkeyError_ = page->add<Label>(L"", Label::TextType::Caption);
    hotkeyError_->setFontSize(11.5f);
    hotkeyError_->setColor(theme::tokens().danger);
    hotkeyError_->setHitTransparent(true);
    hotkeyError_->setVisible(false);

    auto* l2 = page->add<Label>(L"保存到本地", Label::TextType::Body);
    l2->setFontSize(13.0f);
    l2->setHitTransparent(true);
    saveSwitch_ = page->add<Switch>(false);
    saveSwitch_->setOnChanged([this](bool checked) {
        if (settings_ != nullptr) {
            settings_->screenshotSaveEnabled = checked;
            persist();
        }
        updateScreenshotVisibility();
    });

    saveDirLabel_ = page->add<Label>(L"保存位置", Label::TextType::Body);
    saveDirLabel_->setFontSize(13.0f);
    saveDirLabel_->setHitTransparent(true);
    dirInput_ = page->add<Input>();
    dirInput_->setMaxLength(260);
    dirInput_->setOnChanged([this](const std::wstring& raw) {
        if (settings_ == nullptr) {
            return;
        }
        std::wstring value = raw;
        while (!value.empty() && (value.front() == L' ' || value.front() == L'\t')) {
            value.erase(value.begin());
        }
        while (!value.empty() && (value.back() == L' ' || value.back() == L'\t')) {
            value.pop_back();
        }
        const std::wstring defaultDir = infra::defaultScreenshotDirectory();
        if (value.empty() || (!defaultDir.empty() && _wcsicmp(value.c_str(), defaultDir.c_str()) == 0)) {
            settings_->screenshotDir.clear();
        } else {
            settings_->screenshotDir = value;
        }
        persist();
    });
    chooseDirButton_ = page->add<Button>(L"更改目录", Button::Kind::Ghost);
    chooseDirButton_->setTextSize(12.5f);
    chooseDirButton_->setOnClicked([this] {
        if (onChangeScreenshotDir_) {
            onChangeScreenshotDir_();
        }
    });

    layout->rows = {
        { l1, nullptr, 0.0f, 0.0f, 0.0f, 125.0f },
        { l2, nullptr, 0.0f, 0.0f, 0.0f, 125.0f },
        { saveDirLabel_, nullptr, 0.0f, 0.0f, 0.0f, 125.0f },
    };
    layout->extras = {
        { hotkeyValue_, Rect{ 314.0f, 60.0f, 110.0f, 32.0f } },
        { hotkeyModifyButton_, Rect{ 432.0f, 62.0f, 58.0f, 28.0f } },
        { hotkeyPrefix_, Rect{ 188.0f, 60.0f, 82.0f, 32.0f } },
        { hotkeySelect_, Rect{ 278.0f, 60.0f, 84.0f, 32.0f } },
        { hotkeyOkButton_, Rect{ 370.0f, 62.0f, 56.0f, 28.0f } },
        { hotkeyCancelButton_, Rect{ 434.0f, 62.0f, 56.0f, 28.0f } },
        { hotkeyError_, Rect{ 135.0f, 94.0f, 320.0f, 18.0f } },
        { saveSwitch_, Rect{ 446.0f, 117.0f, 44.0f, 22.0f } },
        { dirInput_, Rect{ 135.0f, 164.0f, 355.0f, 32.0f } },
        { chooseDirButton_, Rect{ 135.0f, 202.0f, 84.0f, 28.0f } },
    };
    page->setLayout(std::move(layout));
    hotkeyEditing_ = false;
    updateHotkeyControls();
    updateScreenshotVisibility();
}

void SettingsPage::updateScreenshotVisibility()
{
    if (saveSwitch_ == nullptr || saveDirLabel_ == nullptr) {
        return;
    }
    const bool showDir = settings_ != nullptr && settings_->screenshotSaveEnabled;
    saveDirLabel_->setVisible(showDir);
    dirInput_->setVisible(showDir);
    chooseDirButton_->setVisible(showDir);
    if (Widget* host = saveDirLabel_->parent()) {
        host->applyLayout();
    }
}

void SettingsPage::updateHotkeyControls()
{
    if (hotkeyValue_ == nullptr || hotkeySelect_ == nullptr) {
        return;
    }
    const wchar_t letter =
        hotkeyLetterFrom(settings_ != nullptr ? settings_->screenshotHotkey : L"Ctrl+Alt+Z");
    if (!hotkeyEditing_) {
        hotkeyValue_->setText(makeHotkey(letter));
    }
    hotkeyValue_->setVisible(!hotkeyEditing_);
    hotkeyModifyButton_->setVisible(!hotkeyEditing_);
    hotkeyPrefix_->setVisible(hotkeyEditing_);
    hotkeySelect_->setVisible(hotkeyEditing_);
    hotkeyOkButton_->setVisible(hotkeyEditing_);
    hotkeyCancelButton_->setVisible(hotkeyEditing_);
    if (!hotkeyEditing_ && hotkeyError_ != nullptr) {
        hotkeyError_->setVisible(false);
    }
}

void SettingsPage::setHotkeyEditing(bool editing)
{
    if (editing == hotkeyEditing_) {
        return;
    }
    if (editing) {
        const wchar_t letter =
            hotkeyLetterFrom(settings_ != nullptr ? settings_->screenshotHotkey : L"Ctrl+Alt+Z");
        if (hotkeySelect_ != nullptr) {
            hotkeySelect_->close();
            hotkeySelect_->setSelectedIndex(static_cast<int>(letter - L'A'));
            hotkeySelect_->setPlaceholder(std::wstring(1, letter));
        }
        if (hotkeyError_ != nullptr) {
            hotkeyError_->setVisible(false);
        }
    }
    hotkeyEditing_ = editing;
    updateHotkeyControls();
}

void SettingsPage::cancelHotkeyEdit()
{
    if (!hotkeyEditing_) {
        return;
    }
    if (hotkeySelect_ != nullptr) {
        hotkeySelect_->close();
    }
    hotkeyEditing_ = false;
    updateHotkeyControls();
}

void SettingsPage::confirmHotkeyEdit()
{
    if (settings_ == nullptr || hotkeySelect_ == nullptr) {
        return;
    }
    if (hotkeySelect_->isOpen()) {
        hotkeySelect_->close();
    }
    const int index = hotkeySelect_->selectedIndex();
    if (index < 0 || index >= 26) {
        if (hotkeyError_ != nullptr) {
            hotkeyError_->setText(L"请选择快捷键字母");
            hotkeyError_->setVisible(true);
        }
        return;
    }
    const std::wstring candidate = makeHotkey(static_cast<wchar_t>(L'A' + index));
    const bool unchanged = candidate == settings_->screenshotHotkey;
    bool ok = true;
    if (!unchanged) {
        if (onScreenshotHotkeyChanged_) {
            ok = onScreenshotHotkeyChanged_(candidate);
        } else {
            settings_->screenshotHotkey = candidate;
            persist();
        }
    }
    if (!ok) {
        if (hotkeyError_ != nullptr) {
            hotkeyError_->setText(L"快捷键已被占用，请重新选择");
            hotkeyError_->setVisible(true);
        }
        return;
    }
    hotkeyEditing_ = false;
    updateHotkeyControls();
}

void SettingsPage::buildAbout(Widget* page)
{
    class AboutLayout : public Layout {
    public:
        void apply(Widget& host) const override
        {
            const auto& kids = host.children();
            if (kids.size() < 7) {
                return;
            }
            const float w = host.width();
            kids[0]->setBounds(Rect{ w * 0.5f - 32.0f, 30.0f, 64.0f, 64.0f });
            kids[1]->setBounds(Rect{ 0.0f, 104.0f, w, 28.0f });
            kids[2]->setBounds(Rect{ 0.0f, 136.0f, w, 22.0f });
            kids[3]->setBounds(Rect{ 40.0f, 176.0f, w - 80.0f, 72.0f });
            kids[4]->setBounds(Rect{ 0.0f, 264.0f, w, 22.0f });
            kids[5]->setBounds(Rect{ 0.0f, 288.0f, w, 22.0f });
            kids[6]->setBounds(Rect{ 0.0f, 312.0f, w, 22.0f });
        }
        Size measure(const Widget& host) const override { return Size{ host.width(), host.height() }; }
    };

    page->setLayout(std::make_unique<AboutLayout>());
    auto* logo = page->add<Icon>(kLogoPath, theme::tokens().accent);
    logo->setStrokeWidth(1.8f);
    logo->setHitTransparent(true);

    auto* name = page->add<Label>(L"青芽桌面助手", Label::TextType::Title);
    name->setFontSize(18.0f);
    name->setTextAlign(TextAlign::Center);
    name->setHitTransparent(true);

    auto* tagline = page->add<Label>(L"简洁、高效、低占用的桌面工作台", Label::TextType::Secondary);
    tagline->setFontSize(12.0f);
    tagline->setTextAlign(TextAlign::Center);
    tagline->setHitTransparent(true);

    auto* desc = page->add<Label>(
        L"桌面助手提供桌面整理、分类管理、文件搜索、护眼管理、便签、待办、日历与截图等工具；\n"
        L"待机时仅保留轻量浮窗，点击功能后才加载对应页面。",
        Label::TextType::Secondary);
    desc->setFontSize(12.0f);
    desc->setTextAlign(TextAlign::Center);
    desc->setHitTransparent(true);

    auto* contact = page->add<Label>(L"联系方式：青芽工作室", Label::TextType::Body);
    contact->setFontSize(12.5f);
    contact->setTextAlign(TextAlign::Center);
    contact->setHitTransparent(true);

    auto* email = page->add<Label>(L"1332209250@qq.com", Label::TextType::Body);
    email->setFontSize(12.5f);
    email->setTextAlign(TextAlign::Center);
    email->setHitTransparent(true);

    auto* version = page->add<Label>(L"版本 1.0.0", Label::TextType::Caption);
    version->setFontSize(11.5f);
    version->setTextAlign(TextAlign::Center);
    version->setHitTransparent(true);
}

void SettingsPage::refreshFromSettings()
{
    if (settings_ == nullptr) {
        return;
    }
    autoStartSwitch_->setChecked(settings_->autoStart);
    widgetSwitch_->setChecked(settings_->showDesktopWidget);
    autoOrganizeSwitch_->setChecked(settings_->autoOrganize);
    applyOrganizeModeUi(settings_->organizeMode);
    updateOrganizeDescription(settings_->organizeMode);
    for (int i = 0; i < 9; ++i) {
        typeChecks_[i]->setChecked(settings_->typeRules[static_cast<std::size_t>(i)]);
        typeChecks_[i]->setEnabled(settings_->organizeMode == 1);
    }
    eyeSwitch_->setChecked(settings_->eyeCareEnabled);
    nightSwitch_->setChecked(settings_->nightModeEnabled);
    brightnessSlider_->setValue(static_cast<float>(settings_->brightness));
    brightnessLabel_->setText(std::to_wstring(settings_->brightness) + L"%");
    saveSwitch_->setChecked(settings_->screenshotSaveEnabled);
    const std::wstring screenshotDir = settings_->screenshotDir.empty()
                                           ? infra::defaultScreenshotDirectory()
                                           : settings_->screenshotDir;
    dirInput_->setText(screenshotDir);
    updateScreenshotVisibility();
    updateHotkeyControls();
    if (searchDefaultView_ != nullptr) {
        searchDefaultView_->setSelectedIndex(std::clamp(settings_->searchDefaultView, 0, 2));
    }
    if (searchMaxResults_ != nullptr) {
        const int index = settings_->searchMaxResults <= 1000 ? 0 : (settings_->searchMaxResults <= 5000 ? 1 : 2);
        searchMaxResults_->setSelectedIndex(index);
    }
    if (searchExcludeHiddenSystem_ != nullptr) {
        searchExcludeHiddenSystem_->setChecked(settings_->searchExcludeHiddenSystem);
    }
    if (searchHistoryEnabled_ != nullptr) {
        searchHistoryEnabled_->setChecked(settings_->searchHistoryEnabled);
    }
    if (categoryShowEmptySwitch_ != nullptr) {
        categoryShowEmptySwitch_->setChecked(settings_->categoryShowEmpty);
    }
    if (categoryUnclassifiedSeg_ != nullptr) {
        categoryUnclassifiedSeg_->setSelectedIndex(settings_->categoryShowUnclassifiedAsOther ? 1 : 0);
    }
    if (categorySortSeg_ != nullptr) {
        categorySortSeg_->setSelectedIndex(std::clamp(settings_->categorySortMode, 0, 2));
    }
}

void SettingsPage::setOrganizeStatus(const std::wstring& text)
{
    if (organizeStatus_ != nullptr) {
        organizeStatus_->setText(text);
    }
}

void SettingsPage::persist()
{
    if (onPersist_) {
        onPersist_();
    }
}

void SettingsPage::applyEye()
{
    persist();
    if (onEyeChanged_) {
        onEyeChanged_();
    }
}

void SettingsPage::setOnPersist(std::function<void()> callback)
{
    onPersist_ = std::move(callback);
}

void SettingsPage::setOnAutoStartChanged(std::function<void(bool)> callback)
{
    onAutoStartChanged_ = std::move(callback);
}

void SettingsPage::setOnHomeVisibleChanged(std::function<void(bool)> callback)
{
    onHomeVisibleChanged_ = std::move(callback);
}

void SettingsPage::setOnEyeChanged(std::function<void()> callback)
{
    onEyeChanged_ = std::move(callback);
}

void SettingsPage::setOnOrganizeRequested(std::function<void()> callback)
{
    onOrganizeRequested_ = std::move(callback);
}

void SettingsPage::setOnNewPartitionRequested(std::function<void()> callback)
{
    onNewPartitionRequested_ = std::move(callback);
}

void SettingsPage::setOnCategoryDisplayChanged(std::function<void()> callback)
{
    onCategoryDisplayChanged_ = std::move(callback);
}

void SettingsPage::setOnChangeScreenshotDir(std::function<void()> callback)
{
    onChangeScreenshotDir_ = std::move(callback);
}

void SettingsPage::setOnScreenshotHotkeyChanged(std::function<bool(const std::wstring& hotkey)> callback)
{
    onScreenshotHotkeyChanged_ = std::move(callback);
}

void SettingsPage::setOnEnableElevatedSearch(std::function<void()> callback)
{
    onEnableElevatedSearch_ = std::move(callback);
}

void SettingsPage::setOnChangeSearchDatabaseDir(std::function<void()> callback)
{
    onChangeSearchDatabaseDir_ = std::move(callback);
}

void SettingsPage::setOnSearchHistoryEnabledChanged(std::function<void(bool)> callback)
{
    onSearchHistoryEnabledChanged_ = std::move(callback);
}

void SettingsPage::setSearchElevationStatus(bool ready, const std::wstring& message)
{
    if (searchElevatedStatus_ != nullptr) {
        if (ready) {
            searchElevatedStatus_->setText(L"状态：已启用（NTFS USN 全盘极速索引）");
        } else if (!message.empty()) {
            searchElevatedStatus_->setText(L"状态：" + message);
        } else {
            searchElevatedStatus_->setText(L"状态：未启用（普通目录扫描，点击右侧按钮启用）");
        }
    }
    if (enableElevatedButton_ != nullptr) {
        enableElevatedButton_->setText(ready ? L"已启用" : L"启用极速索引");
        enableElevatedButton_->setEnabled(!ready);
    }
}

void SettingsPage::setSearchDatabaseStatus(const std::wstring& text)
{
    if (searchDatabaseStatus_ != nullptr) {
        searchDatabaseStatus_->setText(text);
    }
}

void SettingsPage::setSearchActionStatus(const std::wstring& text)
{
    if (searchActionStatus_ != nullptr) {
        searchActionStatus_->setText(text);
    }
}

} // namespace app