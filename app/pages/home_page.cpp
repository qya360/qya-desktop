#include "app/pages/home_page.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <utility>

#include "app/pages/common/brand_assets.h"
#include "app/pages/common/weather_glyphs.h"
#include "notes/lunar_date.h"

namespace app {

using namespace ui;

namespace {

const wchar_t* const kIconMenu = L"M4 7h16 M4 12h16 M4 17h16";
const wchar_t* const kIconFoldUp = L"M6 15l6-6 6 6";
const wchar_t* const kIconFoldDown = L"M6 9l6 6 6-6";
const wchar_t* const kIconPlus = L"M12 3.5a8.5 8.5 0 1 0 0 17 8.5 8.5 0 1 0 0-17z M12 8v8 M8 12h8";

struct TileDef {
    const wchar_t* icon;
    const wchar_t* label;
};

// Exact feature glyphs from docs/ui-design/index.html (#view-desktop).
const TileDef kTiles[HomePage::kTileCount] = {
    { L"M5 4h5.5a1 1 0 0 1 1 1v4.5a1 1 0 0 1-1 1H5a1 1 0 0 1-1-1V5a1 1 0 0 1 1-1z "
      L"M14.5 4H20a1 1 0 0 1 1 1v4.5a1 1 0 0 1-1 1h-5.5a1 1 0 0 1-1-1V5a1 1 0 0 1 1-1z "
      L"M5 13.5h5.5a1 1 0 0 1 1 1V19a1 1 0 0 1-1 1H5a1 1 0 0 1-1-1v-4.5a1 1 0 0 1 1-1z "
      L"M14.5 13.5H20a1 1 0 0 1 1 1V19a1 1 0 0 1-1 1h-5.5a1 1 0 0 1-1-1v-4.5a1 1 0 0 1 1-1z",
      L"桌面整理" },
    { L"M6 4.5h12a2 2 0 0 1 2 2v11a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2v-11a2 2 0 0 1 2-2z "
      L"M4 9.5h16 M9 9.5v10 M14.5 9.5v10",
      L"分类管理" },
    { L"M11 4.5a6.5 6.5 0 1 0 0 13 6.5 6.5 0 1 0 0-13z M16 16l4.5 4.5", L"文件搜索" },
    { L"M2.8 12s3.4-6 9.2-6 9.2 6 9.2 6-3.4 6-9.2 6-9.2-6-9.2-6z "
      L"M12 9.4a2.6 2.6 0 1 0 0 5.2 2.6 2.6 0 1 0 0-5.2z",
      L"护眼管理" },
    { L"M5 3h14v12l-5 6H5z M19 15h-5v6 M8 8h8 M8 12h5", L"便签" },
    { L"M6 4h12a2 2 0 0 1 2 2v12a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2z "
      L"M7 9l1.8 1.8L12 7.8 M14 9h3 M7 16l1.8 1.8L12 14.8 M14 16h3",
      L"待办" },
    { L"M4 9V5h4 M16 5h4v4 M20 15v4h-4 M8 19H4v-4 M8 12h8", L"截图" },
    { L"M5.5 7.5h13 M9.5 7.5V5.5h5v2 M7 7.5l.8 10.2A1.8 1.8 0 0 0 9.6 19.5h4.8a1.8 1.8 0 0 0 1.8-1.8L17 7.5 "
      L"M10.2 10.8v5.4 M13.8 10.8v5.4",
      L"清回收站" },
};

const wchar_t* weekdayName(int dayOfWeek)
{
    static const wchar_t* const names[7] = { L"日", L"一", L"二", L"三", L"四", L"五", L"六" };
    return names[dayOfWeek % 7];
}

std::wstring ganzhiYear(int year)
{
    static const wchar_t* const stems = L"甲乙丙丁戊己庚辛壬癸";
    static const wchar_t* const branches = L"子丑寅卯辰巳午未申酉戌亥";
    static const wchar_t* const zodiac = L"鼠牛虎兔龙蛇马羊猴鸡狗猪";
    const int stemIndex = ((year - 4) % 10 + 10) % 10;
    const int branchIndex = ((year - 4) % 12 + 12) % 12;
    std::wstring result;
    result.push_back(stems[stemIndex]);
    result.push_back(branches[branchIndex]);
    result.push_back(L'·');
    result.push_back(zodiac[branchIndex]);
    return result;
}

std::wstring prefixZero(int value)
{
    std::wstring text;
    if (value < 10) {
        text.push_back(L'0');
    }
    text += std::to_wstring(value);
    return text;
}

// 4-column tile grid matching the approved home geometry: 64x58 cells, icon 24,
// 8px icon-text gap, rows starting at y=0 and y=58 inside the grid host.
class HomeGridLayout : public Layout {
public:
    void apply(Widget& host) const override
    {
        const float centers[4] = { 34.0f, 98.0f, 162.0f, 226.0f };
        int index = 0;
        for (const auto& child : host.children()) {
            const int col = index % 4;
            const int row = index / 4;
            child->setBounds(Rect{ centers[col] - 32.0f, static_cast<float>(row) * 58.0f, 64.0f, 58.0f });
            ++index;
        }
    }

    Size measure(const Widget&) const override
    {
        return Size{ 264.0f, 116.0f };
    }
};

class WeatherLayout : public Layout {
public:
    static constexpr float kIconSize = 66.0f;

    void apply(Widget& host) const override
    {
        const auto& kids = host.children();
        if (kids.empty()) {
            return;
        }
        kids[0]->setBounds(Rect{ 0.0f, 0.0f, kIconSize, kIconSize });
    }

    Size measure(const Widget&) const override { return Size{ 66.0f, 66.0f }; }
};

} // namespace

class WeatherBox : public Widget {
public:
    WeatherBox()
    {
        const theme::Tokens& t = theme::tokens();
        setLayout(std::make_unique<WeatherLayout>());
        icon_ = add<Icon>(weather_glyph::kCloud, t.textOnAccent);
        icon_->setStrokeWidth(2.3f);
        icon_->setHitTransparent(true);
    }

    void setData(const WeatherData& data)
    {
        const theme::Tokens& t = theme::tokens();
        icon_->setPath(weather_glyph::forCode(data.weatherCode, data.available, data.offline));
        icon_->setColor(data.available ? t.textOnAccent : t.textSecondary);
        invalidate();
    }

    void onMouseEnter() override
    {
        if (onHover_) {
            onHover_(true, absoluteBounds());
        }
    }

    void onMouseLeave() override
    {
        if (onHover_) {
            onHover_(false, Rect{});
        }
    }

    std::function<void(bool, const Rect&)> onHover_;

private:
    Icon* icon_ = nullptr;
};

class HomeLayout : public Layout {
public:
    bool collapsed = false;

    void apply(Widget& host) const override
    {
        auto& kids = host.children();
        if (kids.size() < 10) {
            return;
        }
        Widget* title = kids[0].get();
        Widget* menu = kids[1].get();
        Widget* fold = kids[2].get();
        Widget* clock = kids[3].get();
        Widget* weather = kids[4].get();
        Widget* date = kids[5].get();
        Widget* dividerTop = kids[6].get();
        Widget* grid = kids[7].get();
        Widget* dividerBottom = kids[8].get();
        Widget* addTodo = kids[9].get();

        if (collapsed) {
            title->setVisible(false);
            menu->setVisible(false);
            weather->setVisible(false);
            dividerTop->setVisible(false);
            grid->setVisible(false);
            dividerBottom->setVisible(false);
            addTodo->setVisible(false);
            clock->setVisible(true);
            date->setVisible(true);
            fold->setVisible(true);
            // Collapsed bar: compact time anchored left, date/weekday right-aligned.
            clock->setBounds(Rect{ 12.0f, 8.0f, 82.0f, 48.0f });
            date->setBounds(Rect{ 96.0f, 10.0f, 128.0f, 44.0f });
            fold->setBounds(Rect{ 228.0f, 10.0f, 32.0f, 44.0f });
            return;
        }

        title->setVisible(true);
        menu->setVisible(true);
        fold->setVisible(true);
        clock->setVisible(true);
        weather->setVisible(true);
        date->setVisible(true);
        dividerTop->setVisible(true);
        grid->setVisible(true);
        dividerBottom->setVisible(true);
        addTodo->setVisible(true);

        title->setBounds(Rect{ 16.0f, 8.0f, 180.0f, 30.0f });
        menu->setBounds(Rect{ 209.0f, 8.0f, 24.0f, 30.0f });
        fold->setBounds(Rect{ 232.0f, 8.0f, 28.0f, 30.0f });

        clock->setBounds(Rect{ 8.0f, 42.0f, 192.0f, 58.0f });
        weather->setBounds(Rect{ 194.0f, 32.0f, 66.0f, 66.0f });
        date->setBounds(Rect{ 16.0f, 104.0f, 246.0f, 21.0f });
        dividerTop->setBounds(Rect{ 0.0f, 126.0f, 264.0f, 1.0f });
        grid->setBounds(Rect{ 0.0f, 132.0f, 264.0f, 114.0f });
        dividerBottom->setBounds(Rect{ 0.0f, 250.0f, 264.0f, 1.0f });
        addTodo->setBounds(Rect{ 16.0f, 254.0f, 220.0f, 28.0f });
    }

    Size measure(const Widget&) const override
    {
        return Size{ HomePage::kPanelWidth, collapsed ? HomePage::kCollapsedHeight : HomePage::kPanelHeight };
    }
};

HomePage::HomePage()
{
    const theme::Tokens& t = theme::tokens();

    auto layout = std::make_unique<HomeLayout>();
    homeLayout_ = layout.get();
    setLayout(std::move(layout));

    titleBox_ = add<Widget>();
    titleBox_->setHitTransparent(true);
    titleBox_->setLayout(std::make_unique<HBoxLayout>(6.0f, Padding()));
    auto* titleIcon = titleBox_->add<ImageView>(brand::productIcon());
    titleIcon->setPreferredSize(18.0f, 18.0f);
    title_ = titleBox_->add<Label>(L"桌面助手", Label::TextType::Body);
    title_->setFontSize(12.5f);
    title_->setColor(t.textOnAccent);
    title_->setHitTransparent(true);

    menu_ = add<Menu>(kIconMenu, std::vector<Menu::Item>{
                                    { L"设置", L"settings" },
                                    { L"显示主界面", L"show" },
                                    { L"关于助手", L"about" },
                                    { L"退出", L"exit" },
                                });
    menu_->setTriggerIconSize(14.0f);
    menu_->setOnSelect([this](const std::wstring& key) {
        if (onMenu_) {
            onMenu_(key);
        }
    });

    foldButton_ = add<IconButton>(kIconFoldUp, Button::Kind::Ghost);
    foldButton_->setIconSize(14.0f);
    foldButton_->setOnClicked([this] {
        setCollapsed(!collapsed_);
        if (onToggleFold_) {
            onToggleFold_(collapsed_);
        }
    });

    clock_ = add<Label>(L"10 : 56", Label::TextType::Body);
    clock_->setFontFamily(t.clockFamily);
    clock_->setFontSize(52.0f);
    clock_->setColor(t.textOnAccent);
    clock_->setEllipsis(false);
    clock_->setHitTransparent(true);

    weatherBox_ = add<WeatherBox>();
    weatherBox_->onHover_ = [this](bool hover, const Rect& bounds) {
        if (onWeatherHover_) {
            onWeatherHover_(hover, bounds);
        }
    };
    weatherBox_->setHitTransparent(false);
    weatherBox_->setData(weather_);

    date_ = add<Label>(L"", Label::TextType::Body);
    date_->setFontSize(13.0f);
    date_->setColor(t.textSecondary);
    date_->setEllipsis(false);
    date_->setHitTransparent(true);

    dividerTop_ = add<Divider>();

    grid_ = add<Widget>();
    grid_->setHitTransparent(true);
    grid_->setLayout(std::make_unique<HomeGridLayout>());
    for (int i = 0; i < kTileCount; ++i) {
        auto* tile = grid_->add<Button>(kTiles[i].label, Button::Kind::Ghost);
        tile->setIcon(kTiles[i].icon);
        tile->setLayoutMode(Button::LayoutMode::Vertical);
        tile->setIconSize(24.0f);
        tile->setTextSize(11.0f);
        tile->setIconGap(8.0f);
        tile->setOnClicked([this, i] {
            if (onAction_) {
                onAction_(static_cast<Action>(i));
            }
        });
        tiles_[i] = tile;
    }

    dividerBottom_ = add<Divider>();

    addTodo_ = add<Button>(L"添加待办事项", Button::Kind::Ghost);
    addTodo_->setIcon(kIconPlus);
    addTodo_->setIconSize(16.0f);
    addTodo_->setTextSize(13.0f);
    addTodo_->setIconGap(6.0f);
    addTodo_->setUnderlineOnHover(true);
    addTodo_->setOnClicked([this] {
        if (onAddTodo_) {
            onAddTodo_();
        }
    });

    refreshClock();
}

void HomePage::setCollapsed(bool collapsed)
{
    if (collapsed && onScreenshotHover_) {
        onScreenshotHover_(false, Rect{});
    }
    if (collapsed && onWeatherHover_) {
        onWeatherHover_(false, Rect{});
    }
    collapsed_ = collapsed;
    homeLayout_->collapsed = collapsed;
    foldButton_->setIcon(collapsed ? kIconFoldDown : kIconFoldUp);
    clock_->setFontSize(collapsed ? 24.0f : 52.0f);
    date_->setFontSize(collapsed ? 13.5f : 13.0f);
    date_->setTextAlign(collapsed ? TextAlign::Right : TextAlign::Left);
    refreshClock();
    applyLayout();
    invalidate();
}

void HomePage::setWeather(const WeatherData& data)
{
    weather_ = data;
    if (weatherBox_ != nullptr) {
        weatherBox_->setData(weather_);
    }
}

void HomePage::onMouseEnter()
{
    constexpr int kScreenshotTile = 6;
    if (onScreenshotHover_ && tiles_[kScreenshotTile] != nullptr && page() != nullptr &&
        page()->hoveredWidget() == tiles_[kScreenshotTile]) {
        onScreenshotHover_(true, tiles_[kScreenshotTile]->absoluteBounds());
    }
}

void HomePage::onMouseLeave()
{
    if (onScreenshotHover_) {
        onScreenshotHover_(false, Rect{});
    }
    if (onWeatherHover_) {
        onWeatherHover_(false, Rect{});
    }
}

void HomePage::onClick(Event& event)
{
    if (collapsed_ && event.button == MouseButton::Left && event.x >= 0.0f && event.x < 228.0f &&
        event.y >= 0.0f && event.y <= kCollapsedHeight) {
        event.handled = true;
        setCollapsed(false);
        if (onToggleFold_) {
            onToggleFold_(false);
        }
        return;
    }
    Page::onClick(event);
}

void HomePage::refreshDate()
{
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    const int year = local.tm_year + 1900;
    const int month = local.tm_mon + 1;
    const int day = local.tm_mday;
    if (collapsed_) {
        // Collapsed bar: date + weekday, right-aligned next to the compact clock.
        date_->setText(std::to_wstring(month) + L"月" + std::to_wstring(day) + L"日 星期" +
                       weekdayName(local.tm_wday));
        return;
    }
    std::wstring text = std::to_wstring(month) + L"月" + std::to_wstring(day) + L"日 " + L"星期" +
                        weekdayName(local.tm_wday) + L"  " + ganzhiYear(year);
    const std::wstring lunar = core::lunarDateText(year, month, day);
    if (!lunar.empty()) {
        text += L"·" + lunar;
    }
    date_->setText(text);
}

void HomePage::refreshClock()
{
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    if (collapsed_) {
        clock_->setText(prefixZero(local.tm_hour) + L":" + prefixZero(local.tm_min));
    } else {
        clock_->setText(prefixZero(local.tm_hour) + L" : " + prefixZero(local.tm_min));
    }
    refreshDate();
}

void HomePage::setOnAction(std::function<void(Action)> callback)
{
    onAction_ = std::move(callback);
}

void HomePage::setOnAddTodo(std::function<void()> callback)
{
    onAddTodo_ = std::move(callback);
}

void HomePage::setOnMenu(std::function<void(const std::wstring& key)> callback)
{
    onMenu_ = std::move(callback);
}

void HomePage::setOnToggleFold(std::function<void(bool collapsed)> callback)
{
    onToggleFold_ = std::move(callback);
}

void HomePage::setOnScreenshotHover(std::function<void(bool hover, const ui::Rect& tileBounds)> callback)
{
    onScreenshotHover_ = std::move(callback);
}

void HomePage::setOnWeatherHover(std::function<void(bool hover, const ui::Rect& anchorBounds)> callback)
{
    onWeatherHover_ = std::move(callback);
}

} // namespace app