#include "app/pages/items_page.h"
#include "app/pages/note_palette.h"

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <cwchar>
#include <cwctype>
#include <memory>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#endif

#include "controls/form/search_box.h"
#include "controls/form/rich_text_editor.h"
#include "controls/media/image_strip.h"
#include "controls/navigation/context_menu.h"
#include "controls/navigation/menu.h"
#include "notes/rich_text.h"
#include "render/painter.h"
#include "theme/tokens.h"

namespace app {

using namespace ui;

std::wstring ItemsPage::StringModel::data(int row, int column, ItemRole role) const
{
    (void)column;
    if (role != ItemRole::Display && role != ItemRole::Tooltip) {
        return {};
    }
    if (row < 0 || row >= static_cast<int>(rows.size())) {
        return {};
    }
    return rows[static_cast<std::size_t>(row)];
}

namespace {

const wchar_t* const kColorNames[6] = { L"深蓝", L"暖黄", L"浅绿", L"粉红", L"浅紫", L"橙色" };

std::vector<TextRunFormat> uiFormatsFromCore(const std::wstring& encoded)
{
    std::vector<TextRunFormat> out;
    for (const core::RichTextSpan& span : core::parseRichTextFormat(encoded)) {
        out.push_back(TextRunFormat{ span.start, span.length, span.flags, static_cast<float>(span.fontSize),
                                     span.color });
    }
    return out;
}

std::wstring uiFormatsToCore(const std::vector<TextRunFormat>& formats)
{
    std::vector<core::RichTextSpan> spans;
    spans.reserve(formats.size());
    for (const TextRunFormat& run : formats) {
        spans.push_back(core::RichTextSpan{ run.start, run.length, run.flags,
                                            static_cast<unsigned>(run.fontSize > 0.0f ? run.fontSize + 0.5f : 0.0f),
                                            run.color });
    }
    return core::serializeRichTextFormat(spans);
}

float drawBadge(Painter& painter, float x, float y, float height, const std::wstring& text, Color background,
                Color foreground)
{
    const float width = painter.measureText(text, 9.5f, FontWeight::Medium).width + 10.0f;
    const Rect pill{ x, y, width, height };
    painter.fillRoundRect(pill, 4.0f, background);
    painter.drawText(text, pill, foreground, 9.5f, FontWeight::Medium, TextAlign::Center, TextVAlign::Middle,
                     false);
    return width;
}

std::wstring notePreviewText(const core::NoteItem& note)
{
    std::wstring preview = note.body;
    for (wchar_t& ch : preview) {
        if (ch == L'\n' || ch == L'\r' || ch == L'\t') {
            ch = L' ';
        }
    }
    const std::size_t first = preview.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos) {
        return L"无正文";
    }
    const std::size_t last = preview.find_last_not_of(L" \t\r\n");
    return preview.substr(first, last - first + 1);
}
const core::TodoFilter kFilters[] = { core::TodoFilter::Today, core::TodoFilter::Upcoming, core::TodoFilter::All,
                                      core::TodoFilter::Important, core::TodoFilter::Done,
                                      core::TodoFilter::Trash };
const wchar_t* const kFilterLabels[] = { L"今天", L"即将到来", L"全部任务", L"重要", L"已完成", L"回收站" };
struct RepeatChoice {
    core::TodoRepeat repeat;
    int interval;
};
const RepeatChoice kRepeatChoices[] = {
    { core::TodoRepeat::None, 1 },       { core::TodoRepeat::Daily, 1 },        { core::TodoRepeat::Weekly, 1 },
    { core::TodoRepeat::Biweekly, 1 },   { core::TodoRepeat::Monthly, 1 },      { core::TodoRepeat::MonthlyLast, 1 },
    { core::TodoRepeat::Yearly, 1 },     { core::TodoRepeat::Workdays, 1 },     { core::TodoRepeat::CustomDays, 2 },
    { core::TodoRepeat::CustomDays, 3 }, { core::TodoRepeat::CustomDays, 5 },   { core::TodoRepeat::CustomDays, 7 },
    { core::TodoRepeat::CustomDays, 10 }, { core::TodoRepeat::CustomDays, 14 },
};


std::wstring dateText(int date)
{
    if (date <= 0) {
        return L"";
    }
    int y = 0, m = 0, d = 0;
    core::splitDate(date, y, m, d);
    wchar_t buffer[32];
    swprintf(buffer, 32, L"%04d-%02d-%02d", y, m, d);
    return buffer;
}

std::wstring shortDateText(int date)
{
    if (date <= 0) {
        return L"";
    }
    int y = 0, m = 0, d = 0;
    core::splitDate(date, y, m, d);
    wchar_t buffer[16];
    swprintf(buffer, 16, L"%02d-%02d", m, d);
    return buffer;
}

int weekdayBitForDate(int date)
{
    int y = 0, m = 0, d = 0;
    core::splitDate(date, y, m, d);
    std::tm tm{};
    tm.tm_year = y - 1900;
    tm.tm_mon = m - 1;
    tm.tm_mday = d;
    tm.tm_isdst = -1;
    std::mktime(&tm);
    return (tm.tm_wday + 6) % 7;
}

std::wstring repeatDisplayText(const core::TodoItem& todo)
{
    std::wstring text = core::repeatLabel(todo.repeat, todo.repeatInterval, todo.repeatWeekdays);
    if (todo.repeat != core::TodoRepeat::None && todo.repeatEndDate > 0) {
        text += L" · 至 " + shortDateText(todo.repeatEndDate);
    }
    return text;
}

std::wstring remindLeadText(int minutes)
{
    if (minutes <= 0) {
        return L"";
    }
    if (minutes % 1440 == 0) {
        return L"提前" + std::to_wstring(minutes / 1440) + L"天";
    }
    if (minutes % 60 == 0) {
        return L"提前" + std::to_wstring(minutes / 60) + L"小时";
    }
    return L"提前" + std::to_wstring(minutes) + L"分钟";
}

std::wstring weekdayLabel(int date)
{
    int y = 0, m = 0, d = 0;
    core::splitDate(date, y, m, d);
    std::tm tm{};
    tm.tm_year = y - 1900;
    tm.tm_mon = m - 1;
    tm.tm_mday = d;
    tm.tm_isdst = -1;
    std::mktime(&tm);
    static const wchar_t* const names[7] = { L"周日", L"周一", L"周二", L"周三", L"周四", L"周五", L"周六" };
    return names[tm.tm_wday % 7];
}

std::wstring toLower(std::wstring s)
{
    for (wchar_t& ch : s) {
        ch = static_cast<wchar_t>(std::towlower(ch));
    }
    return s;
}

bool containsNoCase(const std::wstring& haystack, const std::wstring& needle)
{
    if (needle.empty()) {
        return true;
    }
    return toLower(haystack).find(toLower(needle)) != std::wstring::npos;
}

std::wstring trimText(const std::wstring& s)
{
    std::size_t b = 0;
    std::size_t e = s.size();
    while (b < e && std::iswspace(s[b])) ++b;
    while (e > b && std::iswspace(s[e - 1])) --e;
    return s.substr(b, e - b);
}

std::wstring normalizeListName(const std::wstring& raw)
{
    const std::wstring name = trimText(raw);
    return name.empty() ? L"收集箱" : name;
}

std::vector<std::wstring> splitTags(const std::wstring& raw)
{
    std::vector<std::wstring> tags;
    std::wstring token;
    auto flush = [&] {
        const std::wstring value = trimText(token);
        token.clear();
        if (!value.empty() && std::find(tags.begin(), tags.end(), value) == tags.end()) {
            tags.push_back(value);
        }
    };
    for (const wchar_t ch : raw) {
        if (ch == L',' || ch == L'，' || ch == L';' || ch == L'；' || ch == L'、') {
            flush();
        } else {
            token.push_back(ch);
        }
    }
    flush();
    return tags;
}

std::wstring joinTags(const std::vector<std::wstring>& tags)
{
    std::wstring joined;
    for (const std::wstring& tag : tags) {
        if (!joined.empty()) {
            joined += L", ";
        }
        joined += tag;
    }
    return joined;
}

bool parseClock(const std::wstring& raw, std::wstring& normalized)
{
    const std::wstring s = trimText(raw);
    const std::size_t colon = s.find(L':');
    if (colon == std::wstring::npos || colon == 0 || colon + 1 >= s.size()) {
        return false;
    }
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (i == colon) continue;
        if (!std::iswdigit(s[i])) return false;
    }
    int hour = 0;
    int minute = 0;
    try {
        hour = std::stoi(s.substr(0, colon));
        minute = std::stoi(s.substr(colon + 1));
    } catch (...) {
        return false;
    }
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59) {
        return false;
    }
    wchar_t buffer[8];
    swprintf(buffer, 8, L"%02d:%02d", hour, minute);
    normalized = buffer;
    return true;
}

bool parseIsoDate(const std::wstring& token, int& outDate)
{
    if (token.size() != 10 || token[4] != L'-' || token[7] != L'-') {
        return false;
    }
    for (std::size_t i = 0; i < token.size(); ++i) {
        if (i == 4 || i == 7) continue;
        if (!std::iswdigit(token[i])) return false;
    }
    const int y = std::stoi(token.substr(0, 4));
    const int m = std::stoi(token.substr(5, 2));
    const int d = std::stoi(token.substr(8, 2));
    if (y < 2000 || y > 2100 || m < 1 || m > 12 || d < 1 || d > 31) {
        return false;
    }
    outDate = core::makeDate(y, m, d);
    return true;
}

int nextWeekdayDate(int today, int targetWday)
{
    int y = 0, m = 0, d = 0;
    core::splitDate(today, y, m, d);
    std::tm tm{};
    tm.tm_year = y - 1900;
    tm.tm_mon = m - 1;
    tm.tm_mday = d;
    tm.tm_isdst = -1;
    std::mktime(&tm);
    int delta = (targetWday - tm.tm_wday + 7) % 7;
    if (delta == 0) delta = 7;
    return core::addDays(today, delta);
}

std::wstring formatTodoRow(const core::TodoItem& todo)
{
    std::wstring label = todo.done ? L"✓  " : L"○  ";
    if (todo.deletedAt != 0) {
        label = L"×  ";
    }
    if (todo.important) {
        label += L"★ ";
    }
    label += todo.title.empty() ? L"未命名待办" : todo.title;
    if (todo.dueDate != 0) {
        label += L"  " + shortDateText(todo.dueDate);
    }
    if (!todo.reminder.empty()) {
        label += L" " + todo.reminder;
    }
    if (todo.repeat != core::TodoRepeat::None) {
        label += L"  " + core::repeatLabel(todo.repeat, todo.repeatInterval, todo.repeatWeekdays);
    }
    if (!todo.listName.empty() && todo.listName != L"收集箱") {
        label += L"  · " + todo.listName;
    }
    if (!todo.tags.empty()) {
        label += L"  · " + todo.tags;
    }
    if (todo.detail.find(L'\n') != std::wstring::npos) {
        label += L"  …";
    }
    return label;
}

std::wstring formatNoteRow(const core::NoteItem& note)
{
    std::wstring label;
    if (note.pinned) {
        label += L"[置顶] ";
    }
    if (note.sticky) {
        label += note.stickySleep ? L"[睡眠] " : L"[贴桌面] ";
    }
    label += note.title.empty() ? L"无标题便签" : note.title;
    if (!note.images.empty()) {
        label += L" [图" + std::to_wstring(note.images.size()) + L"]";
    }
    if (!note.reminder.empty() && note.reminderDate != 0) {
        label += L"  提醒 " + shortDateText(note.reminderDate) + L" " + note.reminder;
    }
    return label;
}

} // namespace

// 与整个“分类/列表 + 主工作区”面板一体的页签容器：
// 顶部为页签条，当前页签使用与下方面板相同的表面色并与其无缝连通。
class ItemsTabPanel : public Widget {
public:
    explicit ItemsTabPanel(ItemsPage* page) : page_(page)
    {
        setFocusable(true);
        setCursor(CursorShape::Hand);
    }

    void setSelectedIndex(int index)
    {
        if (index < 0 || index >= static_cast<int>(items_.size())) {
            return;
        }
        if (selected_ != index) {
            selected_ = index;
            invalidate();
        }
    }

    void setOnChanged(std::function<void(int)> callback)
    {
        onChanged_ = std::move(callback);
    }

protected:
    void paintSelf(Painter& painter) override
    {
        if (width() <= 0.0f || height() <= 0.0f) {
            return;
        }
        const Color contentColor = Color::rgb(37, 56, 86);
        const Color headerColor = Color::rgb(26, 42, 67);
        const Color borderColor = Color::rgba(160, 195, 240, 46);
        const Color dividerColor = Color::rgba(160, 190, 230, 40);

        // 整块面板表面（内容区颜色），顶部覆盖更深一层的 Tab 条。
        painter.fillRoundRect(Rect{ 0.0f, 0.0f, width(), height() }, 12.0f, contentColor);
        painter.fillRoundRect(Rect{ 0.0f, 0.0f, width(), kHeaderHeight }, 12.0f, headerColor);
        painter.fillRect(Rect{ 0.0f, kHeaderHeight * 0.5f, width(), kHeaderHeight * 0.5f }, headerColor);
        painter.strokeRoundRect(Rect{ 0.5f, 0.5f, width() - 1.0f, height() - 1.0f }, 12.0f, borderColor, 1.0f);
        painter.strokeLine(Point{ 1.0f, kHeaderHeight - 0.5f }, Point{ width() - 1.0f, kHeaderHeight - 0.5f },
                           dividerColor, 1.0f);

        for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
            const Rect tab = tabRect(i);
            const bool isSelected = i == selected_;
            const bool isHover = i == hover_;
            if (isSelected) {
                // 当前页签与内容区同色，底部与内容区连通；分隔线在页签下方断开。
                painter.fillRoundRect(tab, 9.0f, contentColor);
                painter.fillRect(Rect{ tab.x, tab.y + 20.0f, tab.width, tab.height - 20.0f }, contentColor);
                painter.fillRect(Rect{ tab.x + 0.5f, kHeaderHeight - 2.0f, tab.width - 1.0f, 2.0f }, contentColor);
            } else if (isHover) {
                painter.fillRoundRect(Rect{ tab.x, tab.y + 4.0f, tab.width, tab.height - 8.0f }, 8.0f,
                                      Color::rgba(255, 255, 255, 18));
            }
            const Color textColor =
                isSelected ? Color::rgb(246, 251, 255) : (isHover ? theme::tokens().textPrimary : Color::rgb(166, 186, 212));
            painter.drawText(items_[i], Rect{ tab.x, tab.y, tab.width, tab.height - 2.0f }, textColor, 13.0f,
                             isSelected ? FontWeight::Medium : FontWeight::Regular, TextAlign::Center,
                             TextVAlign::Middle, true);
        }
        if (focusVisible()) {
            const Rect tab = tabRect(selected_);
            painter.strokeRoundRect(Rect{ tab.x + 0.5f, tab.y + 0.5f, tab.width - 1.0f, tab.height - 1.0f }, 9.0f,
                                    theme::tokens().focusRing, 1.0f);
        }
    }

    void onMouseMove(Event& event) override
    {
        const int index = indexAt(event.x, event.y);
        if (index != hover_) {
            hover_ = index;
            invalidate();
        }
    }

    void onMouseLeave() override
    {
        if (hover_ != -1) {
            hover_ = -1;
            invalidate();
        }
    }

    void onMouseDown(Event& event) override
    {
        event.handled = true;
    }

    void onClick(Event& event) override
    {
        event.handled = true;
        select(indexAt(event.x, event.y));
    }

    void onKeyDown(Event& event) override
    {
        if (event.key == Key::Left) {
            event.handled = true;
            select(std::max(0, selected_ - 1));
        } else if (event.key == Key::Right) {
            event.handled = true;
            select(std::min(static_cast<int>(items_.size()) - 1, selected_ + 1));
        }
    }

private:
    static constexpr float kHeaderHeight = 44.0f;
    static constexpr float kTabX = 12.0f;
    static constexpr float kTabWidth = 88.0f;
    static constexpr float kTabGap = 4.0f;
    static constexpr float kTabY = 6.0f;
    static constexpr float kTabHeight = 38.0f;

    Rect tabRect(int index) const
    {
        return Rect{ kTabX + static_cast<float>(index) * (kTabWidth + kTabGap), kTabY, kTabWidth, kTabHeight };
    }

    int indexAt(float x, float y) const
    {
        if (y < 0.0f || y >= kHeaderHeight) {
            return -1;
        }
        for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
            const Rect tab = tabRect(i);
            if (x >= tab.x && x < tab.x + tab.width) {
                return i;
            }
        }
        return -1;
    }

    void select(int index)
    {
        if (index < 0 || index >= static_cast<int>(items_.size()) || index == selected_) {
            return;
        }
        selected_ = index;
        invalidate();
        if (onChanged_) {
            onChanged_(index);
        }
    }

    ItemsPage* page_ = nullptr;
    std::vector<std::wstring> items_{ L"待办", L"便签" };
    int selected_ = 0;
    int hover_ = -1;
    std::function<void(int)> onChanged_;
};

const wchar_t* kSvgCalendar = L"M4 5h16v15H4z M4 10h16 M8 3v4 M16 3v4";
const wchar_t* kSvgBell = L"M5 17h14l-2-3V10a5 5 0 0 0-10 0v4z M10 20h4";
const wchar_t* kSvgList = L"M8 6h12 M8 12h12 M8 18h12 M4 6h1 M4 12h1 M4 18h1";
const wchar_t* kSvgClock = L"M5 4h14v16H5z M12 8v5l3 2";
const wchar_t* kSvgPin = L"M9 3h6l-1 6l4 4H6l4-4z M12 13v8";
const wchar_t* kSvgTrash = L"M5 7h14 M9 7V4h6v3 M7 7l1 13h8l1-13";
const wchar_t* kSvgSticky = L"M4 5h16v12H4z M8 21h8 M12 17v4";
const wchar_t* kSvgNote = L"M6 3h9l4 4v14H6z M15 3v4h4 M9 12h7 M9 16h5";
const wchar_t* kSvgStar = L"M12 3l3 6l6 1l-4.5 4.5l1 6.5L12 18l-5.5 3l1-6.5L3 10l6-1z";
const wchar_t* kSvgClose = L"M6 6l12 12 M18 6L6 18";
const wchar_t* kSvgCheckCircle = L"M5 12l4 4L19 6";
const wchar_t* kSvgRestore = L"M4 12h16 M8 8l-4 4l4 4";
const wchar_t* kSvgMore = L"M6 11v2 M12 11v2 M18 11v2";
const wchar_t* kSvgBack = L"M15 5l-7 7l7 7";
const wchar_t* kSvgPlus = L"M12 5v14 M5 12h14";

class ColorSwatchRow : public Widget {
public:
    explicit ColorSwatchRow(int selected = 0) : selected_(selected)
    {
        setFocusable(true);
        setCursor(CursorShape::Hand);
    }

    void setSelected(int index)
    {
        index = std::clamp(index, 0, static_cast<int>(colors_.size()) - 1);
        if (selected_ != index) {
            selected_ = index;
            invalidate();
        }
    }

    void setOnChanged(std::function<void(int)> cb) { onChanged_ = std::move(cb); }

    Size preferredSize() const override { return Size{ 132.0f, 28.0f }; }

protected:
    void paintSelf(Painter& painter) override
    {
        painter.fillRoundRect(Rect{ 0.5f, 0.5f, width() - 1.0f, height() - 1.0f }, 6.0f,
                              Color::rgba(160, 195, 240, 22));
        for (int i = 0; i < static_cast<int>(colors_.size()); ++i) {
            const float cx = 15.0f + static_cast<float>(i) * 19.0f;
            const float cy = height() * 0.5f;
            const Rect dot{ cx - 7.0f, cy - 7.0f, 14.0f, 14.0f };
            painter.fillEllipse(dot, colors_[static_cast<std::size_t>(i)]);
            if (i == selected_) {
                painter.strokeEllipse(Rect{ cx - 9.5f, cy - 9.5f, 19.0f, 19.0f }, Color::rgb(241, 247, 255), 1.5f);
            } else if (i == hover_) {
                painter.strokeEllipse(Rect{ cx - 9.0f, cy - 9.0f, 18.0f, 18.0f }, Color::rgba(230, 240, 255, 120),
                                      1.0f);
            }
        }
    }

    void onMouseMove(Event& event) override
    {
        const int idx = indexAt(event.x);
        if (idx != hover_) {
            hover_ = idx;
            invalidate();
        }
    }

    void onMouseLeave() override
    {
        if (hover_ != -1) {
            hover_ = -1;
            invalidate();
        }
    }

    void onMouseDown(Event& event) override { event.handled = true; }

    void onClick(Event& event) override
    {
        event.handled = true;
        const int idx = indexAt(event.x);
        if (idx >= 0 && idx != selected_) {
            selected_ = idx;
            invalidate();
            if (onChanged_) {
                onChanged_(idx);
            }
        }
    }

private:
    int indexAt(float x) const
    {
        for (int i = 0; i < static_cast<int>(colors_.size()); ++i) {
            const float cx = 15.0f + static_cast<float>(i) * 19.0f;
            if (x >= cx - 10.0f && x <= cx + 10.0f) {
                return i;
            }
        }
        return -1;
    }

    std::vector<Color> colors_{
        Color::rgb(86, 126, 190), Color::rgb(202, 166, 84), Color::rgb(94, 168, 132),
        Color::rgb(198, 108, 138), Color::rgb(134, 114, 186), Color::rgb(205, 130, 78),
    };
    int selected_ = 0;
    int hover_ = -1;
    std::function<void(int)> onChanged_;
};

class FieldChip : public Widget {
public:
    FieldChip(std::wstring iconSvg, std::wstring label) : iconSvg_(std::move(iconSvg)), label_(std::move(label))
    {
        setFocusable(true);
        setCursor(CursorShape::Hand);
    }

    void setValue(std::wstring value, bool active)
    {
        if (value_ == value && active_ == active) {
            return;
        }
        value_ = std::move(value);
        active_ = active;
        invalidate();
    }

    void setOnClicked(std::function<void()> callback)
    {
        onClicked_ = std::move(callback);
    }

    Size preferredSize() const override { return Size{ 120.0f, 26.0f }; }

protected:
    void paintSelf(Painter& painter) override
    {
        const theme::Tokens& t = theme::tokens();
        const Rect card{ 0.5f, 0.5f, width() - 1.0f, height() - 1.0f };
        const Color bg = hover_ ? Color::rgba(160, 195, 240, 44)
                                : (active_ ? Color::rgba(120, 165, 235, 36) : Color::rgba(160, 195, 240, 24));
        painter.fillRoundRect(card, 6.0f, bg);
        painter.strokeRoundRect(card, 6.0f, active_ ? Color::rgba(130, 175, 240, 85) : Color::rgba(160, 195, 240, 42),
                                1.0f);
        const Color iconColor = active_ ? Color::rgb(170, 208, 255) : t.textSecondary;
        painter.drawIcon(iconSvg_, Rect{ 9.0f, (height() - 14.0f) * 0.5f, 14.0f, 14.0f }, iconColor, 1.5f);
        const Color labelColor = t.textSecondary;
        const float lw = painter.measureText(label_, 10.5f, FontWeight::Regular).width;
        painter.drawText(label_, Rect{ 28.0f, 0.0f, lw + 2.0f, height() }, labelColor, 10.5f, FontWeight::Regular,
                         TextAlign::Left, TextVAlign::Middle, false);
        painter.drawText(value_, Rect{ 32.0f + lw, 0.0f, std::max(0.0f, width() - lw - 40.0f), height() },
                         active_ ? Color::rgb(242, 248, 255) : t.textSecondary, 11.0f, FontWeight::Medium,
                         TextAlign::Left, TextVAlign::Middle, true);
    }

    void onMouseEnter() override
    {
        hover_ = true;
        invalidate();
    }

    void onMouseLeave() override
    {
        hover_ = false;
        invalidate();
    }

    void onMouseDown(Event& event) override { event.handled = true; }

    void onClick(Event& event) override
    {
        event.handled = true;
        if (onClicked_) {
            onClicked_();
        }
    }

private:
    std::wstring iconSvg_;
    std::wstring label_;
    std::wstring value_;
    bool active_ = false;
    bool hover_ = false;
    std::function<void()> onClicked_;
};

class PropertyRow : public Widget {
public:
    PropertyRow(std::wstring iconSvg, std::wstring label)
        : iconSvg_(std::move(iconSvg)), label_(std::move(label))
    {
        setFocusable(true);
        setCursor(CursorShape::Hand);
    }

    void setValue(std::wstring value, bool empty)
    {
        if (value_ == value && empty_ == empty) {
            return;
        }
        value_ = std::move(value);
        empty_ = empty;
        invalidate();
    }

    void setOnClicked(std::function<void()> callback) { onClicked_ = std::move(callback); }

    Size preferredSize() const override { return Size{ 140.0f, 30.0f }; }

protected:
    void paintSelf(Painter& painter) override
    {
        const theme::Tokens& t = theme::tokens();
        const Rect card{ 0.5f, 0.5f, width() - 1.0f, height() - 1.0f };
        if (hover_ || pressed_) {
            painter.fillRoundRect(card, 6.0f, Color::rgba(160, 195, 240, pressed_ ? 44 : 28));
        }
        const Color iconColor = empty_ ? t.textTertiary : Color::rgb(166, 202, 246);
        painter.drawIcon(iconSvg_, Rect{ 8.0f, (height() - 14.0f) * 0.5f, 14.0f, 14.0f }, iconColor, 1.5f);
        painter.drawText(label_, Rect{ 26.0f, 0.0f, 30.0f, height() }, t.textTertiary, 10.5f, FontWeight::Regular,
                         TextAlign::Left, TextVAlign::Middle, true);
        const float valueX = 58.0f;
        const float chevronW = 14.0f;
        painter.drawText(value_, Rect{ valueX, 0.0f, std::max(0.0f, width() - valueX - chevronW - 2.0f), height() },
                         empty_ ? t.textTertiary : Color::rgb(236, 244, 255), 11.5f,
                         empty_ ? FontWeight::Regular : FontWeight::Medium, TextAlign::Right, TextVAlign::Middle, true);
        painter.drawIcon(L"M9 5l7 7l-7 7", Rect{ width() - 16.0f, (height() - 12.0f) * 0.5f, 12.0f, 12.0f },
                         t.textTertiary, 1.4f);
    }

    void onMouseEnter() override
    {
        hover_ = true;
        invalidate();
    }

    void onMouseLeave() override
    {
        hover_ = false;
        pressed_ = false;
        invalidate();
    }

    void onMouseDown(Event& event) override
    {
        pressed_ = true;
        event.handled = true;
        invalidate();
    }

    void onMouseUp(Event& event) override
    {
        pressed_ = false;
        invalidate();
        event.handled = true;
    }

    void onClick(Event& event) override
    {
        event.handled = true;
        if (onClicked_) {
            onClicked_();
        }
    }

private:
    std::wstring iconSvg_;
    std::wstring label_;
    std::wstring value_;
    bool empty_ = true;
    bool hover_ = false;
    bool pressed_ = false;
    std::function<void()> onClicked_;
};

// 自绘日期/时间选择浮层：完整月历 + 小时/分钟滚轮列（可点击或滚轮调整任意 00-59）。
class DateTimePickerOverlay : public Widget {
public:
    enum class Mode { DateOnly, DateTime };

    explicit DateTimePickerOverlay(Widget* parent) : parent_(parent)
    {
        setFocusable(true);
        setCursor(CursorShape::Hand);
        setVisible(false);
    }

    void open(Mode mode, int date, int hour, int minute, bool allowClear, std::wstring title = L"")
    {
        mode_ = mode;
        allowClear_ = allowClear;
        title_ = std::move(title);
        const int fallback = core::todayDate();
        int y = 0;
        int m = 0;
        int d = 0;
        if (date > 0) {
            core::splitDate(date, y, m, d);
        }
        if (y <= 0) {
            core::splitDate(fallback, y, m, d);
        }
        year_ = y;
        month_ = std::clamp(m, 1, 12);
        day_ = std::clamp(d, 1, daysInMonth(year_, month_));
        hour_ = std::clamp(hour, 0, 23);
        minute_ = std::clamp(minute, 0, 59);
        const float w = mode_ == Mode::DateTime ? 508.0f : 324.0f;
        const float h = mode_ == Mode::DateTime ? 388.0f : 366.0f;
        const float px = parent_ != nullptr ? std::max(8.0f, (parent_->width() - w) * 0.5f) : 190.0f;
        const float py = parent_ != nullptr ? std::max(8.0f, (parent_->height() - h) * 0.5f) : 60.0f;
        setBounds(Rect{ px, py, w, h });
        hots_.clear();
        setVisible(true);
        invalidate();
    }

    void close()
    {
        if (visible()) {
            setVisible(false);
            hots_.clear();
            invalidate();
        }
    }

    bool isOpen() const { return visible(); }
    void setOnConfirm(std::function<void(int date, int hour, int minute)> cb) { onConfirm_ = std::move(cb); }
    void setOnClear(std::function<void()> cb) { onClear_ = std::move(cb); }

protected:
    void paintSelf(Painter& painter) override
    {
        hots_.clear();
        if (width() <= 0.0f || height() <= 0.0f) {
            return;
        }
        const theme::Tokens& t = theme::tokens();
        const float w = width();
        const float h = height();
        painter.fillRoundRect(Rect{ 0.0f, 0.0f, w, h }, 12.0f, Color::rgb(24, 39, 62));
        painter.strokeRoundRect(Rect{ 0.5f, 0.5f, w - 1.0f, h - 1.0f }, 12.0f, Color::rgba(135, 175, 235, 95), 1.0f);
        const std::wstring heading = !title_.empty() ? title_ : (mode_ == Mode::DateTime ? L"选择日期与时间" : L"选择日期");
        painter.drawText(heading, Rect{ 16.0f, 10.0f, w - 32.0f, 24.0f }, Color::rgb(242, 248, 255), 12.5f,
                         FontWeight::Medium, TextAlign::Left, TextVAlign::Middle, true);

        const float calX = 16.0f;
        const float calW = mode_ == Mode::DateTime ? 272.0f : w - 32.0f;
        const float calY = 44.0f;
        const Rect prev{ calX, calY, 26.0f, 24.0f };
        const Rect next{ calX + calW - 26.0f, calY, 26.0f, 24.0f };
        painter.fillRoundRect(prev, 5.0f, Color::rgba(160, 195, 240, 26));
        painter.fillRoundRect(next, 5.0f, Color::rgba(160, 195, 240, 26));
        painter.drawText(L"‹", prev, t.textPrimary, 15.0f, FontWeight::Medium, TextAlign::Center, TextVAlign::Middle,
                         false);
        painter.drawText(L"›", next, t.textPrimary, 15.0f, FontWeight::Medium, TextAlign::Center, TextVAlign::Middle,
                         false);
        hots_.push_back(Hot{ prev, 1, 0 });
        hots_.push_back(Hot{ next, 2, 0 });
        const std::wstring monthLabel = std::to_wstring(year_) + L"年" + std::to_wstring(month_) + L"月";
        painter.drawText(monthLabel, Rect{ calX + 30.0f, calY, calW - 60.0f, 24.0f }, Color::rgb(242, 248, 255),
                         12.0f, FontWeight::Medium, TextAlign::Center, TextVAlign::Middle, false);

        const float cellW = calW / 7.0f;
        const float weekY = calY + 28.0f;
        const wchar_t* weekdays[] = { L"一", L"二", L"三", L"四", L"五", L"六", L"日" };
        for (int i = 0; i < 7; ++i) {
            painter.drawText(weekdays[i], Rect{ calX + i * cellW, weekY, cellW, 18.0f }, t.textTertiary, 10.0f,
                             FontWeight::Regular, TextAlign::Center, TextVAlign::Middle, false);
        }
        const float gridY = weekY + 22.0f;
        const float cellH = 28.0f;
        int todayY = 0;
        int todayM = 0;
        int todayD = 0;
        core::splitDate(core::todayDate(), todayY, todayM, todayD);
        const int dim = daysInMonth(year_, month_);
        const int firstMonday = weekdayMonday(year_, month_, 1);
        for (int row = 0; row < 6; ++row) {
            for (int col = 0; col < 7; ++col) {
                const int d = row * 7 + col - firstMonday + 1;
                if (d < 1 || d > dim) {
                    continue;
                }
                const Rect cell{ calX + col * cellW, gridY + row * cellH, cellW, cellH };
                const bool selected = d == day_;
                const bool isToday = year_ == todayY && month_ == todayM && d == todayD;
                const float cx = cell.x + cell.width * 0.5f;
                const float cy = cell.y + cell.height * 0.5f;
                if (selected) {
                    painter.fillEllipse(Rect{ cx - 12.0f, cy - 12.0f, 24.0f, 24.0f }, t.accent);
                } else if (isToday) {
                    painter.strokeEllipse(Rect{ cx - 12.0f, cy - 12.0f, 24.0f, 24.0f }, t.accent, 1.2f);
                }
                const Color dc = selected ? t.textOnAccent : (isToday ? Color::rgb(190, 220, 255) : t.textPrimary);
                painter.drawText(std::to_wstring(d), cell, dc, 11.5f, selected ? FontWeight::Medium : FontWeight::Regular,
                                 TextAlign::Center, TextVAlign::Middle, false);
                hots_.push_back(Hot{ cell, 3, d });
            }
        }
        // 快捷日期
        const float quickY = gridY + 6.0f * cellH + 10.0f;
        const wchar_t* quickLabels[] = { L"今天", L"明天", L"下周一" };
        float qx = calX;
        for (int i = 0; i < 3; ++i) {
            const float qw = 56.0f;
            const Rect chip{ qx, quickY, qw, 24.0f };
            painter.fillRoundRect(chip, 6.0f, Color::rgba(160, 195, 240, 24));
            painter.drawText(quickLabels[i], chip, t.textSecondary, 10.5f, FontWeight::Regular, TextAlign::Center,
                             TextVAlign::Middle, false);
            hots_.push_back(Hot{ chip, 7 + i, 0 });
            qx += qw + 8.0f;
        }

        if (mode_ == Mode::DateTime) {
            const float tx = 312.0f;
            painter.strokeLine(Point{ tx - 12.0f, 46.0f }, Point{ tx - 12.0f, h - 54.0f }, t.divider, 1.0f);
            painter.drawText(L"时", Rect{ tx + 8.0f, 46.0f, 74.0f, 18.0f }, t.textTertiary, 10.0f, FontWeight::Regular,
                             TextAlign::Center, TextVAlign::Middle, false);
            painter.drawText(L"分", Rect{ tx + 90.0f, 46.0f, 74.0f, 18.0f }, t.textTertiary, 10.0f, FontWeight::Regular,
                             TextAlign::Center, TextVAlign::Middle, false);
            const float wheelTop = 68.0f;
            const float rowH = 32.0f;
            for (int c = 0; c < 2; ++c) {
                const int current = c == 0 ? hour_ : minute_;
                const int count = c == 0 ? 24 : 60;
                const float colX = tx + (c == 0 ? 8.0f : 90.0f);
                const float colW = 74.0f;
                for (int k = -2; k <= 2; ++k) {
                    int v = (current + k) % count;
                    if (v < 0) {
                        v += count;
                    }
                    const Rect row{ colX, wheelTop + (k + 2) * rowH, colW, rowH - 2.0f };
                    if (k == 0) {
                        painter.fillRoundRect(row, 7.0f, Color::rgba(110, 160, 235, 72));
                    }
                    wchar_t buf[8];
                    swprintf_s(buf, L"%02d", v);
                    painter.drawText(buf, row, k == 0 ? Color::rgb(244, 250, 255) : t.textSecondary,
                                     k == 0 ? 13.0f : 11.5f, k == 0 ? FontWeight::Medium : FontWeight::Regular,
                                     TextAlign::Center, TextVAlign::Middle, false);
                    hots_.push_back(Hot{ row, c == 0 ? 10 : 11, v });
                }
            }
            painter.drawText(L"点击数字或滚轮调整", Rect{ tx + 4.0f, wheelTop + 5.0f * rowH + 4.0f, 168.0f, 18.0f },
                             t.textTertiary, 9.5f, FontWeight::Regular, TextAlign::Center, TextVAlign::Middle, false);
        }

        // 底部按钮
        const float btnY = h - 38.0f;
        if (allowClear_) {
            const Rect clearBtn{ 16.0f, btnY, 56.0f, 26.0f };
            painter.fillRoundRect(clearBtn, 6.0f, Color::rgba(160, 195, 240, 28));
            painter.drawText(L"清除", clearBtn, t.textSecondary, 10.5f, FontWeight::Medium, TextAlign::Center,
                             TextVAlign::Middle, false);
            hots_.push_back(Hot{ clearBtn, 4, 0 });
        }
        const Rect cancelBtn{ w - 132.0f, btnY, 56.0f, 26.0f };
        const Rect okBtn{ w - 72.0f, btnY, 56.0f, 26.0f };
        painter.fillRoundRect(cancelBtn, 6.0f, Color::rgba(160, 195, 240, 28));
        painter.drawText(L"取消", cancelBtn, t.textSecondary, 10.5f, FontWeight::Medium, TextAlign::Center,
                         TextVAlign::Middle, false);
        painter.fillRoundRect(okBtn, 6.0f, t.accent);
        painter.drawText(L"确定", okBtn, t.textOnAccent, 10.5f, FontWeight::Medium, TextAlign::Center,
                         TextVAlign::Middle, false);
        hots_.push_back(Hot{ cancelBtn, 5, 0 });
        hots_.push_back(Hot{ okBtn, 6, 0 });
    }

    void onMouseDown(Event& event) override { event.handled = true; }

    void onClick(Event& event) override
    {
        event.handled = true;
        Hot* hit = nullptr;
        for (Hot& hot : hots_) {
            if (event.x >= hot.rect.x && event.x < hot.rect.x + hot.rect.width && event.y >= hot.rect.y &&
                event.y < hot.rect.y + hot.rect.height) {
                hit = &hot;
                break;
            }
        }
        if (hit == nullptr) {
            return;
        }
        switch (hit->action) {
        case 1:
            month_ -= 1;
            if (month_ < 1) {
                month_ = 12;
                year_ -= 1;
            }
            day_ = std::min(day_, daysInMonth(year_, month_));
            invalidate();
            break;
        case 2:
            month_ += 1;
            if (month_ > 12) {
                month_ = 1;
                year_ += 1;
            }
            day_ = std::min(day_, daysInMonth(year_, month_));
            invalidate();
            break;
        case 3:
            day_ = hit->value;
            invalidate();
            break;
        case 4:
            close();
            if (onClear_) {
                onClear_();
            }
            break;
        case 5:
            close();
            break;
        case 6:
            confirm();
            break;
        case 7:
        case 8:
        case 9: {
            const int today = core::todayDate();
            int quickDate = today;
            if (hit->action == 8) {
                quickDate = core::addDays(today, 1);
            } else if (hit->action == 9) {
                int diff = 7 - weekdayMondayFromDate(today);
                quickDate = core::addDays(today, diff);
            }
            int y = 0;
            int m = 0;
            int d = 0;
            core::splitDate(quickDate, y, m, d);
            year_ = y;
            month_ = m;
            day_ = d;
            if (mode_ == Mode::DateOnly) {
                confirm();
            } else {
                invalidate();
            }
            break;
        }
        case 10:
            hour_ = hit->value;
            invalidate();
            break;
        case 11:
            minute_ = hit->value;
            invalidate();
            break;
        default:
            break;
        }
    }

    void onWheel(Event& event) override
    {
        if (mode_ != Mode::DateTime) {
            return;
        }
        const float wheelTop = 68.0f;
        const float rowH = 32.0f;
        if (event.y < wheelTop || event.y >= wheelTop + 5.0f * rowH) {
            return;
        }
        const int delta = event.wheelDelta > 0 ? -1 : 1;
        if (event.x >= 320.0f && event.x < 394.0f) {
            hour_ = (hour_ + delta + 24) % 24;
            invalidate();
            event.handled = true;
        } else if (event.x >= 402.0f && event.x < 476.0f) {
            minute_ = (minute_ + delta + 60) % 60;
            invalidate();
            event.handled = true;
        }
    }

    void onKeyDown(Event& event) override
    {
        if (event.key == Key::Escape) {
            event.handled = true;
            close();
        } else if (event.key == Key::Enter) {
            event.handled = true;
            confirm();
        }
    }

private:
    struct Hot {
        Rect rect;
        int action = 0;
        int value = 0;
    };

    static int daysInMonth(int year, int month)
    {
        static const int days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
        if (month == 2) {
            const bool leap = (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
            return leap ? 29 : 28;
        }
        return days[std::clamp(month, 1, 12) - 1];
    }

    static int weekdaySunday(int year, int month, int day)
    {
        static const int table[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
        if (month < 3) {
            year -= 1;
        }
        return (year + year / 4 - year / 100 + year / 400 + table[std::clamp(month, 1, 12) - 1] + day) % 7;
    }

    static int weekdayMonday(int year, int month, int day)
    {
        return (weekdaySunday(year, month, day) + 6) % 7;
    }

    static int weekdayMondayFromDate(int date)
    {
        int y = 0;
        int m = 0;
        int d = 0;
        core::splitDate(date, y, m, d);
        return weekdayMonday(y, m, d);
    }

    void confirm()
    {
        const int date = core::makeDate(year_, month_, day_);
        const int h = hour_;
        const int m = minute_;
        close();
        if (onConfirm_) {
            onConfirm_(date, h, m);
        }
    }

    Widget* parent_ = nullptr;
    Mode mode_ = Mode::DateOnly;
    bool allowClear_ = true;
    std::wstring title_;
    int year_ = 2026;
    int month_ = 1;
    int day_ = 1;
    int hour_ = 9;
    int minute_ = 0;
    std::vector<Hot> hots_;
    std::function<void(int, int, int)> onConfirm_;
    std::function<void()> onClear_;
};

// 属性行弹层：清单单选 / 标签多选，底部内嵌“新建…”输入框，回车即可创建并应用。
class PropertyPickerOverlay : public Widget {
public:
    enum class Mode { List, Tags, Weekdays, Number, History };

    explicit PropertyPickerOverlay(Widget* parent) : parent_(parent)
    {
        setFocusable(true);
        setVisible(false);
        input_ = add<Input>();
        input_->setMaxLength(24);
        input_->setOnSubmit([this](const std::wstring& value) { commitNew(value); });
    }

    void open(Mode mode, const Rect& anchor, std::vector<std::wstring> options, std::set<std::wstring> selected)
    {
        mode_ = mode;
        options_ = std::move(options);
        selected_ = std::move(selected);
        shown_ = std::min<int>(static_cast<int>(options_.size()), 8);
        const bool weekdayMode = mode_ == Mode::Weekdays;
        const bool numberMode = mode_ == Mode::Number;
        const bool historyMode = mode_ == Mode::History;
        const bool showInput = !weekdayMode && !historyMode;
        const float w = 256.0f;
        const float h = 46.0f + static_cast<float>(shown_) * 30.0f +
                        (showInput ? (numberMode ? 70.0f : 46.0f) : 12.0f);
        const float parentW = parent_ != nullptr ? parent_->width() : 900.0f;
        const float parentH = parent_ != nullptr ? parent_->height() : 560.0f;
        float x = std::clamp(anchor.x, 8.0f, std::max(8.0f, parentW - w - 8.0f));
        float y = anchor.y + anchor.height + 4.0f;
        if (y + h > parentH - 8.0f) {
            y = std::max(8.0f, anchor.y - h - 4.0f);
        }
        setBounds(Rect{ x, y, w, h });
        input_->setMaxLength(numberMode ? 3 : 24);
        input_->setPlaceholder(mode_ == Mode::List ? L"新建清单，回车添加"
                              : (mode_ == Mode::Number ? L"输入天数（1-365），回车确认" : L"新建标签，回车添加"));
        input_->setText(L"");
        input_->setBounds(Rect{ 12.0f, h - 38.0f, w - 24.0f, 28.0f });
        input_->setVisible(showInput);
        setVisible(true);
        invalidate();
    }

    void close()
    {
        if (visible()) {
            setVisible(false);
            if (input_ != nullptr) {
                input_->setVisible(false);
            }
            hots_.clear();
            invalidate();
        }
    }

    bool isOpen() const { return visible(); }
    Mode mode() const { return mode_; }
    void setOnPickList(std::function<void(const std::wstring&)> cb) { onPickList_ = std::move(cb); }
    void setOnTagsChanged(std::function<void(const std::vector<std::wstring>&)> cb) { onTagsChanged_ = std::move(cb); }
    void setOnNumberPicked(std::function<void(int)> cb) { onNumberPicked_ = std::move(cb); }

protected:
    void paintSelf(Painter& painter) override
    {
        hots_.clear();
        const theme::Tokens& t = theme::tokens();
        const float w = width();
        const float h = height();
        painter.fillRoundRect(Rect{ 0.0f, 0.0f, w, h }, 12.0f, Color::rgb(24, 39, 62));
        painter.strokeRoundRect(Rect{ 0.5f, 0.5f, w - 1.0f, h - 1.0f }, 12.0f, Color::rgba(135, 175, 235, 95), 1.0f);
        const std::wstring heading = mode_ == Mode::List ? L"选择清单"
                                                    : (mode_ == Mode::Weekdays ? L"选择重复星期"
                                                    : (mode_ == Mode::Number ? L"每 N 天重复"
                                                    : (mode_ == Mode::History ? L"通知历史" : L"选择标签")));
        painter.drawText(heading, Rect{ 14.0f, 10.0f, w - 80.0f, 24.0f }, Color::rgb(242, 248, 255), 12.5f,
                         FontWeight::Medium, TextAlign::Left, TextVAlign::Middle, true);
        const Rect done{ w - 62.0f, 10.0f, 48.0f, 24.0f };
        painter.fillRoundRect(done, 6.0f, Color::rgba(160, 195, 240, 30));
        painter.drawText(L"完成", done, t.textSecondary, 10.5f, FontWeight::Medium, TextAlign::Center,
                         TextVAlign::Middle, false);
        hots_.push_back(Hot{ done, 1, 0 });
        if (options_.empty()) {
            const std::wstring emptyHint =
                mode_ == Mode::Number ? L"输入 1-365 天，按回车应用"
                : (mode_ == Mode::History ? L"暂无通知记录"
                : (mode_ == Mode::List ? L"暂无清单，可在下方新建" : L"暂无标签，可在下方新建"));
            painter.drawText(emptyHint,
                             Rect{ 14.0f, 42.0f, w - 28.0f, 26.0f }, t.textTertiary, 10.5f, FontWeight::Regular,
                             TextAlign::Left, TextVAlign::Middle, false);
        }
        for (int i = 0; i < shown_; ++i) {
            const std::wstring& label = options_[static_cast<std::size_t>(i)];
            const Rect row{ 10.0f, 42.0f + static_cast<float>(i) * 30.0f, w - 20.0f, 28.0f };
            const bool selected = mode_ != Mode::History && selected_.count(label) != 0;
            const bool history = mode_ == Mode::History;
            if (selected) {
                painter.fillRoundRect(row, 6.0f, Color::rgba(96, 152, 238, 70));
            }
            const Rect box{ row.x + 8.0f, row.y + 7.0f, 14.0f, 14.0f };
            if (!history) {
                if (selected) {
                    painter.fillRoundRect(box, 3.0f, t.accent);
                    painter.drawText(L"✓", box, t.textOnAccent, 9.0f, FontWeight::Medium, TextAlign::Center,
                                     TextVAlign::Middle, false);
                } else {
                    painter.strokeRoundRect(box, 3.0f, Color::rgba(160, 195, 240, 110), 1.0f);
                }
            }
            painter.drawText(label, Rect{ history ? row.x + 10.0f : row.x + 30.0f, row.y,
                                          history ? row.width - 16.0f : row.width - 38.0f, row.height },
                             selected ? Color::rgb(245, 250, 255) : t.textPrimary, history ? 10.0f : 11.5f,
                             FontWeight::Regular, TextAlign::Left, TextVAlign::Middle, true);
            hots_.push_back(Hot{ row, 2, i });
        }
        if (static_cast<int>(options_.size()) > shown_) {
            painter.drawText(L"…还有 " + std::to_wstring(options_.size() - shown_) + L" 项",
                             Rect{ 14.0f, 42.0f + static_cast<float>(shown_) * 30.0f - 24.0f, w - 28.0f, 20.0f },
                             t.textTertiary, 10.0f, FontWeight::Regular, TextAlign::Left, TextVAlign::Middle, false);
        }
    }

    void onMouseDown(Event& event) override { event.handled = true; }

    void onClick(Event& event) override
    {
        event.handled = true;
        Hot* hit = nullptr;
        for (Hot& hot : hots_) {
            if (event.x >= hot.rect.x && event.x < hot.rect.x + hot.rect.width && event.y >= hot.rect.y &&
                event.y < hot.rect.y + hot.rect.height) {
                hit = &hot;
                break;
            }
        }
        if (hit == nullptr) {
            return;
        }
        if (hit->action == 1) {
            close();
            return;
        }
        if (hit->action == 2 && hit->value >= 0 && hit->value < static_cast<int>(options_.size())) {
            const std::wstring label = options_[static_cast<std::size_t>(hit->value)];
            if (mode_ == Mode::History) {
                close();
                return;
            }
            if (mode_ == Mode::List) {
                close();
                if (onPickList_) {
                    onPickList_(label);
                }
            } else {
                if (selected_.count(label) != 0) {
                    selected_.erase(label);
                } else {
                    selected_.insert(label);
                }
                if (onTagsChanged_) {
                    onTagsChanged_(selectedVector());
                }
                invalidate();
            }
        }
    }

    void onKeyDown(Event& event) override
    {
        if (event.key == Key::Escape) {
            event.handled = true;
            close();
        }
    }

private:
    struct Hot {
        Rect rect;
        int action = 0;
        int value = 0;
    };

    std::vector<std::wstring> selectedVector() const
    {
        std::vector<std::wstring> result;
        for (const std::wstring& option : options_) {
            if (selected_.count(option) != 0) {
                result.push_back(option);
            }
        }
        return result;
    }

    void commitNew(const std::wstring& raw)
    {
        std::wstring value = trimText(raw);
        if (input_ != nullptr) {
            input_->setText(L"");
        }
        if (value.empty()) {
            return;
        }
        if (mode_ == Mode::Number) {
            const int days = std::clamp(static_cast<int>(std::wcstol(value.c_str(), nullptr, 10)), 1, 365);
            close();
            if (onNumberPicked_) {
                onNumberPicked_(days);
            }
            return;
        }
        if (mode_ == Mode::List) {
            close();
            if (onPickList_) {
                onPickList_(value);
            }
            return;
        }
        if (std::find(options_.begin(), options_.end(), value) == options_.end()) {
            options_.push_back(value);
            shown_ = std::min<int>(static_cast<int>(options_.size()), 8);
        }
        selected_.insert(value);
        if (onTagsChanged_) {
            onTagsChanged_(selectedVector());
        }
        invalidate();
    }

    Widget* parent_ = nullptr;
    Mode mode_ = Mode::List;
    std::vector<std::wstring> options_;
    std::set<std::wstring> selected_;
    int shown_ = 0;
    Input* input_ = nullptr;
    std::vector<Hot> hots_;
    std::function<void(const std::wstring&)> onPickList_;
    std::function<void(const std::vector<std::wstring>&)> onTagsChanged_;
    std::function<void(int)> onNumberPicked_;
};

namespace {

class ItemsLayout : public Layout {
public:
    ItemsLayout(ItemsPage* page, ItemsTabPanel* tabPanel, Divider* leftDivider, Divider* rightDivider, SearchBox* search,
                VirtualList* filterList, VirtualList* noteList, Button* clearDate, Input* todoInput,
                Button* addTodo, VirtualList* todoList, Input* todoTitle, TextArea* todoDetail, PropertyRow* todoListRow,
                Input* todoTime, Select* todoRepeat, Button* todoToggle, Button* todoImportant,
                Button* todoDelete, Button* todoPinDate, Button* todoReminder, Button* todoToNote,
                PropertyRow* todoTagsRow, Label* todoHint,
                Input* todoSubtaskInput, Button* addSubtask, Button* deleteSubtask, Button* todoUndo,
                VirtualList* subtaskList, Button* addNote, Input* noteTitle, TextArea* noteBody, Button* noteColor,
                Button* notePin, Button* noteRemind, Button* noteClearReminder, Button* deleteNote, Menu* noteMore,
                Button* noteTrash, Button* noteToTodo, Button* noteSticky, Button* noteUndo, RichTextEditor* noteEditor,
                Button* noteRemoveImage, ImageStrip* noteImages, Input* noteTime,
                Label* noteHint, Label* calInfo, Label* weather, Calendar* calendar, Button* batchMode,
                Button* batchSelectAll, Button* batchDone, Button* batchImportant, Button* batchDelete,
                Label* batchHint, Label* todoHeader, Label* subtaskHeader, Button* todoBack, Menu* todoMore,
                PropertyRow* dateRow, PropertyRow* remindRow, PropertyRow* repeatRow,
                Select* quickDate, Select* quickRemind, Select* quickList, Select* noteFilterSelect,
                Select* noteColorSelect, FieldChip* quickDateChip, FieldChip* quickRemindChip,
                ColorSwatchRow* noteColorDots)
        : page_(page), tabPanel_(tabPanel), leftDivider_(leftDivider), rightDivider_(rightDivider), search_(search),
          filterList_(filterList), noteList_(noteList), clearDate_(clearDate), todoInput_(todoInput),
          addTodo_(addTodo), todoList_(todoList), todoTitle_(todoTitle), todoDetail_(todoDetail),
          todoListRow_(todoListRow), todoTime_(todoTime), todoRepeat_(todoRepeat), todoToggle_(todoToggle),
          todoImportant_(todoImportant), todoDelete_(todoDelete), todoPinDate_(todoPinDate),
          todoReminder_(todoReminder), todoToNote_(todoToNote), todoTagsRow_(todoTagsRow), todoHint_(todoHint),
          todoSubtaskInput_(todoSubtaskInput), addSubtask_(addSubtask), deleteSubtask_(deleteSubtask),
          todoUndo_(todoUndo), subtaskList_(subtaskList), addNote_(addNote), noteTitle_(noteTitle),
          noteBody_(noteBody), noteColor_(noteColor), notePin_(notePin), noteRemind_(noteRemind),
          noteClearReminder_(noteClearReminder), deleteNote_(deleteNote), noteMore_(noteMore), noteTrash_(noteTrash),
          noteToTodo_(noteToTodo), noteSticky_(noteSticky), noteUndo_(noteUndo), noteEditor_(noteEditor),
          noteRemoveImage_(noteRemoveImage), noteImages_(noteImages), noteTime_(noteTime),
          noteHint_(noteHint), calInfo_(calInfo), weather_(weather), calendar_(calendar), batchMode_(batchMode),
          batchSelectAll_(batchSelectAll), batchDone_(batchDone), batchImportant_(batchImportant),
          batchDelete_(batchDelete), batchHint_(batchHint), todoHeader_(todoHeader), subtaskHeader_(subtaskHeader),
          todoBack_(todoBack), todoMore_(todoMore), dateRow_(dateRow), remindRow_(remindRow), repeatRow_(repeatRow),
          quickDate_(quickDate), quickRemind_(quickRemind), quickList_(quickList),
          noteFilterSelect_(noteFilterSelect), noteColorSelect_(noteColorSelect), quickDateChip_(quickDateChip),
          quickRemindChip_(quickRemindChip), noteColorDots_(noteColorDots)
    {
        (void)page_;
    }

    void apply(Widget& host) const override
    {
        const float h = host.height();
        const float lx = 16.0f;
        const float lw = 168.0f;
        const float cx = 214.0f;
        const float cw = 406.0f;
        const float rx = 648.0f;
        const float rw = 236.0f;
        // 整块“分类/列表 + 主工作区”面板容器，顶部页签与其一体。
        tabPanel_->setBounds(Rect{ 8.0f, 0.0f, 620.0f, std::max(0.0f, h - 4.0f) });
        const bool todoTab = page_ != nullptr && page_->activeTab() == 0;
        search_->setBounds(Rect{ lx, 53.0f, todoTab ? lw : lw - 60.0f, 32.0f });
        addNote_->setBounds(Rect{ lx + lw - 56.0f, 54.0f, 56.0f, 30.0f });
        leftDivider_->setBounds(Rect{ 198.0f, 44.0f, 1.0f, std::max(0.0f, h - 44.0f) });
        rightDivider_->setBounds(Rect{ 636.0f, 0.0f, 1.0f, h });
        filterList_->setBounds(Rect{ lx, 92.0f, lw, h - 132.0f });
        clearDate_->setBounds(Rect{ lx, h - 34.0f, lw, 24.0f });
        batchMode_->setBounds(Rect{ cx + cw - 76.0f, 54.0f, 76.0f, 26.0f });

        // 待办：默认列表视图，列表占满中间区；属性选择器在快速添加栏下方。
        todoHeader_->setBounds(Rect{ cx, 54.0f, cw - 84.0f, 30.0f });
        todoInput_->setBounds(Rect{ cx, 90.0f, cw - 42.0f, 34.0f });
        addTodo_->setBounds(Rect{ cx + cw - 34.0f, 90.0f, 34.0f, 34.0f });
        quickDateChip_->setBounds(Rect{ cx, 130.0f, 116.0f, 26.0f });
        quickRemindChip_->setBounds(Rect{ cx + 122.0f, 130.0f, 130.0f, 26.0f });
        quickList_->setBounds(Rect{ cx + 258.0f, 130.0f, cw - 258.0f, 26.0f });
        todoList_->setBounds(Rect{ cx, 162.0f, cw, h - 206.0f });
        todoHint_->setBounds(Rect{ cx, h - 36.0f, 220.0f, 26.0f });
        todoUndo_->setBounds(Rect{ cx + 228.0f, h - 36.0f, 54.0f, 26.0f });

        // 待办详情视图（同一中间区域，返回后回到列表）
        todoBack_->setBounds(Rect{ cx, 52.0f, 30.0f, 28.0f });
        todoToggle_->setBounds(Rect{ cx + 34.0f, 52.0f, 72.0f, 28.0f });
        todoTitle_->setBounds(Rect{ cx + 112.0f, 52.0f, cw - 184.0f, 30.0f });
        todoImportant_->setBounds(Rect{ cx + cw - 64.0f, 54.0f, 28.0f, 26.0f });
        todoMore_->setBounds(Rect{ cx + cw - 32.0f, 52.0f, 28.0f, 28.0f });
        todoDetail_->setBounds(Rect{ cx, 86.0f, cw, 74.0f });
        dateRow_->setBounds(Rect{ cx, 164.0f, 124.0f, 30.0f });
        remindRow_->setBounds(Rect{ cx + 130.0f, 164.0f, 156.0f, 30.0f });
        repeatRow_->setBounds(Rect{ cx + 292.0f, 164.0f, cw - 292.0f, 30.0f });
        todoPinDate_->setBounds(Rect{ -200.0f, 0.0f, 1.0f, 1.0f });
        todoReminder_->setBounds(Rect{ -200.0f, 0.0f, 1.0f, 1.0f });
        todoTime_->setBounds(Rect{ -200.0f, 0.0f, 1.0f, 1.0f });
        todoRepeat_->setBounds(Rect{ -200.0f, 0.0f, 1.0f, 1.0f });
        todoListRow_->setBounds(Rect{ cx, 198.0f, 134.0f, 30.0f });
        todoTagsRow_->setBounds(Rect{ cx + 142.0f, 198.0f, cw - 142.0f, 30.0f });
        todoSubtaskInput_->setBounds(Rect{ cx, 236.0f, cw - 72.0f, 28.0f });
        addSubtask_->setBounds(Rect{ cx + cw - 68.0f, 236.0f, 28.0f, 28.0f });
        deleteSubtask_->setBounds(Rect{ cx + cw - 34.0f, 236.0f, 28.0f, 28.0f });
        subtaskHeader_->setBounds(Rect{ cx, 270.0f, cw, 20.0f });
        subtaskList_->setBounds(Rect{ cx, 292.0f, cw, h - 340.0f });
        todoToNote_->setBounds(Rect{ -200.0f, 0.0f, 1.0f, 1.0f });
        todoDelete_->setBounds(Rect{ -200.0f, 0.0f, 1.0f, 1.0f });

        // 批量模式
        batchHint_->setBounds(Rect{ cx, 56.0f, cw - 84.0f, 28.0f });
        batchSelectAll_->setBounds(Rect{ cx, h - 44.0f, 92.0f, 30.0f });
        batchDone_->setBounds(Rect{ cx + 98.0f, h - 44.0f, 76.0f, 30.0f });
        batchImportant_->setBounds(Rect{ cx + 180.0f, h - 44.0f, 86.0f, 30.0f });
        batchDelete_->setBounds(Rect{ cx + 272.0f, h - 44.0f, 134.0f, 30.0f });

        // 便签：左侧筛选 + 列表，中间整块编辑器。
        noteFilterSelect_->setBounds(Rect{ lx, 92.0f, lw, 28.0f });
        noteList_->setBounds(Rect{ lx, 126.0f, lw, h - 138.0f });
        noteTitle_->setBounds(Rect{ cx, 52.0f, 224.0f, 32.0f });
        notePin_->setBounds(Rect{ cx + 230.0f, 54.0f, 28.0f, 26.0f });
        noteSticky_->setBounds(Rect{ cx + 262.0f, 54.0f, 28.0f, 26.0f });
        deleteNote_->setBounds(Rect{ cx + cw - 34.0f, 54.0f, 28.0f, 26.0f });
        noteMore_->setBounds(Rect{ cx + 294.0f, 54.0f, 28.0f, 26.0f });
        noteEditor_->setBounds(Rect{ cx, 92.0f, cw, 280.0f });
        noteEditor_->arrange();
        noteRemoveImage_->setBounds(Rect{ cx + cw - 68.0f, 384.0f, 64.0f, 26.0f });
        noteImages_->setBounds(Rect{ cx, 378.0f, cw - 74.0f, 40.0f });
        noteColorSelect_->setBounds(Rect{ -200.0f, 0.0f, 1.0f, 1.0f });
        noteColorDots_->setBounds(Rect{ cx, 426.0f, 132.0f, 28.0f });
        noteRemind_->setBounds(Rect{ cx + 138.0f, 426.0f, 146.0f, 28.0f });
        noteTime_->setBounds(Rect{ -200.0f, 0.0f, 1.0f, 1.0f });
        noteClearReminder_->setBounds(Rect{ cx + 288.0f, 426.0f, 26.0f, 28.0f });
        noteToTodo_->setBounds(Rect{ cx + cw - 84.0f, 426.0f, 84.0f, 28.0f });
        noteHint_->setBounds(Rect{ cx, 462.0f, cw - 58.0f, 24.0f });
        noteUndo_->setBounds(Rect{ cx + cw - 52.0f, 462.0f, 52.0f, 24.0f });
        // 回收站入口改由左栏筛选下拉承担；隐藏旧按钮但保留控件避免回调失效。
        noteTrash_->setBounds(Rect{ -200.0f, 0.0f, 1.0f, 1.0f });
        noteColor_->setBounds(Rect{ -200.0f, 0.0f, 1.0f, 1.0f });

        calendar_->setBounds(Rect{ rx, 42.0f, rw, 248.0f });
        calInfo_->setBounds(Rect{ rx, 296.0f, rw, h - 328.0f });
        weather_->setBounds(Rect{ rx, h - 28.0f, rw, 24.0f });
    }

    Size measure(const Widget& host) const override { return Size{ host.width(), host.height() }; }

private:
    ItemsPage* page_ = nullptr;
    ItemsTabPanel* tabPanel_ = nullptr;
    Divider* leftDivider_ = nullptr;
    Divider* rightDivider_ = nullptr;
    SearchBox* search_ = nullptr;
    VirtualList* filterList_ = nullptr;
    VirtualList* noteList_ = nullptr;
    Button* clearDate_ = nullptr;
    Input* todoInput_ = nullptr;
    Button* addTodo_ = nullptr;
    VirtualList* todoList_ = nullptr;
    Input* todoTitle_ = nullptr;
    TextArea* todoDetail_ = nullptr;
    PropertyRow* todoListRow_ = nullptr;
    Input* todoTime_ = nullptr;
    Select* todoRepeat_ = nullptr;
    Button* todoToggle_ = nullptr;
    Button* todoImportant_ = nullptr;
    Button* todoDelete_ = nullptr;
    Button* todoPinDate_ = nullptr;
    Button* todoReminder_ = nullptr;
    Button* todoToNote_ = nullptr;
    PropertyRow* todoTagsRow_ = nullptr;
    Label* todoHint_ = nullptr;
    Input* todoSubtaskInput_ = nullptr;
    Button* addSubtask_ = nullptr;
    Button* deleteSubtask_ = nullptr;
    Button* todoUndo_ = nullptr;
    Button* noteUndo_ = nullptr;
    VirtualList* subtaskList_ = nullptr;
    Button* addNote_ = nullptr;
    Input* noteTitle_ = nullptr;
    TextArea* noteBody_ = nullptr;
    Button* noteColor_ = nullptr;
    Button* notePin_ = nullptr;
    Button* noteRemind_ = nullptr;
    Button* noteClearReminder_ = nullptr;
    Button* deleteNote_ = nullptr;
    Menu* noteMore_ = nullptr;
    Button* noteTrash_ = nullptr;
    Button* noteToTodo_ = nullptr;
    Button* noteSticky_ = nullptr;
    RichTextEditor* noteEditor_ = nullptr;
    Button* noteRemoveImage_ = nullptr;
    ImageStrip* noteImages_ = nullptr;
    Input* noteTime_ = nullptr;
    Label* todoHeader_ = nullptr;
    Label* subtaskHeader_ = nullptr;
    Button* todoBack_ = nullptr;
    Menu* todoMore_ = nullptr;
    PropertyRow* dateRow_ = nullptr;
    PropertyRow* remindRow_ = nullptr;
    PropertyRow* repeatRow_ = nullptr;
    Select* quickDate_ = nullptr;
    Select* quickRemind_ = nullptr;
    FieldChip* quickDateChip_ = nullptr;
    FieldChip* quickRemindChip_ = nullptr;
    ColorSwatchRow* noteColorDots_ = nullptr;
    Select* quickList_ = nullptr;
    Select* noteFilterSelect_ = nullptr;
    Select* noteColorSelect_ = nullptr;
    Label* noteHint_ = nullptr;
    Label* calInfo_ = nullptr;
    Label* weather_ = nullptr;
    Calendar* calendar_ = nullptr;
    Button* batchMode_ = nullptr;
    Button* batchSelectAll_ = nullptr;
    Button* batchDone_ = nullptr;
    Button* batchImportant_ = nullptr;
    Button* batchDelete_ = nullptr;
    Label* batchHint_ = nullptr;
};

} // namespace

ItemsPage::ItemsPage() : FeaturePage(L"待办 / 便签")
{
    tabPanel_ = body()->add<ItemsTabPanel>(this);
    dividerLeft_ = body()->add<Divider>(Divider::Orientation::Vertical);
    dividerRight_ = body()->add<Divider>(Divider::Orientation::Vertical);
    searchInput_ = body()->add<SearchBox>(L"搜索待办");
    filterList_ = body()->add<VirtualList>(&filterModel_);
    noteList_ = body()->add<VirtualList>(&noteModel_);
    clearDateButton_ = body()->add<Button>(L"清除日期筛选", Button::Kind::Ghost);
    clearDateButton_->setTextSize(11.5f);
    batchModeButton_ = body()->add<Button>(L"选择", Button::Kind::Ghost);
    batchModeButton_->setTextSize(11.5f);

    todoInput_ = body()->add<Input>();
    todoInput_->setPlaceholder(L"添加待办，回车保存");
    todoInput_->setMaxLength(120);
    addTodoButton_ = body()->add<Button>(L"", Button::Kind::Primary);
    addTodoButton_->setIcon(kSvgPlus);
    addTodoButton_->setIconOnly(true);
    addTodoButton_->setTextSize(12.0f);
    todoList_ = body()->add<VirtualList>(&todoModel_);
    todoTitleInput_ = body()->add<Input>();
    todoTitleInput_->setPlaceholder(L"任务标题");
    todoTitleInput_->setMaxLength(100);
    todoTitleInput_->setFlush(true);
    todoDetailInput_ = body()->add<TextArea>();
    todoDetailInput_->setPlaceholder(L"添加备注…");
    todoDetailInput_->setFlush(true);
    todoListInput_ = body()->add<Input>();
    todoListInput_->setPlaceholder(L"清单名");
    todoListInput_->setMaxLength(24);
    todoListInput_->setFlush(true);
    todoTagsInput_ = body()->add<Input>();
    todoTagsInput_->setPlaceholder(L"标签，多个用逗号分隔");
    todoTagsInput_->setMaxLength(80);
    todoTagsInput_->setFlush(true);
    todoTimeInput_ = body()->add<Input>();
    todoTimeInput_->setPlaceholder(L"HH:MM");
    todoTimeInput_->setMaxLength(5);
    todoRepeatSelect_ = body()->add<Select>(L"不重复");
    todoRepeatSelect_->setOptions(std::vector<std::wstring>{ L"不重复", L"每天", L"每周", L"每两周", L"每月",
                                                             L"每月最后一天", L"每年", L"工作日", L"每2天",
                                                             L"每3天", L"每5天", L"每7天", L"每10天", L"每14天" });
    todoToggleButton_ = body()->add<Button>(L"完成", Button::Kind::Ghost);
    todoToggleButton_->setIcon(kSvgCheckCircle);
    todoToggleButton_->setTextSize(11.5f);
    todoImportantButton_ = body()->add<Button>(L"", Button::Kind::Ghost);
    todoImportantButton_->setIcon(kSvgStar);
    todoImportantButton_->setIconOnly(true);
    todoImportantButton_->setTextSize(11.0f);
    todoDeleteButton_ = body()->add<Button>(L"移入回收站", Button::Kind::Ghost);
    todoDeleteButton_->setIcon(kSvgTrash);
    todoDeleteButton_->setTextSize(11.0f);
    todoPinDateButton_ = body()->add<Button>(L"日期", Button::Kind::Ghost);
    todoPinDateButton_->setIcon(kSvgCalendar);
    todoPinDateButton_->setTextSize(11.0f);
    todoReminderButton_ = body()->add<Button>(L"提醒", Button::Kind::Ghost);
    todoReminderButton_->setIcon(kSvgBell);
    todoReminderButton_->setTextSize(11.0f);
    todoToNoteButton_ = body()->add<Button>(L"转为便签", Button::Kind::Ghost);
    todoToNoteButton_->setIcon(kSvgNote);
    todoToNoteButton_->setTextSize(11.0f);
    todoHint_ = body()->add<Label>(L"勾选框完成任务 · 点击行打开详情", Label::TextType::Caption);
    todoHint_->setFontSize(10.5f);
    todoHint_->setHitTransparent(true);
    todoSubtaskInput_ = body()->add<Input>();
    todoSubtaskInput_->setPlaceholder(L"添加子任务，回车");
    todoSubtaskInput_->setMaxLength(80);
    addSubtaskButton_ = body()->add<Button>(L"", Button::Kind::Ghost);
    addSubtaskButton_->setIcon(kSvgPlus);
    addSubtaskButton_->setIconOnly(true);
    addSubtaskButton_->setTextSize(11.0f);
    deleteSubtaskButton_ = body()->add<Button>(L"", Button::Kind::Ghost);
    deleteSubtaskButton_->setIcon(kSvgTrash);
    deleteSubtaskButton_->setIconOnly(true);
    deleteSubtaskButton_->setTextSize(11.0f);
    deleteSubtaskButton_->setVisible(false);
    todoUndoButton_ = body()->add<Button>(L"撤销", Button::Kind::Ghost);
    todoUndoButton_->setTextSize(10.5f);
    todoUndoButton_->setVisible(false);
    subtaskList_ = body()->add<VirtualList>(&subtaskModel_);

    subtaskList_->setRowHeight(28.0f);
    subtaskList_->setRowRenderer([this](Painter& painter, const Rect& row, int index, bool selected, bool hovered) {
        core::TodoItem* todo = selectedTodo();
        if (todo == nullptr || index < 0 || index >= static_cast<int>(todo->subtasks.size())) {
            return;
        }
        const core::TodoSubtask& sub = todo->subtasks[static_cast<std::size_t>(index)];
        const theme::Tokens& t = theme::tokens();
        const float cx = row.x + 14.0f;
        const float cy = row.y + row.height * 0.5f;
        if (sub.done) {
            painter.fillRoundRect(Rect{ cx - 6.0f, cy - 6.0f, 12.0f, 12.0f }, 3.0f, t.accent);
            painter.drawText(L"✓", Rect{ cx - 6.0f, cy - 6.5f, 12.0f, 12.0f }, t.textOnAccent, 8.5f,
                             FontWeight::Bold, TextAlign::Center, TextVAlign::Middle, false);
        } else {
            painter.strokeRoundRect(Rect{ cx - 6.0f, cy - 6.0f, 12.0f, 12.0f }, 3.0f, Color::rgb(146, 172, 205),
                                    1.2f);
        }
        const Color color = sub.done ? Color::rgb(150, 168, 190)
                                     : (selected || hovered ? Color::rgb(246, 251, 255)
                                                            : Color::rgb(214, 226, 244));
        painter.drawTextStyled(sub.text, Rect{ row.x + 26.0f, row.y, row.width - 34.0f, row.height }, color, 11.5f,
                               FontWeight::Regular, false, false, sub.done, TextAlign::Left, TextVAlign::Middle,
                               true);
    });

    addNoteButton_ = body()->add<Button>(L"＋新建", Button::Kind::Primary);
    addNoteButton_->setTextSize(11.0f);
    noteTitle_ = body()->add<Input>();
    noteTitle_->setPlaceholder(L"便签标题");
    noteTitle_->setMaxLength(60);
    noteTitle_->setFlush(true);
    noteEditor_ = body()->add<RichTextEditor>();
    noteBody_ = noteEditor_->body();
    noteRemoveImageButton_ = body()->add<Button>(L"移除图片", Button::Kind::Ghost);
    noteRemoveImageButton_->setTextSize(11.0f);
    noteRemoveImageButton_->setTooltip(L"移除选中的图片");
    noteImages_ = body()->add<ImageStrip>();
    noteImages_->setPlaceholder(L"暂无图片，点击「图片」添加");
    noteImages_->setTooltip(L"便签图片，点击选中后可在右侧移除");
    noteColorButton_ = body()->add<Button>(L"颜色：深蓝", Button::Kind::Default);
    noteColorButton_->setTextSize(11.0f);
    noteColorButton_->setVisible(false);
    notePinButton_ = body()->add<Button>(L"", Button::Kind::Ghost);
    notePinButton_->setIcon(kSvgPin);
    notePinButton_->setIconOnly(true);
    notePinButton_->setTextSize(11.0f);
    notePinButton_->setTooltip(L"置顶便签");
    noteRemindButton_ = body()->add<Button>(L"添加提醒", Button::Kind::Ghost);
    noteRemindButton_->setIcon(kSvgBell);
    noteRemindButton_->setTextSize(10.5f);
    noteRemindButton_->setTooltip(L"添加提醒");
    noteClearReminderButton_ = body()->add<Button>(L"", Button::Kind::Ghost);
    noteClearReminderButton_->setIcon(kSvgClose);
    noteClearReminderButton_->setIconOnly(true);
    noteClearReminderButton_->setTextSize(10.5f);
    noteClearReminderButton_->setTooltip(L"清除提醒");
    deleteNoteButton_ = body()->add<Button>(L"", Button::Kind::Ghost);
    deleteNoteButton_->setIcon(kSvgTrash);
    deleteNoteButton_->setIconOnly(true);
    deleteNoteButton_->setTextSize(11.0f);
    deleteNoteButton_->setTooltip(L"移入回收站");
    noteMoreMenu_ = body()->add<Menu>(
        kSvgMore, std::vector<ui::CommandItem>{ { L"复制便签", L"duplicate" }, { L"转为待办", L"convert" },
                                                { L"移入回收站", L"delete" } });
    noteMoreMenu_->setTooltip(L"更多操作");
    noteMoreMenu_->setOnSelect([this](const std::wstring& key) {
        if (key == L"duplicate") {
            duplicateSelectedNote();
        } else if (key == L"convert") {
            convertSelectedNoteToTodo();
        } else if (key == L"delete") {
            toggleSelectedNoteTrash();
        }
    });
    noteTrashButton_ = body()->add<Button>(L"回收站", Button::Kind::Ghost);
    noteTrashButton_->setTextSize(11.0f);
    noteTrashButton_->setVisible(false);
    noteToTodoButton_ = body()->add<Button>(L"转为待办", Button::Kind::Ghost);
    noteToTodoButton_->setTextSize(10.5f);
    noteToTodoButton_->setTooltip(L"转为待办");
    noteStickyButton_ = body()->add<Button>(L"", Button::Kind::Ghost);
    noteStickyButton_->setIcon(kSvgSticky);
    noteStickyButton_->setIconOnly(true);
    noteStickyButton_->setTextSize(11.0f);
    noteStickyButton_->setTooltip(L"贴桌面");
    noteToTodoButton_->setIcon(kSvgNote);
    noteUndoButton_ = body()->add<Button>(L"撤销", Button::Kind::Ghost);
    noteUndoButton_->setTextSize(10.5f);
    noteUndoButton_->setVisible(false);
    batchSelectAllButton_ = body()->add<Button>(L"全选当前", Button::Kind::Default);
    batchSelectAllButton_->setTextSize(11.5f);
    batchDoneButton_ = body()->add<Button>(L"完成", Button::Kind::Default);
    batchDoneButton_->setTextSize(11.5f);
    batchImportantButton_ = body()->add<Button>(L"切换重要", Button::Kind::Default);
    batchImportantButton_->setTextSize(11.5f);
    batchDeleteButton_ = body()->add<Button>(L"移入回收站", Button::Kind::Danger);
    batchDeleteButton_->setTextSize(11.5f);
    batchHint_ = body()->add<Label>(L"批量操作：单击任务勾选", Label::TextType::Secondary);
    batchHint_->setFontSize(12.0f);
    batchHint_->setHitTransparent(true);
    batchSelectAllButton_->setVisible(false);
    batchDoneButton_->setVisible(false);
    batchImportantButton_->setVisible(false);
    batchDeleteButton_->setVisible(false);
    batchHint_->setVisible(false);
    noteTimeInput_ = body()->add<Input>();
    noteTimeInput_->setPlaceholder(L"09:00");
    noteTimeInput_->setMaxLength(5);
    noteHint_ = body()->add<Label>(L"修改自动保存", Label::TextType::Caption);
    noteHint_->setFontSize(10.5f);
    noteHint_->setHitTransparent(true);

    todoHeaderLabel_ = body()->add<Label>(L"今天", Label::TextType::Secondary);
    todoHeaderLabel_->setFontSize(14.0f);
    todoHeaderLabel_->setHitTransparent(true);
    subtaskHeaderLabel_ = body()->add<Label>(L"子任务", Label::TextType::Caption);
    subtaskHeaderLabel_->setFontSize(10.5f);
    subtaskHeaderLabel_->setHitTransparent(true);
    todoDetailBackButton_ = body()->add<Button>(L"", Button::Kind::Ghost);
    todoDetailBackButton_->setIcon(kSvgBack);
    todoDetailBackButton_->setIconOnly(true);
    todoDetailBackButton_->setTextSize(11.5f);
    todoMoreMenu_ = body()->add<Menu>(
        kSvgMore, std::vector<ui::CommandItem>{ { L"转为便签", L"convert" }, { L"移入回收站", L"delete" } });
    todoMoreMenu_->setOnSelect([this](const std::wstring& key) {
        if (key == L"convert") {
            convertSelectedTodoToNote();
        } else if (key == L"delete") {
            deleteSelectedTodoFromDetail();
        } else if (key == L"pin") {
            core::TodoItem* todo = selectedTodo();
            if (todo != nullptr) {
                todo->pinned = !todo->pinned;
                applyTodoEdit(true);
                updateTodoButtons();
            }
        }
    });
    todoDateRow_ = body()->add<PropertyRow>(kSvgCalendar, L"日期");
    todoDateRow_->setValue(L"无", true);
    todoDateRow_->setOnClicked([this] {
        core::TodoItem* todo = selectedTodo();
        if (todo == nullptr || picker_ == nullptr) {
            return;
        }
        pickerIntent_ = 3;
        const int base = todo->dueDate > 0 ? todo->dueDate : (selectedDay_ > 0 ? selectedDay_ : core::todayDate());
        picker_->open(DateTimePickerOverlay::Mode::DateOnly, base, 9, 0, true, L"选择日期");
    });
    todoRemindRow_ = body()->add<PropertyRow>(kSvgBell, L"提醒");
    todoRemindRow_->setValue(L"无", true);
    todoRemindRow_->setOnClicked([this] {
        core::TodoItem* todo = selectedTodo();
        if (todo == nullptr || todoReminderMenu_ == nullptr || todoRemindRow_ == nullptr) {
            return;
        }
        const Rect b = todoRemindRow_->bounds();
        todoReminderMenu_->openAt(Point{ b.x + 8.0f, b.y + b.height });
    });
    todoReminderMenu_ = body()->add<ContextMenu>();
    todoReminderMenu_->setItems(std::vector<ui::CommandItem>{ { L"设置提醒时间…", L"time" } });
    todoReminderMenu_->setOnSelect([this](const std::wstring& key) {
        core::TodoItem* todo = selectedTodo();
        if (todo == nullptr) {
            return;
        }
        auto openTimePicker = [this, todo]() {
            if (picker_ == nullptr) {
                return;
            }
            int hour = 9;
            int minute = 0;
            if (!todo->reminder.empty()) {
                unsigned hh = 9;
                unsigned mm = 0;
                if (swscanf_s(todo->reminder.c_str(), L"%u:%u", &hh, &mm) == 2) {
                    hour = static_cast<int>(hh);
                    minute = static_cast<int>(mm);
                }
            }
            pickerIntent_ = 4;
            const int base =
                todo->dueDate > 0 ? todo->dueDate : (selectedDay_ > 0 ? selectedDay_ : core::todayDate());
            picker_->open(DateTimePickerOverlay::Mode::DateTime, base, hour, minute, true, L"选择提醒时间");
        };
        if (key == L"time") {
            openTimePicker();
            return;
        }
        if (key.rfind(L"lead:", 0) == 0) {
            const int minutes = std::max(0, std::stoi(key.substr(5)));
            todo->remindBefore = minutes;
            todo->remindedFor.clear();
            if (todo->reminder.empty()) {
                openTimePicker();
            }
            applyTodoEdit(true);
            updateTodoButtons();
            persistTodos();
            return;
        }
        if (key.rfind(L"every:", 0) == 0) {
            const int minutes = std::max(0, std::stoi(key.substr(6)));
            todo->remindEvery = minutes;
            todo->remindedFor.clear();
            if (todo->reminder.empty()) {
                openTimePicker();
            }
            applyTodoEdit(true);
            updateTodoButtons();
            persistTodos();
        }
    });
    todoRepeatRow_ = body()->add<PropertyRow>(L"M4 12h16 M8 8l-4 4l4 4", L"重复");
    todoRepeatRow_->setValue(L"不重复", true);
    todoRepeatRow_->setOnClicked([this] {
        if (todoRepeatMenu_ == nullptr || todoRepeatRow_ == nullptr) {
            return;
        }
        const Rect b = todoRepeatRow_->bounds();
        todoRepeatMenu_->openAt(Point{ b.x + 8.0f, b.y + b.height });
    });
    todoRepeatMenu_ = body()->add<ContextMenu>();
    {
        std::vector<ui::CommandItem> items;
        const int count = static_cast<int>(sizeof(kRepeatChoices) / sizeof(kRepeatChoices[0]));
        for (int i = 0; i < count; ++i) {
            items.push_back(ui::CommandItem{
                core::repeatLabel(kRepeatChoices[i].repeat, kRepeatChoices[i].interval), std::to_wstring(i) });
        }
        todoRepeatMenu_->setItems(items);
        todoRepeatMenu_->setOnSelect([this](const std::wstring& key) {
            core::TodoItem* todo = selectedTodo();
            if (todo == nullptr) {
                return;
            }
            if (key == L"custom_days") {
                if (propertyPicker_ != nullptr && todoRepeatRow_ != nullptr) {
                    propertyPicker_->open(PropertyPickerOverlay::Mode::Number, todoRepeatRow_->bounds(), {},
                                          {});
                }
                return;
            }
            if (key == L"weekdays") {
                if (propertyPicker_ != nullptr) {
                    std::set<std::wstring> selected;
                    int mask = todo->repeatWeekdays;
                    if (mask == 0 && todo->dueDate > 0) {
                        mask = 1 << weekdayBitForDate(todo->dueDate);
                    }
                    static const wchar_t* const names[7] = { L"周一", L"周二", L"周三", L"周四",
                                                             L"周五", L"周六", L"周日" };
                    for (int i = 0; i < 7; ++i) {
                        if ((mask & (1 << i)) != 0) {
                            selected.insert(names[i]);
                        }
                    }
                    const Rect b = todoRepeatRow_->bounds();
                    propertyPicker_->open(PropertyPickerOverlay::Mode::Weekdays, b,
                                          std::vector<std::wstring>{ names[0], names[1], names[2], names[3],
                                                                     names[4], names[5], names[6] },
                                          std::move(selected));
                }
                return;
            }
            if (key == L"end") {
                if (picker_ != nullptr) {
                    pickerIntent_ = 6;
                    const int base = todo->repeatEndDate > 0
                                         ? todo->repeatEndDate
                                         : (todo->dueDate > 0 ? todo->dueDate : core::todayDate());
                    picker_->open(DateTimePickerOverlay::Mode::DateOnly, base, 9, 0, true, L"选择重复结束日期");
                }
                return;
            }
            if (key == L"clear_end") {
                todo->repeatEndDate = 0;
                applyTodoEdit(true);
                updateTodoButtons();
                return;
            }
            const int idx = std::clamp(std::stoi(key), 0, count - 1);
            todo->repeat = kRepeatChoices[idx].repeat;
            todo->repeatInterval = kRepeatChoices[idx].interval;
            todo->repeatWeekdays = 0;
            if (todo->repeat == core::TodoRepeat::None) {
                todo->repeatEndDate = 0;
            }
            applyTodoEdit(true);
            updateTodoButtons();
        });
    }
    todoListInput_->setVisible(false);
    todoTagsInput_->setVisible(false);
    todoListRow_ = body()->add<PropertyRow>(kSvgList, L"清单");
    todoListRow_->setValue(L"收集箱", true);
    todoTagsRow_ = body()->add<PropertyRow>(L"M20 12l-8 8-8-8V4h8z M15 8h.01", L"标签");
    todoTagsRow_->setValue(L"无", true);
    propertyPicker_ = body()->add<PropertyPickerOverlay>(body());
    todoListRow_->setOnClicked([this] {
        core::TodoItem* todo = selectedTodo();
        if (todo == nullptr || propertyPicker_ == nullptr || todoListRow_ == nullptr) {
            return;
        }
        std::vector<std::wstring> options{ L"收集箱" };
        auto addOption = [&](const std::wstring& name) {
            const std::wstring clean = normalizeListName(name);
            if (std::find(options.begin(), options.end(), clean) == options.end()) {
                options.push_back(clean);
            }
        };
        for (const std::wstring& name : customLists_) {
            addOption(name);
        }
        if (store_ != nullptr) {
            for (const core::TodoItem& item : store_->todos()) {
                addOption(item.listName);
            }
        }
        addOption(todo->listName);
        std::set<std::wstring> selected{ normalizeListName(todo->listName) };
        propertyPicker_->open(PropertyPickerOverlay::Mode::List, todoListRow_->bounds(), std::move(options),
                              std::move(selected));
    });
    todoTagsRow_->setOnClicked([this] {
        core::TodoItem* todo = selectedTodo();
        if (todo == nullptr || propertyPicker_ == nullptr || todoTagsRow_ == nullptr) {
            return;
        }
        std::vector<std::wstring> options;
        auto addOption = [&](const std::wstring& tag) {
            const std::wstring clean = trimText(tag);
            if (!clean.empty() && std::find(options.begin(), options.end(), clean) == options.end()) {
                options.push_back(clean);
            }
        };
        if (store_ != nullptr) {
            for (const core::TodoItem& item : store_->todos()) {
                for (const std::wstring& tag : splitTags(item.tags)) {
                    addOption(tag);
                }
            }
        }
        std::vector<std::wstring> current = splitTags(todo->tags);
        for (const std::wstring& tag : current) {
            addOption(tag);
        }
        std::set<std::wstring> selected(current.begin(), current.end());
        propertyPicker_->open(PropertyPickerOverlay::Mode::Tags, todoTagsRow_->bounds(), std::move(options),
                              std::move(selected));
    });
    propertyPicker_->setOnNumberPicked([this](int days) {
        core::TodoItem* todo = selectedTodo();
        if (todo == nullptr) {
            return;
        }
        todo->repeat = core::TodoRepeat::CustomDays;
        todo->repeatInterval = std::clamp(days, 1, 365);
        todo->repeatWeekdays = 0;
        applyTodoEdit(true);
        updateTodoButtons();
        persistTodos();
    });
    propertyPicker_->setOnPickList([this](const std::wstring& name) {
        core::TodoItem* todo = selectedTodo();
        if (todo == nullptr) {
            return;
        }
        todoListInput_->setText(normalizeListName(name));
        todo->listName = normalizeListName(name);
        applyTodoEdit(true);
        updateTodoButtons();
    });
    propertyPicker_->setOnTagsChanged([this](const std::vector<std::wstring>& tags) {
        core::TodoItem* todo = selectedTodo();
        if (todo == nullptr) {
            return;
        }
        if (propertyPicker_ != nullptr && propertyPicker_->mode() == PropertyPickerOverlay::Mode::Weekdays) {
            static const wchar_t* const names[7] = { L"周一", L"周二", L"周三", L"周四", L"周五", L"周六", L"周日" };
            int mask = 0;
            for (int i = 0; i < 7; ++i) {
                if (std::find(tags.begin(), tags.end(), names[i]) != tags.end()) {
                    mask |= (1 << i);
                }
            }
            todo->repeat = mask != 0 ? core::TodoRepeat::Weekly : core::TodoRepeat::None;
            todo->repeatWeekdays = mask;
            applyTodoEdit(true);
            updateTodoButtons();
            persistTodos();
            return;
        }
        const std::wstring joined = joinTags(tags);
        todoTagsInput_->setText(joined);
        todo->tags = joined;
        applyTodoEdit(true);
        updateTodoButtons();
    });
    quickDateSelect_ = body()->add<Select>(L"无日期");
    quickDateSelect_->setOptions(std::vector<std::wstring>{ L"无日期", L"今天", L"明天", L"选中日" });
    quickDateSelect_->setSelectedIndex(0);
    quickRemindSelect_ = body()->add<Select>(L"无提醒");
    quickRemindSelect_->setOptions(std::vector<std::wstring>{ L"无提醒", L"09:00", L"12:00", L"18:00" });
    quickRemindSelect_->setSelectedIndex(0);
    quickDateSelect_->setVisible(false);
    quickRemindSelect_->setVisible(false);
    quickDateChip_ = body()->add<FieldChip>(kSvgCalendar, L"日期");
    quickDateChip_->setValue(L"无", false);
    quickRemindChip_ = body()->add<FieldChip>(kSvgBell, L"提醒");
    quickRemindChip_->setValue(L"无", false);
    quickListSelect_ = body()->add<Select>(L"收集箱");
    quickListSelect_->setOptions(std::vector<std::wstring>{ L"收集箱" });
    quickListSelect_->setSelectedIndex(0);
    noteFilterSelect_ = body()->add<Select>(L"全部便签");
    noteFilterSelect_->setOptions(
        std::vector<std::wstring>{ L"全部便签", L"置顶便签", L"贴桌面", L"有提醒", L"回收站" });
    noteFilterSelect_->setSelectedIndex(0);
    noteColorSelect_ = body()->add<Select>(L"深蓝");
    noteColorSelect_->setOptions(std::vector<std::wstring>{ L"深蓝", L"暖黄", L"浅绿", L"粉红", L"浅紫", L"橙色" });
    noteColorSelect_->setSelectedIndex(0);
    noteColorSelect_->setVisible(false);
    noteColorDots_ = body()->add<ColorSwatchRow>(0);
    noteColorDots_->setTooltip(L"便签颜色");
    noteColorDots_->setOnChanged([this](int index) {
        if (loadingNote_) {
            return;
        }
        core::NoteItem* note = selectedNote();
        if (note == nullptr) {
            return;
        }
        note->color = std::clamp(index, 0, 5);
        note->updatedAt = static_cast<std::int64_t>(std::time(nullptr));
        persistNotes();
        updateNoteButtons();
    });

    filterList_->setRowHeight(32.0f);
    filterList_->setRowRenderer([this](Painter& painter, const Rect& row, int index, bool selected, bool hovered) {
        if (index < 0 || index >= static_cast<int>(filterModel_.rows.size())) {
            return;
        }
        const theme::Tokens& t = theme::tokens();
        const int smartCount = static_cast<int>(sizeof(kFilters) / sizeof(kFilters[0]));
        if (index == smartCount) {
            painter.drawText(L"我的清单", Rect{ row.x + 10.0f, row.y + 8.0f, row.width - 20.0f, 18.0f },
                             Color::rgb(146, 168, 198), 10.0f, FontWeight::Medium, TextAlign::Left,
                             TextVAlign::Middle, true);
            return;
        }
        const std::wstring& label = filterModel_.rows[static_cast<std::size_t>(index)];
        const Color color = selected ? Color::rgb(246, 251, 255) : (hovered ? t.textPrimary : Color::rgb(196, 212, 234));
        const Color iconColor = selected ? Color::rgb(172, 209, 255) : Color::rgb(150, 176, 208);
        const Rect iconRect{ row.x + 10.0f, row.y + (row.height - 14.0f) * 0.5f, 14.0f, 14.0f };
        if (index < smartCount) {
            switch (index) {
            case 0:
                painter.drawIcon(L"M4 5h16v15H4z M4 10h16 M8 3v4 M16 3v4 M9 14l2 2l4-4", iconRect, iconColor, 1.4f);
                break;
            case 1:
                painter.drawIcon(kSvgCalendar, iconRect, iconColor, 1.4f);
                break;
            case 2:
                painter.drawIcon(kSvgList, iconRect, iconColor, 1.4f);
                break;
            case 3:
                painter.drawIcon(L"M12 3l3 6l6 1l-4.5 4.5l1 6.5L12 18l-5.5 3l1-6.5L3 10l6-1z", iconRect,
                                 selected || hovered ? Color::rgb(255, 198, 100) : iconColor, 1.4f);
                break;
            case 4:
                painter.drawIcon(L"M4 12l5 5L20 6", iconRect, iconColor, 1.6f);
                break;
            default:
                painter.drawIcon(L"M5 7h14 M9 7V4h6v3 M7 7l1 13h8l1-13", iconRect, iconColor, 1.4f);
                break;
            }
        } else {
            painter.drawIcon(L"M3 6h7l2 3h9v10H3z", iconRect, iconColor, 1.4f);
        }
        painter.drawText(label, Rect{ row.x + 32.0f, row.y, row.width - 40.0f, row.height }, color, 12.0f,
                         selected ? FontWeight::Medium : FontWeight::Regular, TextAlign::Left, TextVAlign::Middle,
                         true);
    });

    noteList_->setRowHeight(58.0f);
    noteList_->setEmptyText(L"还没有便签，点击上方「＋新建」记一条");
    noteList_->setRowRenderer([this](Painter& painter, const Rect& row, int index, bool selected, bool hovered) {
        if (store_ == nullptr || index < 0 || index >= static_cast<int>(noteRows_.size())) {
            return;
        }
        const int noteIndex = noteRows_[static_cast<std::size_t>(index)];
        const auto& notes = store_->notes();
        if (noteIndex < 0 || noteIndex >= static_cast<int>(notes.size())) {
            return;
        }
        const theme::Tokens& t = theme::tokens();
        const core::NoteItem& note = notes[static_cast<std::size_t>(noteIndex)];
        const Color titleColor =
            selected ? Color::rgb(246, 251, 255) : (hovered ? t.textPrimary : Color::rgb(224, 235, 250));
        if (note.color > 0 && note.deletedAt == 0) {
            painter.fillRoundRect(row, 6.0f, noteTintBg(note.color).withAlpha(selected ? 135 : 200));
            painter.fillRoundRect(Rect{ row.x + 1.0f, row.y + 8.0f, 3.0f, std::max(0.0f, row.height - 16.0f) },
                                  1.5f, noteAccentColor(note.color));
        }
        const std::wstring title = note.title.empty() ? L"无标题便签" : note.title;
        float titleWidth = row.width - 20.0f;
        if (note.pinned && note.deletedAt == 0) {
            painter.drawIcon(kSvgPin, Rect{ row.x + row.width - 24.0f, row.y + 7.0f, 14.0f, 14.0f },
                             Color::rgba(160, 202, 255, 235), 1.6f);
            titleWidth -= 20.0f;
        } else if (hovered) {
            painter.drawIcon(kSvgPin, Rect{ row.x + row.width - 24.0f, row.y + 7.0f, 14.0f, 14.0f },
                             Color::rgba(190, 210, 238, 150), 1.5f);
            titleWidth -= 20.0f;
        }
        painter.drawText(title, Rect{ row.x + 10.0f, row.y + 5.0f, titleWidth, 19.0f }, titleColor, 12.5f,
                         FontWeight::Medium, TextAlign::Left, TextVAlign::Middle, true);
        painter.drawText(notePreviewText(note), Rect{ row.x + 10.0f, row.y + 23.0f, row.width - 20.0f, 15.0f },
                         selected ? t.textSecondary : t.textTertiary, 10.5f, FontWeight::Regular, TextAlign::Left,
                         TextVAlign::Middle, true);
        float bx = row.x + 10.0f;
        const float by = row.y + 40.0f;
        if (note.deletedAt != 0) {
            bx += drawBadge(painter, bx, by, 14.0f, L"回收站", Color::rgba(230, 90, 90, 48),
                            Color::rgb(255, 158, 158)) +
                  4.0f;
        }
        if (note.sticky) {
            const bool asleep = note.stickySleep;
            bx += drawBadge(painter, bx, by, 14.0f, asleep ? L"睡眠" : L"贴桌面",
                            asleep ? Color::rgba(150, 170, 200, 34) : Color::rgba(60, 190, 150, 44),
                            asleep ? Color::rgb(180, 195, 215) : Color::rgb(132, 226, 190)) +
                  4.0f;
        }
        if (!note.reminder.empty() && note.reminderDate != 0) {
            bx += drawBadge(painter, bx, by, 14.0f, note.reminder, Color::rgba(255, 160, 70, 48),
                            Color::rgb(255, 196, 128)) +
                  4.0f;
        }
        if (!note.images.empty()) {
            bx += drawBadge(painter, bx, by, 14.0f, L"图" + std::to_wstring(note.images.size()),
                            Color::rgba(140, 165, 205, 36), Color::rgb(170, 195, 225)) +
                  4.0f;
        }
        (void)bx;
    });

    noteList_->setOnRowClickedAt([this](int row, float localX, float localY) {
        if (row < 0 || row >= static_cast<int>(noteRows_.size()) || store_ == nullptr) {
            return;
        }
        // 右上角图钉快捷区：原地切换置顶，不离开列表。
        if (localX < noteList_->width() - 54.0f || localY > 30.0f) {
            return;
        }
        const int idx = noteRows_[static_cast<std::size_t>(row)];
        if (idx < 0 || idx >= static_cast<int>(store_->notes().size())) {
            return;
        }
        const std::uint32_t noteId = store_->notes()[static_cast<std::size_t>(idx)].id;
        core::NoteItem* note = store_->findNote(noteId);
        if (note == nullptr) {
            return;
        }
        note->pinned = !note->pinned;
        note->updatedAt = static_cast<std::int64_t>(std::time(nullptr));
        persistNotes();
        refreshNotes();
        updateNoteButtons();
    });

    todoList_->setRowHeight(48.0f);
    todoList_->setEmptyText(L"当前列表没有待办，在上方输入标题回车即可添加");
    todoList_->setRowRenderer([this](Painter& painter, const Rect& row, int index, bool selected, bool hovered) {
        if (store_ == nullptr || index < 0 || index >= static_cast<int>(filteredIds_.size())) {
            return;
        }
        const core::TodoItem* todo = store_->findTodo(filteredIds_[static_cast<std::size_t>(index)]);
        if (todo == nullptr) {
            return;
        }
        const theme::Tokens& t = theme::tokens();
        const bool batchChecked = batchMode_ && batchSelected_.count(todo->id) != 0;
        const bool checked = todo->done || batchChecked;
        const float circleX = row.x + 17.0f;
        const float circleY = row.y + 17.0f;
        if (checked) {
            painter.fillRoundRect(Rect{ circleX - 7.0f, circleY - 7.0f, 14.0f, 14.0f }, 7.0f, t.accent);
            painter.drawText(L"✓", Rect{ circleX - 7.0f, circleY - 7.0f, 14.0f, 14.0f }, t.textOnAccent, 9.5f,
                             FontWeight::Bold, TextAlign::Center, TextVAlign::Middle, false);
        } else {
            painter.strokeRoundRect(Rect{ circleX - 7.0f, circleY - 7.0f, 14.0f, 14.0f }, 7.0f,
                                    Color::rgb(150, 176, 208), 1.3f);
        }
        const float titleX = row.x + 32.0f;
        const float titleWidth = row.width - ((todo->pinned || todo->important) ? 90.0f : 64.0f);
        Color titleColor = selected || hovered ? Color::rgb(246, 251, 255) : Color::rgb(224, 235, 250);
        if (todo->deletedAt != 0) {
            titleColor = Color::rgb(165, 178, 196);
        } else if (todo->done && !batchMode_) {
            titleColor = Color::rgb(150, 168, 190);
        }
        const std::wstring title = todo->title.empty() ? L"未命名待办" : todo->title;
        painter.drawTextStyled(title, Rect{ titleX, row.y + 4.0f, titleWidth, 20.0f }, titleColor, 12.5f,
                               FontWeight::Medium, false, false, todo->done && todo->deletedAt == 0,
                               TextAlign::Left, TextVAlign::Middle, true);
        if (todo->pinned && todo->deletedAt == 0) {
            painter.drawIcon(kSvgPin, Rect{ row.x + row.width - 46.0f, row.y + 7.0f, 13.0f, 13.0f },
                             Color::rgba(255, 205, 130, 235), 1.6f);
        }
        if (todo->deletedAt == 0) {
            const Rect star{ row.x + row.width - 26.0f, row.y + 3.0f, 19.0f, 20.0f };
            painter.drawText(todo->important ? L"★" : L"☆", star,
                             todo->important ? Color::rgb(255, 204, 100) : Color::rgba(214, 226, 244, 225), 14.5f,
                             FontWeight::Medium, TextAlign::Center, TextVAlign::Middle, false);
        }
        float bx = titleX;
        const float by = row.y + 26.0f;
        if (todo->deletedAt != 0) {
            bx += drawBadge(painter, bx, by, 15.0f, L"回收站", Color::rgba(230, 90, 90, 48),
                            Color::rgb(255, 158, 158)) +
                  4.0f;
        } else {
            if (todo->dueDate != 0) {
                bx += drawBadge(painter, bx, by, 15.0f, shortDateText(todo->dueDate), Color::rgba(80, 140, 255, 46),
                                Color::rgb(158, 200, 255)) +
                      4.0f;
            }
            if (!todo->reminder.empty()) {
                bx += drawBadge(painter, bx, by, 15.0f, todo->reminder, Color::rgba(255, 160, 70, 48),
                                Color::rgb(255, 196, 128)) +
                      4.0f;
            }
            if (!todo->listName.empty() && todo->listName != L"收集箱" && bx < row.x + row.width - 60.0f) {
                bx += drawBadge(painter, bx, by, 15.0f, todo->listName, Color::rgba(150, 175, 210, 34),
                                Color::rgb(178, 198, 224)) +
                      4.0f;
            }
            if (!todo->tags.empty() && bx < row.x + row.width - 60.0f) {
                std::size_t start = 0;
                int shown = 0;
                while (start < todo->tags.size() && shown < 2) {
                    std::size_t end = todo->tags.find(L',', start);
                    if (end == std::wstring::npos) {
                        end = todo->tags.size();
                    }
                    std::wstring tag = trimText(todo->tags.substr(start, end - start));
                    if (!tag.empty() && bx < row.x + row.width - 54.0f) {
                        bx += drawBadge(painter, bx, by, 15.0f, tag, Color::rgba(150, 175, 210, 28),
                                        Color::rgb(170, 192, 220)) +
                              4.0f;
                    }
                    start = end + 1;
                    ++shown;
                }
            }
            if (todo->repeat != core::TodoRepeat::None && bx < row.x + row.width - 60.0f) {
                drawBadge(painter, bx, by, 15.0f, core::repeatLabel(todo->repeat, todo->repeatInterval, todo->repeatWeekdays),
                          Color::rgba(140, 165, 205, 30),
                          Color::rgb(170, 195, 225));
            }
        }
        if (!batchMode_ && todo->deletedAt == 0) {
            painter.drawText(L"⋯", Rect{ row.x + row.width - 28.0f, row.y + 22.0f, 22.0f, 20.0f },
                             Color::rgba(214, 226, 244, 225), 15.0f, FontWeight::Medium, TextAlign::Center,
                             TextVAlign::Middle, false);
        }
    });

    calendar_ = body()->add<Calendar>(2026, 12);
    notifyButton_ = body()->add<Button>(L"提醒设置", Button::Kind::Ghost);
    notifyButton_->setTextSize(10.0f);
    notifyButton_->setBounds(Rect{ 796.0f, 11.0f, 84.0f, 22.0f });
    notifyMenu_ = body()->add<ContextMenu>();
    notifyMenu_->setItems(std::vector<ui::CommandItem>{
        { L"提示音：开", L"sound" }, { L"免打扰：关", L"dnd" }, { L"查看通知历史", L"history" } });
    auto rebuildNotifyMenu = [this]() {
        if (notifyMenu_ == nullptr || store_ == nullptr) {
            return;
        }
        const bool soundOn = store_->setting(L"notify_sound", L"1") != L"0";
        const bool dndOn = store_->setting(L"notify_dnd", L"0") == L"1";
        const std::wstring dndStart = store_->setting(L"notify_dnd_start", L"22:00");
        const std::wstring dndEnd = store_->setting(L"notify_dnd_end", L"08:00");
        std::vector<ui::CommandItem> items{
            { soundOn ? L"提示音：开" : L"提示音：关", L"sound" },
            { dndOn ? L"免打扰：开" : L"免打扰：关", L"dnd" } };
        if (dndOn) {
            items.push_back({ L"免打扰开始：" + dndStart, L"dnd_start" });
            items.push_back({ L"免打扰结束：" + dndEnd, L"dnd_end" });
        }
        items.push_back({ L"查看通知历史", L"history" });
        notifyMenu_->setItems(items);
    };
    notifyButton_->setOnClicked([this, rebuildNotifyMenu]() {
        rebuildNotifyMenu();
        const Rect b = notifyButton_->bounds();
        notifyMenu_->openAt(Point{ b.x, b.y + b.height });
    });
    notifyMenu_->setOnSelect([this, rebuildNotifyMenu](const std::wstring& key) {
        if (store_ == nullptr) {
            return;
        }
        if (key == L"sound") {
            const bool soundOn = store_->setting(L"notify_sound", L"1") != L"0";
            store_->setSetting(L"notify_sound", soundOn ? L"0" : L"1");
        } else if (key == L"dnd") {
            const bool dndOn = store_->setting(L"notify_dnd", L"0") == L"1";
            store_->setSetting(L"notify_dnd", dndOn ? L"0" : L"1");
            store_->setSetting(L"notify_dnd_start", L"22:00");
            store_->setSetting(L"notify_dnd_end", L"08:00");
        } else if (key == L"history") {
            if (propertyPicker_ != nullptr && notifyButton_ != nullptr) {
                propertyPicker_->open(PropertyPickerOverlay::Mode::History, notifyButton_->bounds(),
                                      store_->recentNotificationHistory(8), {});
            }
        } else if (key == L"dnd_start" || key == L"dnd_end") {
            if (picker_ != nullptr) {
                const std::wstring raw =
                    store_->setting(key == L"dnd_start" ? L"notify_dnd_start" : L"notify_dnd_end",
                                    key == L"dnd_start" ? L"22:00" : L"08:00");
                int hour = 22;
                int minute = 0;
                swscanf_s(raw.c_str(), L"%d:%d", &hour, &minute);
                pickerIntent_ = key == L"dnd_start" ? 7 : 8;
                picker_->open(DateTimePickerOverlay::Mode::DateTime, core::todayDate(), hour, minute, false,
                              key == L"dnd_start" ? L"免打扰开始时间" : L"免打扰结束时间");
            }
        }
    });
    calInfoLabel_ = body()->add<Label>(L"", Label::TextType::Secondary);
    calInfoLabel_->setFontSize(11.5f);
    calInfoLabel_->setHitTransparent(true);
    weatherLabel_ = body()->add<Label>(L"天气　—°", Label::TextType::Secondary);
    weatherLabel_->setFontSize(12.0f);
    weatherLabel_->setColor(Color::rgb(176, 204, 238));
    weatherLabel_->setHitTransparent(true);
    weatherLabel_->setVisible(false);

    picker_ = body()->add<DateTimePickerOverlay>(body());
    picker_->setOnConfirm([this](int date, int hour, int minute) {
        wchar_t clock[8];
        swprintf_s(clock, L"%02d:%02d", hour, minute);
        const std::wstring time = clock;
        if (pickerIntent_ == 1) {
            quickAddDate_ = date;
            updateQuickAddControls();
        } else if (pickerIntent_ == 2) {
            quickAddDate_ = date;
            quickAddReminder_ = time;
            updateQuickAddControls();
        } else if (pickerIntent_ == 3) {
            core::TodoItem* todo = selectedTodo();
            if (todo != nullptr) {
                todo->dueDate = date;
                todo->remindedFor.clear();
                applyTodoEdit(true);
                updateTodoButtons();
                persistTodos();
                refreshCalendarInfo();
            }
        } else if (pickerIntent_ == 4) {
            core::TodoItem* todo = selectedTodo();
            if (todo != nullptr) {
                todo->dueDate = date;
                todo->reminder = time;
                todo->remindedFor.clear();
                applyTodoEdit(true);
                updateTodoButtons();
                persistTodos();
                refreshCalendarInfo();
            }
        } else if (pickerIntent_ == 5) {
            core::NoteItem* note = selectedNote();
            if (note != nullptr) {
                note->reminderDate = date;
                note->reminder = time;
                note->updatedAt = static_cast<std::int64_t>(std::time(nullptr));
                persistNotes();
                loadSelectedNote();
                updateNoteButtons();
                refreshNotes();
            }
        } else if (pickerIntent_ == 6) {
            core::TodoItem* todo = selectedTodo();
            if (todo != nullptr) {
                todo->repeatEndDate = date;
                applyTodoEdit(true);
                updateTodoButtons();
                persistTodos();
            }
        } else if (pickerIntent_ == 7 || pickerIntent_ == 8) {
            if (store_ != nullptr) {
                store_->setSetting(pickerIntent_ == 7 ? L"notify_dnd_start" : L"notify_dnd_end", time);
            }
        }
    });
    picker_->setOnClear([this] {
        if (pickerIntent_ == 1) {
            quickAddDate_ = 0;
            updateQuickAddControls();
        } else if (pickerIntent_ == 2) {
            quickAddReminder_.clear();
            updateQuickAddControls();
        } else if (pickerIntent_ == 3) {
            core::TodoItem* todo = selectedTodo();
            if (todo != nullptr) {
                todo->dueDate = 0;
                todo->reminder.clear();
                todo->remindedFor.clear();
                applyTodoEdit(true);
                updateTodoButtons();
                persistTodos();
                refreshCalendarInfo();
            }
        } else if (pickerIntent_ == 4) {
            core::TodoItem* todo = selectedTodo();
            if (todo != nullptr) {
                todo->reminder.clear();
                todo->remindedFor.clear();
                applyTodoEdit(true);
                updateTodoButtons();
                persistTodos();
                refreshCalendarInfo();
            }
        } else if (pickerIntent_ == 5) {
            core::NoteItem* note = selectedNote();
            if (note != nullptr) {
                note->reminderDate = 0;
                note->reminder.clear();
                note->updatedAt = static_cast<std::int64_t>(std::time(nullptr));
                persistNotes();
                loadSelectedNote();
                updateNoteButtons();
                refreshNotes();
            }
        } else if (pickerIntent_ == 6) {
            core::TodoItem* todo = selectedTodo();
            if (todo != nullptr) {
                todo->repeatEndDate = 0;
                applyTodoEdit(true);
                updateTodoButtons();
                persistTodos();
            }
        }
    });

    body()->setLayout(std::make_unique<ItemsLayout>(
        this, tabPanel_, dividerLeft_, dividerRight_, searchInput_, filterList_, noteList_, clearDateButton_, todoInput_,
        addTodoButton_, todoList_, todoTitleInput_, todoDetailInput_, todoListRow_, todoTimeInput_,
        todoRepeatSelect_, todoToggleButton_, todoImportantButton_, todoDeleteButton_, todoPinDateButton_,
        todoReminderButton_, todoToNoteButton_, todoTagsRow_, todoHint_, todoSubtaskInput_, addSubtaskButton_,
        deleteSubtaskButton_, todoUndoButton_, subtaskList_, addNoteButton_, noteTitle_,
        noteBody_, noteColorButton_, notePinButton_,
        noteRemindButton_, noteClearReminderButton_, deleteNoteButton_, noteMoreMenu_, noteTrashButton_, noteToTodoButton_,
        noteStickyButton_, noteUndoButton_, noteEditor_,
        noteRemoveImageButton_, noteImages_, noteTimeInput_, noteHint_, calInfoLabel_, weatherLabel_,
        calendar_, batchModeButton_, batchSelectAllButton_, batchDoneButton_, batchImportantButton_, batchDeleteButton_,
        batchHint_, todoHeaderLabel_, subtaskHeaderLabel_, todoDetailBackButton_, todoMoreMenu_,
        todoDateRow_, todoRemindRow_, todoRepeatRow_,
        quickDateSelect_, quickRemindSelect_,
        quickListSelect_, noteFilterSelect_, noteColorSelect_, quickDateChip_, quickRemindChip_, noteColorDots_));

    filterModel_.rows = { L"今天", L"即将到来", L"全部任务", L"重要", L"已完成", L"回收站" };

    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    selectedDayYear_ = local.tm_year + 1900;
    selectedDayMonth_ = local.tm_mon + 1;
    selectedDayOfMonth_ = local.tm_mday;
    selectedDay_ = core::makeDate(selectedDayYear_, selectedDayMonth_, selectedDayOfMonth_);
    calendar_->setToday(selectedDayYear_, selectedDayMonth_, selectedDayOfMonth_);
    calendar_->setSelectedDate(selectedDayYear_, selectedDayMonth_, selectedDayOfMonth_);
    calendar_->setDisplayedMonth(selectedDayYear_, selectedDayMonth_);

    tabPanel_->setOnChanged([this](int index) { showTab(index); });

    filterList_->setOnSelectionChanged([this](int row) {
        const int smartCount = static_cast<int>(sizeof(kFilters) / sizeof(kFilters[0]));
        if (row < 0) {
            return;
        }
        if (row == smartCount) {
            refreshFilters();
            return;
        }
        if (row < smartCount) {
            filter_ = kFilters[row];
            listFilterActive_ = false;
            listFilter_.clear();
            dateFilterActive_ = false;
        } else {
            const int listIndex = row - smartCount - 1;
            if (listIndex < 0 || listIndex >= static_cast<int>(customLists_.size())) {
                return;
            }
            listFilterActive_ = true;
            listFilter_ = customLists_[static_cast<std::size_t>(listIndex)];
            filter_ = core::TodoFilter::All;
            dateFilterActive_ = false;
        }
        todoDetailOpen_ = false;
        quickAddList_ = listFilterActive_ ? listFilter_ : L"收集箱";
        quickAddDate_ = 0;
        quickAddReminder_.clear();
        if (batchMode_) {
            batchSelected_.clear();
        }
        refreshTodos();
        refreshCalendarInfo();
        updateTodoViewVisibility();
    });

    searchInput_->setOnChanged([this](const std::wstring&) {
        if (tab_ == 0) {
            refreshTodos();
        } else {
            refreshNotes();
        }
        refreshCalendarInfo();
    });

    clearDateButton_->setOnClicked([this] { clearDateFilter(); });

    auto addTodoAction = [this] { addTodoFromInput(); };
    addTodoButton_->setOnClicked(addTodoAction);
    todoInput_->setOnSubmit([addTodoAction](const std::wstring&) { addTodoAction(); });
    todoDetailBackButton_->setOnClicked([this] {
        todoDetailOpen_ = false;
        suppressTodoSelection_ = true;
        selectedTodoRow_ = -1;
        todoList_->setSelectedIndex(-1);
        suppressTodoSelection_ = false;
        updateTodoViewVisibility();
    });
    quickDateChip_->setOnClicked([this] {
        if (picker_ == nullptr) {
            return;
        }
        pickerIntent_ = 1;
        const int base = quickAddDate_ > 0 ? quickAddDate_ : (selectedDay_ > 0 ? selectedDay_ : core::todayDate());
        picker_->open(DateTimePickerOverlay::Mode::DateOnly, base, 9, 0, true, L"选择日期");
    });
    quickRemindChip_->setOnClicked([this] {
        if (picker_ == nullptr) {
            return;
        }
        pickerIntent_ = 2;
        int hour = 9;
        int minute = 0;
        if (!quickAddReminder_.empty()) {
            unsigned hh = 9;
            unsigned mm = 0;
            if (swscanf_s(quickAddReminder_.c_str(), L"%u:%u", &hh, &mm) == 2) {
                hour = static_cast<int>(hh);
                minute = static_cast<int>(mm);
            }
        }
        const int base = quickAddDate_ > 0 ? quickAddDate_
                                           : ((dateFilterActive_ && selectedDay_ > 0) ? selectedDay_ : core::todayDate());
        picker_->open(DateTimePickerOverlay::Mode::DateTime, base, hour, minute, true, L"选择提醒时间");
    });
    quickListSelect_->setOnChanged([this](int index) {
        if (loadingQuick_) {
            return;
        }
        const auto& options = quickListSelect_->options();
        if (index >= 0 && index < static_cast<int>(options.size())) {
            quickAddList_ = options[static_cast<std::size_t>(index)];
        }
    });
    noteFilterSelect_->setOnChanged([this](int index) {
        if (loadingNote_) {
            return;
        }
        noteFilter_ = std::clamp(index, 0, 4);
        noteTrashView_ = noteFilter_ == 4;
        refreshNotes();
    });
    noteColorSelect_->setOnChanged([this](int index) {
        if (loadingNote_) {
            return;
        }
        core::NoteItem* note = selectedNote();
        if (note == nullptr) {
            return;
        }
        note->color = std::clamp(index, 0, 5);
        note->updatedAt = static_cast<std::int64_t>(std::time(nullptr));
        persistNotes();
        updateNoteButtons();
    });

    todoList_->setOnSelectionChanged([this](int row) {
        if (suppressTodoSelection_) {
            return;
        }
        selectedTodoRow_ = row;
        if (batchMode_) {
            const int id = selectedTodoId();
            if (id >= 0) {
                toggleBatchItem(static_cast<std::uint32_t>(id));
            }
            return;
        }
        loadSelectedTodo();
    });
    todoList_->setOnRowClickedAt([this](int row, float localX, float localY) {
        if (batchMode_ || row < 0 || row >= static_cast<int>(filteredIds_.size()) || store_ == nullptr) {
            return;
        }
        const int id = static_cast<int>(filteredIds_[static_cast<std::size_t>(row)]);
        core::TodoItem* todo = store_->findTodo(static_cast<std::uint32_t>(id));
        if (todo == nullptr) {
            return;
        }
        // 行首圆形勾选框独立热区：点勾选直接切换完成，不进入详情。
        if (localX >= 4.0f && localX <= 40.0f && localY >= 0.0f && localY <= 38.0f) {
            store_->toggleTodoDone(static_cast<std::uint32_t>(id));
            persistTodos();
            refreshTodos();
            refreshCalendarInfo();
            if (todoHint_ != nullptr) {
                todoHint_->setText(todo->done ? L"已完成：点击勾选框可恢复" : L"已恢复为未完成");
            }
            return;
        }
        // 行右侧星标独立热区：切换重要，不进入详情。
        if (localX >= todoList_->width() - 36.0f && localY <= 26.0f) {
            todo->important = !todo->important;
            persistTodos();
            refreshTodos();
            refreshCalendarInfo();
            if (todoHint_ != nullptr) {
                todoHint_->setText(todo->important ? L"已标为重要" : L"已取消重要");
            }
            return;
        }
        // 行右下角悬浮“⋯”更多操作：打开行菜单，不进入详情。
        if (localX >= todoList_->width() - 36.0f && localY > 26.0f && todoRowMenu_ != nullptr) {
            rowMenuRow_ = row;
            todoRowMenu_->setItems(std::vector<ui::CommandItem>{
                { L"打开详情", L"open" },
                { todo->pinned ? L"取消置顶" : L"置顶任务", L"pin" },
                { todo->important ? L"取消重要" : L"标为重要", L"important" },
                { todo->deletedAt != 0 ? L"恢复" : L"移入回收站", L"delete" } });
            const Rect lb = todoList_->bounds();
            const float menuY = lb.y + static_cast<float>(row) * todoList_->rowHeight() -
                                todoList_->scrollOffset() + localY;
            todoRowMenu_->openAt(Point{ lb.x + lb.width - 152.0f, menuY });
            return;
        }
        selectedTodoRow_ = row;
        loadSelectedTodo();
        todoDetailOpen_ = true;
        updateTodoViewVisibility();
    });
    todoList_->setOnActivated([this](int row) {
        if (batchMode_) {
            selectedTodoRow_ = row;
            const int id = selectedTodoId();
            if (id >= 0) {
                toggleBatchItem(static_cast<std::uint32_t>(id));
            }
            return;
        }
        if (row < 0 || row >= static_cast<int>(filteredIds_.size())) {
            return;
        }
        selectedTodoRow_ = row;
        loadSelectedTodo();
        todoDetailOpen_ = true;
        updateTodoViewVisibility();
    });

    todoRowMenu_ = body()->add<ContextMenu>();
    todoRowMenu_->setItems(std::vector<ui::CommandItem>{ { L"打开详情", L"open" } });
    todoRowMenu_->setOnSelect([this](const std::wstring& key) {
        const int row = rowMenuRow_;
        if (row < 0 || row >= static_cast<int>(filteredIds_.size()) || store_ == nullptr) {
            return;
        }
        const std::uint32_t id = filteredIds_[static_cast<std::size_t>(row)];
        core::TodoItem* todo = store_->findTodo(id);
        if (todo == nullptr) {
            return;
        }
        if (key == L"open") {
            selectedTodoRow_ = row;
            loadSelectedTodo();
            todoDetailOpen_ = true;
            updateTodoViewVisibility();
            return;
        }
        if (key == L"pin") {
            todo->pinned = !todo->pinned;
            persistTodos();
            refreshTodos();
            updateTodoButtons();
            return;
        }
        if (key == L"important") {
            todo->important = !todo->important;
            persistTodos();
            refreshTodos();
            refreshCalendarInfo();
            return;
        }
        if (key == L"delete") {
            if (todo->deletedAt != 0) {
                store_->restoreTodo(id);
                if (lastDeletedTodoId_ == id) {
                    lastDeletedTodoId_ = 0;
                }
            } else if (store_->removeTodo(id)) {
                lastDeletedTodoId_ = id;
            }
            persistTodos();
            refreshFilters();
            refreshTodos();
            refreshCalendarInfo();
        }
    });
    todoList_->setOnRowDrag([this](int row, float pageX, float pageY, bool finished) {
        if (batchMode_ || tab_ != 0 || store_ == nullptr || row < 0 ||
            row >= static_cast<int>(filteredIds_.size())) {
            return;
        }
        const Rect calBounds = calendar_->absoluteBounds();
        const Point local{ pageX - calBounds.x, pageY - calBounds.y };
        int year = 0;
        int month = 0;
        int day = 0;
        const bool over = calendar_->dateAt(local, year, month, day);
        const Rect listBounds = todoList_->absoluteBounds();
        const bool overList = todoList_->visible() && !filteredIds_.empty() && pageX >= listBounds.x &&
                              pageX <= listBounds.x + listBounds.width && pageY >= listBounds.y &&
                              pageY <= listBounds.y + listBounds.height;
        int targetRow = -1;
        if (overList) {
            const float localY = pageY - listBounds.y + todoList_->scrollOffset();
            targetRow = std::clamp(static_cast<int>(localY / todoList_->rowHeight()), 0,
                                   static_cast<int>(filteredIds_.size()) - 1);
        }
        const std::uint32_t draggedId = filteredIds_[static_cast<std::size_t>(row)];
        const core::TodoItem* dragged = store_->findTodo(draggedId);
        if (dragged == nullptr) {
            return;
        }
        auto sameGroup = [&](int index) {
            const core::TodoItem* other = store_->findTodo(filteredIds_[static_cast<std::size_t>(index)]);
            return other != nullptr && other->pinned == dragged->pinned && other->done == dragged->done;
        };
        int groupStart = row;
        while (groupStart > 0 && sameGroup(groupStart - 1)) {
            --groupStart;
        }
        int groupEnd = row;
        const int listCount = static_cast<int>(filteredIds_.size());
        while (groupEnd + 1 < listCount && sameGroup(groupEnd + 1)) {
            ++groupEnd;
        }
        auto clampToGroup = [&](int target) {
            return std::clamp(target, groupStart, groupEnd);
        };
        if (!finished) {
            if (overList) {
                const float listLocalY = pageY - listBounds.y;
                if (listLocalY < todoList_->rowHeight()) {
                    todoList_->scrollBy(-todoList_->rowHeight());
                } else if (listLocalY > listBounds.height - todoList_->rowHeight()) {
                    todoList_->scrollBy(todoList_->rowHeight());
                }
                const float scrolledY = pageY - listBounds.y + todoList_->scrollOffset();
                const int rawTarget = std::clamp(static_cast<int>(scrolledY / todoList_->rowHeight()), 0,
                                                 listCount - 1);
                targetRow = clampToGroup(rawTarget);
                if (targetRow != rawTarget) {
                    calInfoLabel_->setText(L"仅可在同一置顶/完成分组内调整顺序");
                } else {
                    calInfoLabel_->setText(L"松开以移动到第 " + std::to_wstring(targetRow + 1) + L" 位");
                }
                return;
            }
            if (over) {
                calInfoLabel_->setText(L"松开以改期到 " + dateText(core::makeDate(year, month, day)));
            }
            return;
        }
        if (overList && targetRow >= 0) {
            targetRow = clampToGroup(targetRow);
            if (targetRow != row) {
                const std::uint32_t moved = draggedId;
                std::vector<std::uint32_t> ids = filteredIds_;
                ids.erase(ids.begin() + row);
                ids.insert(ids.begin() + std::clamp(targetRow, 0, static_cast<int>(ids.size())), moved);
                for (int i = 0; i < static_cast<int>(ids.size()); ++i) {
                    if (core::TodoItem* item = store_->findTodo(ids[static_cast<std::size_t>(i)])) {
                        item->sortOrder = (i + 1) * 10;
                    }
                }
                persistTodos();
                refreshTodos();
                if (todoHint_ != nullptr) {
                    todoHint_->setText(L"已调整待办顺序");
                }
            }
            refreshCalendarInfo();
            return;
        }
        if (!over) {
            refreshCalendarInfo();
            return;
        }
        const int id = static_cast<int>(filteredIds_[static_cast<std::size_t>(row)]);
        core::TodoItem* todo = store_->findTodo(static_cast<std::uint32_t>(id));
        if (todo == nullptr) {
            refreshCalendarInfo();
            return;
        }
        const int newDate = core::makeDate(year, month, day);
        todo->dueDate = newDate;
        todo->remindedFor.clear();
        persistTodos();
        refreshTodos();
        refreshCalendarInfo();
        if (todoHint_ != nullptr) {
            todoHint_->setText(L"已改期到 " + shortDateText(newDate));
        }
    });

    todoTitleInput_->setOnChanged([this](const std::wstring&) { applyTodoEdit(true); });
    todoDetailInput_->setOnChanged([this](const std::wstring&) { applyTodoEdit(true); });
    todoListInput_->setOnChanged([this](const std::wstring&) { applyTodoEdit(true); });
    todoTagsInput_->setOnChanged([this](const std::wstring&) { applyTodoEdit(true); });
    todoRepeatSelect_->setOnChanged([this](int index) {
        if (loadingTodo_ || store_ == nullptr) {
            return;
        }
        core::TodoItem* todo = selectedTodo();
        if (todo == nullptr) {
            return;
        }
        const int count = static_cast<int>(sizeof(kRepeatChoices) / sizeof(kRepeatChoices[0]));
        const RepeatChoice& choice = kRepeatChoices[std::clamp(index, 0, count - 1)];
        todo->repeat = choice.repeat;
        todo->repeatInterval = choice.interval;
        todo->repeatWeekdays = 0;
        if (todo->repeat == core::TodoRepeat::None) {
            todo->repeatEndDate = 0;
        }
        persistTodos();
        applyTodoEdit(true);
    });

    todoToggleButton_->setOnClicked([this] {
        const int id = selectedTodoId();
        if (store_ == nullptr || id < 0) {
            return;
        }
        store_->toggleTodoDone(static_cast<std::uint32_t>(id));
        persistTodos();
        refreshTodos();
        refreshCalendarInfo();
    });
    todoImportantButton_->setOnClicked([this] {
        core::TodoItem* todo = selectedTodo();
        if (todo == nullptr) {
            return;
        }
        todo->important = !todo->important;
        persistTodos();
        refreshTodos();
    });
    todoDeleteButton_->setOnClicked([this] { deleteSelectedTodoFromDetail(); });
    todoUndoButton_->setOnClicked([this] {
        if (store_ == nullptr || lastDeletedTodoId_ == 0) {
            return;
        }
        store_->restoreTodo(lastDeletedTodoId_);
        lastDeletedTodoId_ = 0;
        persistTodos();
        refreshFilters();
        refreshTodos();
        refreshCalendarInfo();
    });
    batchModeButton_->setOnClicked([this] { setBatchMode(!batchMode_); });
    batchSelectAllButton_->setOnClicked([this] {
        if (!batchMode_) {
            return;
        }
        bool allSelected = !filteredIds_.empty();
        for (std::uint32_t id : filteredIds_) {
            if (batchSelected_.count(id) == 0) {
                allSelected = false;
                break;
            }
        }
        for (std::uint32_t id : filteredIds_) {
            if (allSelected) {
                batchSelected_.erase(id);
            } else {
                batchSelected_.insert(id);
            }
        }
        refreshTodos();
        updateBatchHint();
    });
    batchDoneButton_->setOnClicked([this] {
        if (store_ == nullptr || batchSelected_.empty()) {
            return;
        }
        const std::vector<std::uint32_t> ids(batchSelected_.begin(), batchSelected_.end());
        for (std::uint32_t id : ids) {
            if (const core::TodoItem* todo = store_->findTodo(id)) {
                if (!todo->done) {
                    store_->toggleTodoDone(id);
                }
            }
        }
        batchSelected_.clear();
        persistTodos();
        refreshFilters();
        refreshTodos();
        refreshCalendarInfo();
        updateBatchHint();
    });
    batchImportantButton_->setOnClicked([this] {
        if (store_ == nullptr || batchSelected_.empty()) {
            return;
        }
        bool allImportant = true;
        for (std::uint32_t id : batchSelected_) {
            if (const core::TodoItem* todo = store_->findTodo(id)) {
                if (!todo->important) {
                    allImportant = false;
                    break;
                }
            }
        }
        for (std::uint32_t id : batchSelected_) {
            if (core::TodoItem* todo = store_->findTodo(id)) {
                todo->important = !allImportant;
            }
        }
        persistTodos();
        refreshTodos();
        updateBatchHint();
    });
    batchDeleteButton_->setOnClicked([this] {
        if (store_ == nullptr || batchSelected_.empty()) {
            return;
        }
        const std::vector<std::uint32_t> ids(batchSelected_.begin(), batchSelected_.end());
        const bool restoring = filter_ == core::TodoFilter::Trash;
        std::uint32_t lastId = 0;
        for (std::uint32_t id : ids) {
            if (restoring) {
                store_->restoreTodo(id);
            } else if (store_->removeTodo(id)) {
                lastId = id;
            }
        }
        if (!restoring && lastId != 0) {
            lastDeletedTodoId_ = lastId;
        }
        batchSelected_.clear();
        persistTodos();
        refreshFilters();
        refreshTodos();
        refreshCalendarInfo();
        updateBatchHint();
    });
    todoPinDateButton_->setOnClicked([this] {
        core::TodoItem* todo = selectedTodo();
        if (todo == nullptr || picker_ == nullptr) {
            return;
        }
        pickerIntent_ = 3;
        const int base = todo->dueDate > 0 ? todo->dueDate : (selectedDay_ > 0 ? selectedDay_ : core::todayDate());
        picker_->open(DateTimePickerOverlay::Mode::DateOnly, base, 9, 0, true, L"选择日期");
    });
    todoReminderButton_->setOnClicked([this] {
        core::TodoItem* todo = selectedTodo();
        if (todo == nullptr || picker_ == nullptr) {
            return;
        }
        int hour = 9;
        int minute = 0;
        if (!todo->reminder.empty()) {
            unsigned hh = 9;
            unsigned mm = 0;
            if (swscanf_s(todo->reminder.c_str(), L"%u:%u", &hh, &mm) == 2) {
                hour = static_cast<int>(hh);
                minute = static_cast<int>(mm);
            }
        }
        pickerIntent_ = 4;
        const int base = todo->dueDate > 0 ? todo->dueDate : (selectedDay_ > 0 ? selectedDay_ : core::todayDate());
        picker_->open(DateTimePickerOverlay::Mode::DateTime, base, hour, minute, true, L"选择提醒时间");
    });

    todoToNoteButton_->setOnClicked([this] { convertSelectedTodoToNote(); });

    addSubtaskButton_->setOnClicked([this] { addSubtaskFromInput(); });
    todoSubtaskInput_->setOnSubmit([this](const std::wstring&) { addSubtaskFromInput(); });
    subtaskList_->setOnSelectionChanged([this](int) { updateSubtaskControls(); });
    subtaskList_->setOnActivated([this](int row) {
        const int id = selectedTodoId();
        if (store_ == nullptr || id < 0 ||
            !store_->toggleTodoSubtask(static_cast<std::uint32_t>(id), row)) {
            return;
        }
        persistTodos();
        refreshSubtasks();
        refreshTodos();
    });
    deleteSubtaskButton_->setOnClicked([this] {
        const int id = selectedTodoId();
        const int row = subtaskList_->selectedIndex();
        if (store_ == nullptr || id < 0 || row < 0 ||
            !store_->removeTodoSubtask(static_cast<std::uint32_t>(id), row)) {
            return;
        }
        persistTodos();
        refreshSubtasks();
        refreshTodos();
    });

    addNoteButton_->setOnClicked([this] { addNoteAndSelect(); });
    noteList_->setOnSelectionChanged([this](int row) {
        if (suppressNoteSelection_) {
            return;
        }
        selectedNoteRow_ = row;
        loadSelectedNote();
    });
    noteTitle_->setOnChanged([this](const std::wstring&) { applyNoteEdit(true); });
    noteEditor_->setOnChanged([this](const std::wstring&) { applyNoteEdit(true); });
    noteEditor_->setOnImageRequested([this] { pickNoteImages(); });
    noteRemoveImageButton_->setOnClicked([this] { removeSelectedNoteImage(); });
    noteImages_->setOnSelectionChanged([this](int) { updateNoteButtons(); });
    noteColorButton_->setOnClicked([this] {
        core::NoteItem* note = selectedNote();
        if (note == nullptr) {
            return;
        }
        note->color = (note->color + 1) % 6;
        note->updatedAt = static_cast<std::int64_t>(std::time(nullptr));
        persistNotes();
        updateNoteButtons();
        refreshNotes();
    });
    notePinButton_->setOnClicked([this] {
        core::NoteItem* note = selectedNote();
        if (note == nullptr) {
            return;
        }
        note->pinned = !note->pinned;
        note->updatedAt = static_cast<std::int64_t>(std::time(nullptr));
        persistNotes();
        refreshNotes();
    });
    noteRemindButton_->setOnClicked([this] {
        core::NoteItem* note = selectedNote();
        if (note == nullptr || picker_ == nullptr) {
            return;
        }
        int hour = 9;
        int minute = 0;
        if (!note->reminder.empty()) {
            unsigned hh = 9;
            unsigned mm = 0;
            if (swscanf_s(note->reminder.c_str(), L"%u:%u", &hh, &mm) == 2) {
                hour = static_cast<int>(hh);
                minute = static_cast<int>(mm);
            }
        }
        pickerIntent_ = 5;
        const int base = note->reminderDate > 0 ? note->reminderDate
                                                : (selectedDay_ > 0 ? selectedDay_ : core::todayDate());
        picker_->open(DateTimePickerOverlay::Mode::DateTime, base, hour, minute, true, L"选择提醒时间");
    });
    noteClearReminderButton_->setOnClicked([this] {
        core::NoteItem* note = selectedNote();
        if (note == nullptr) {
            return;
        }
        note->reminderDate = 0;
        note->reminder.clear();
        note->updatedAt = static_cast<std::int64_t>(std::time(nullptr));
        persistNotes();
        refreshNotes();
        refreshCalendarInfo();
    });
    deleteNoteButton_->setOnClicked([this] { toggleSelectedNoteTrash(); });
    noteUndoButton_->setOnClicked([this] {
        if (store_ == nullptr || lastDeletedNoteId_ == 0) {
            return;
        }
        store_->restoreNote(lastDeletedNoteId_);
        lastDeletedNoteId_ = 0;
        persistNotes();
        refreshNotes();
        if (onStickyRequested_) {
            onStickyRequested_(0);
        }
    });
    noteToTodoButton_->setOnClicked([this] { convertSelectedNoteToTodo(); });
    noteStickyButton_->setOnClicked([this] {
        core::NoteItem* note = selectedNote();
        if (note == nullptr) {
            return;
        }
        if (note->sticky && note->stickySleep) {
            note->stickySleep = false;
        } else {
            note->sticky = !note->sticky;
            if (note->sticky) {
                note->stickySleep = false;
            }
        }
        note->updatedAt = static_cast<std::int64_t>(std::time(nullptr));
        const std::uint32_t id = note->id;
        persistNotes();
        updateNoteButtons();
        if (onStickyRequested_) {
            onStickyRequested_(id);
        }
    });
    noteTrashButton_->setOnClicked([this] {
        noteTrashView_ = !noteTrashView_;
        noteTrashButton_->setText(noteTrashView_ ? L"返回便签" : L"回收站");
        refreshNotes();
        updateNoteButtons();
    });

    calendar_->setMarkerProvider([this](int year, int month, int day) -> int {
        if (store_ == nullptr) {
            return 0;
        }
        const int date = core::makeDate(year, month, day);
        int mask = 0;
        for (const core::TodoItem& todo : store_->todos()) {
            if (todo.deletedAt == 0 && todo.dueDate == date) {
                mask |= 1;
                break;
            }
        }
        for (const core::NoteItem& note : store_->notes()) {
            if (note.deletedAt == 0 && note.reminderDate == date && !note.reminder.empty()) {
                mask |= 2;
                break;
            }
        }
        return mask;
    });
    calendar_->setOnDateSelected([this](int year, int month, int day) {
        selectedDayYear_ = year;
        selectedDayMonth_ = month;
        selectedDayOfMonth_ = day;
        selectedDay_ = core::makeDate(year, month, day);
        dateFilterActive_ = true;
        if (tab_ == 0) {
            quickAddDate_ = selectedDay_;
            updateQuickAddControls();
        }
        if (batchMode_) {
            batchSelected_.clear();
        }
        if (tab_ == 0) {
            refreshTodos();
            updateTodoViewVisibility();
        } else {
            refreshNotes();
        }
        refreshCalendarInfo();
    });

    body()->applyLayout();
    showTab(0);
}

void ItemsPage::setWeatherText(std::wstring text)
{
    if (weatherLabel_ == nullptr) {
        return;
    }
    weatherLabel_->setText(text.empty() ? L"天气　—°" : text);
    weatherLabel_->setVisible(!text.empty());
}

void ItemsPage::setStore(core::ItemsStore* store)
{
    store_ = store;
    refreshAll();
}

void ItemsPage::setOnTodosChanged(std::function<void()> callback)
{
    onTodosChanged_ = std::move(callback);
}

void ItemsPage::setOnNotesChanged(std::function<void()> callback)
{
    onNotesChanged_ = std::move(callback);
}

void ItemsPage::setOnStickyRequested(std::function<void(std::uint32_t)> callback)
{
    onStickyRequested_ = std::move(callback);
}

void ItemsPage::openTodoById(std::uint32_t id)
{
    if (store_ == nullptr) {
        return;
    }
    core::TodoItem* todo = store_->findTodo(id);
    if (todo == nullptr || todo->deletedAt != 0) {
        return;
    }
    filter_ = core::TodoFilter::All;
    dateFilterActive_ = false;
    listFilterActive_ = false;
    if (searchInput_ != nullptr) {
        searchInput_->setText(L"");
    }
    showTab(0);
    refreshTodos();
    for (int i = 0; i < static_cast<int>(filteredIds_.size()); ++i) {
        if (static_cast<std::uint32_t>(filteredIds_[static_cast<std::size_t>(i)]) == id) {
            selectedTodoRow_ = i;
            todoList_->setSelectedIndex(i);
            loadSelectedTodo();
            break;
        }
    }
}

void ItemsPage::openNoteById(std::uint32_t id)
{
    if (store_ == nullptr) {
        return;
    }
    core::NoteItem* note = store_->findNote(id);
    if (note == nullptr || note->deletedAt != 0) {
        return;
    }
    noteFilter_ = 0;
    noteTrashView_ = false;
    if (searchInput_ != nullptr) {
        searchInput_->setText(L"");
    }
    showTab(1);
    refreshNotes();
    for (int row = 0; row < static_cast<int>(noteRows_.size()); ++row) {
        const int idx = noteRows_[static_cast<std::size_t>(row)];
        if (idx >= 0 && idx < static_cast<int>(store_->notes().size()) &&
            store_->notes()[static_cast<std::size_t>(idx)].id == id) {
            selectedNoteRow_ = row;
            noteList_->setSelectedIndex(row);
            loadSelectedNote();
            break;
        }
    }
}

void ItemsPage::refreshAll()
{
    refreshFilters();
    if (tab_ == 0) {
        refreshTodos();
    } else {
        refreshNotes();
    }
    refreshCalendarInfo();
}

void ItemsPage::refreshFilters()
{
    const int smartCount = static_cast<int>(sizeof(kFilters) / sizeof(kFilters[0]));
    customLists_.clear();
    customLists_.push_back(L"收集箱");
    if (store_ != nullptr) {
        for (const core::TodoItem& todo : store_->todos()) {
            if (todo.deletedAt != 0) {
                continue;
            }
            const std::wstring name = trimText(todo.listName).empty() ? L"收集箱" : trimText(todo.listName);
            if (std::find(customLists_.begin(), customLists_.end(), name) == customLists_.end()) {
                customLists_.push_back(name);
            }
        }
    }
    // Keep 收集箱 first, sort the remaining named lists alphabetically.
    if (customLists_.size() > 2) {
        std::sort(customLists_.begin() + 1, customLists_.end(), [](const std::wstring& a, const std::wstring& b) {
            return toLower(a) < toLower(b);
        });
    }
    if (listFilterActive_ &&
        std::find(customLists_.begin(), customLists_.end(), listFilter_) == customLists_.end()) {
        listFilterActive_ = false;
        listFilter_.clear();
    }

    filterModel_.rows.clear();
    for (const wchar_t* label : kFilterLabels) {
        filterModel_.rows.push_back(label);
    }
    filterModel_.rows.push_back(L"我的清单");
    for (const std::wstring& name : customLists_) {
        filterModel_.rows.push_back(name);
    }

    int index = 0;
    if (listFilterActive_) {
        for (int i = 0; i < static_cast<int>(customLists_.size()); ++i) {
            if (customLists_[static_cast<std::size_t>(i)] == listFilter_) {
                index = smartCount + 1 + i;
                break;
            }
        }
    } else {
        for (int i = 0; i < smartCount; ++i) {
            if (kFilters[i] == filter_) {
                index = i;
                break;
            }
        }
    }
    suppressTodoSelection_ = true;
    filterList_->setModel(&filterModel_);
    filterList_->setSelectedIndex(index);
    suppressTodoSelection_ = false;
    updateQuickAddControls();
}

std::wstring ItemsPage::searchQuery() const
{
    return trimText(searchInput_ != nullptr ? searchInput_->text() : L"");
}

void ItemsPage::refreshTodos()
{
    const int prevId = selectedTodoId();
    filteredIds_.clear();
    todoModel_.rows.clear();
    if (store_ != nullptr) {
        const int today = core::todayDate();
        const std::wstring query = searchQuery();
        std::vector<const core::TodoItem*> items;
        if (listFilterActive_) {
            for (const auto& todo : store_->todos()) {
                if (todo.deletedAt != 0) {
                    continue;
                }
                const std::wstring name = trimText(todo.listName).empty() ? L"收集箱" : trimText(todo.listName);
                if (name != listFilter_) {
                    continue;
                }
                if (dateFilterActive_ && !core::todoMatchesDate(todo, selectedDay_)) {
                    continue;
                }
                items.push_back(&todo);
            }
        } else if (dateFilterActive_) {
            for (const auto& todo : store_->todos()) {
                if (todo.deletedAt != 0 || !core::todoMatchesDate(todo, selectedDay_)) {
                    continue;
                }
                if (todo.done && filter_ == core::TodoFilter::Today) {
                    continue;
                }
                items.push_back(&todo);
            }
        } else {
            for (std::uint32_t id : store_->filterTodos(filter_, today)) {
                if (const core::TodoItem* todo = store_->findTodo(id)) {
                    items.push_back(todo);
                }
            }
        }
        if (!query.empty()) {
            items.erase(std::remove_if(items.begin(), items.end(), [&](const core::TodoItem* todo) {
                            if (containsNoCase(todo->title, query) || containsNoCase(todo->detail, query) ||
                                containsNoCase(todo->listName, query) || containsNoCase(todo->tags, query)) {
                                return false;
                            }
                            for (const core::TodoSubtask& subtask : todo->subtasks) {
                                if (containsNoCase(subtask.text, query)) {
                                    return false;
                                }
                            }
                            return true;
                        }),
                        items.end());
        }
        std::sort(items.begin(), items.end(), [&](const core::TodoItem* a, const core::TodoItem* b) {
            if (a->pinned != b->pinned) return a->pinned;
            if (a->done != b->done) return !a->done;
            if (a->sortOrder != b->sortOrder) return a->sortOrder < b->sortOrder;
            if (!dateFilterActive_) {
                if (a->dueDate != b->dueDate) {
                    if (a->dueDate == 0) return false;
                    if (b->dueDate == 0) return true;
                    return a->dueDate < b->dueDate;
                }
            }
            if (a->important != b->important) return a->important;
            return a->id < b->id;
        });
        for (const core::TodoItem* todo : items) {
            filteredIds_.push_back(todo->id);
            std::wstring row = formatTodoRow(*todo);
            if (batchMode_) {
                row = (batchSelected_.count(todo->id) != 0 ? L"☑ " : L"☐ ") + row;
            }
            todoModel_.rows.push_back(std::move(row));
        }
    }
    suppressTodoSelection_ = true;
    todoList_->setModel(&todoModel_);
    int selectRow = -1;
    if (!filteredIds_.empty()) {
        selectRow = 0;
        if (prevId >= 0) {
            for (int i = 0; i < static_cast<int>(filteredIds_.size()); ++i) {
                if (static_cast<int>(filteredIds_[static_cast<std::size_t>(i)]) == prevId) {
                    selectRow = i;
                    break;
                }
            }
        }
        selectedTodoRow_ = selectRow;
        todoList_->setSelectedIndex(selectRow);
    } else {
        selectedTodoRow_ = -1;
    }
    suppressTodoSelection_ = false;
    todoList_->invalidate();
    if (todoHeaderLabel_ != nullptr) {
        std::wstring title = listFilterActive_ ? listFilter_ : L"全部任务";
        if (!listFilterActive_) {
            for (int i = 0; i < static_cast<int>(sizeof(kFilters) / sizeof(kFilters[0])); ++i) {
                if (kFilters[i] == filter_) {
                    title = kFilterLabels[i];
                    break;
                }
            }
        }
        if (dateFilterActive_ && selectedDay_ > 0) {
            title = shortDateText(selectedDay_) + L" · " + title;
        }
        title += L"  " + std::to_wstring(filteredIds_.size());
        todoHeaderLabel_->setText(title);
    }
    if (batchMode_) {
        suppressTodoSelection_ = true;
        todoList_->setSelectedIndex(-1);
        selectedTodoRow_ = -1;
        suppressTodoSelection_ = false;
        todoList_->invalidate();
        updateBatchHint();
    } else {
        loadSelectedTodo();
    }
    const bool hasItems = !filteredIds_.empty();
    if (batchModeButton_ != nullptr) {
        batchModeButton_->setEnabled(hasItems);
    }
    if (batchSelectAllButton_ != nullptr) {
        batchSelectAllButton_->setEnabled(hasItems);
    }
    if (!hasItems && batchMode_) {
        batchMode_ = false;
        batchSelected_.clear();
        batchModeButton_->setText(L"选择");
        updateBatchVisibility();
        updateTodoViewVisibility();
    }
}

void ItemsPage::refreshNotes()
{
    const int prevId = selectedNoteId();
    noteRows_.clear();
    noteModel_.rows.clear();
    if (store_ != nullptr) {
        const std::wstring query = searchQuery();
        const auto& notes = store_->notes();
        std::vector<int> indices;
        for (int i = 0; i < static_cast<int>(notes.size()); ++i) {
            const core::NoteItem& note = notes[static_cast<std::size_t>(i)];
            const bool isDeleted = note.deletedAt != 0;
            if (noteFilter_ == 4) {
                if (!isDeleted) {
                    continue;
                }
            } else {
                if (isDeleted) {
                    continue;
                }
                if (noteFilter_ == 1 && !note.pinned) {
                    continue;
                }
                if (noteFilter_ == 2 && (!note.sticky || note.stickySleep)) {
                    continue;
                }
                if (noteFilter_ == 3 && (note.reminderDate == 0 || note.reminder.empty())) {
                    continue;
                }
            }
            if (dateFilterActive_ && noteFilter_ != 4 &&
                (note.reminderDate == 0 || note.reminderDate != selectedDay_)) {
                continue;
            }
            if (!query.empty() && !containsNoCase(note.title, query) && !containsNoCase(note.body, query)) {
                continue;
            }
            indices.push_back(i);
        }
        std::sort(indices.begin(), indices.end(), [&](int a, int b) {
            const core::NoteItem& na = notes[static_cast<std::size_t>(a)];
            const core::NoteItem& nb = notes[static_cast<std::size_t>(b)];
            if (na.pinned != nb.pinned) return na.pinned;
            if (na.updatedAt != nb.updatedAt) return na.updatedAt > nb.updatedAt;
            return na.id > nb.id;
        });
        for (int idx : indices) {
            noteRows_.push_back(idx);
            noteModel_.rows.push_back(formatNoteRow(notes[static_cast<std::size_t>(idx)]));
        }
    }
    suppressNoteSelection_ = true;
    noteList_->setModel(&noteModel_);
    int selectRow = -1;
    if (!noteRows_.empty()) {
        selectRow = 0;
        if (prevId >= 0 && store_ != nullptr) {
            for (int i = 0; i < static_cast<int>(noteRows_.size()); ++i) {
                if (store_->notes()[static_cast<std::size_t>(noteRows_[static_cast<std::size_t>(i)])].id ==
                    static_cast<std::uint32_t>(prevId)) {
                    selectRow = i;
                    break;
                }
            }
        }
        selectedNoteRow_ = selectRow;
        noteList_->setSelectedIndex(selectRow);
    } else {
        selectedNoteRow_ = -1;
    }
    suppressNoteSelection_ = false;
    noteList_->invalidate();
    loadSelectedNote();
}

void ItemsPage::refreshCalendarInfo()
{
    int todoCount = 0;
    int noteCount = 0;
    if (store_ != nullptr) {
        for (const auto& todo : store_->todos()) {
            if (todo.deletedAt == 0 && todo.dueDate == selectedDay_) {
                ++todoCount;
            }
        }
        for (const auto& note : store_->notes()) {
            if (note.deletedAt == 0 && note.reminderDate == selectedDay_ && !note.reminder.empty()) {
                ++noteCount;
            }
        }
    }
    std::wstring text = dateText(selectedDay_) + L"  " + weekdayLabel(selectedDay_) + L"\n";
    std::vector<std::wstring> agenda;
    if (store_ != nullptr) {
        for (const auto& todo : store_->todos()) {
            if (todo.deletedAt == 0 && todo.dueDate == selectedDay_) {
                std::wstring line = L"· " + todo.title;
                if (!todo.reminder.empty()) {
                    line += L"  " + todo.reminder;
                }
                line += L"  [待办]";
                agenda.push_back(line);
            }
        }
        for (const auto& note : store_->notes()) {
            if (note.deletedAt == 0 && note.reminderDate == selectedDay_ && !note.reminder.empty()) {
                agenda.push_back(L"· " + (note.title.empty() ? L"无标题便签" : note.title) + L"  " + note.reminder +
                                 L"  [便签]");
            }
        }
    }
    if (agenda.empty()) {
        text += L"当日暂无安排";
    } else {
        const std::size_t maxLines = 6;
        for (std::size_t i = 0; i < agenda.size() && i < maxLines; ++i) {
            if (i > 0) {
                text += L"\n";
            }
            text += agenda[i];
        }
        if (agenda.size() > maxLines) {
            text += L"\n... 共 " + std::to_wstring(agenda.size()) + L" 项";
        }
    }
    calInfoLabel_->setText(text);
    updateTodoViewVisibility();
    if (tab_ == 1) {
        clearDateButton_->setVisible(dateFilterActive_);
    }
    if (calendar_ != nullptr) {
        calendar_->invalidate();
    }
}

void ItemsPage::clearDateFilter()
{
    dateFilterActive_ = false;
    if (batchMode_) {
        batchSelected_.clear();
    }
    if (tab_ == 0) {
        refreshTodos();
    } else {
        refreshNotes();
    }
    refreshCalendarInfo();
}

void ItemsPage::updateBatchVisibility()
{
    updateTodoViewVisibility();
}

void ItemsPage::updateBatchHint()
{
    if (!batchMode_) {
        return;
    }
    const int count = static_cast<int>(batchSelected_.size());
    std::wstring text = count > 0
                            ? L"批量操作：已选 " + std::to_wstring(count) + L" 项，单击任务可切换勾选"
                            : L"批量操作：单击任务勾选，再点击下方操作";
    batchHint_->setText(text);
    batchSelectAllButton_->setEnabled(!filteredIds_.empty());
    batchDoneButton_->setEnabled(count > 0);
    batchImportantButton_->setEnabled(count > 0);
    batchDeleteButton_->setEnabled(count > 0);
    batchDeleteButton_->setText(filter_ == core::TodoFilter::Trash ? L"恢复所选" : L"移入回收站");
}

void ItemsPage::toggleBatchItem(std::uint32_t id)
{
    if (batchSelected_.count(id) != 0) {
        batchSelected_.erase(id);
    } else {
        batchSelected_.insert(id);
    }
    for (int i = 0; i < static_cast<int>(filteredIds_.size()); ++i) {
        if (filteredIds_[static_cast<std::size_t>(i)] != id) {
            continue;
        }
        if (store_ != nullptr) {
            if (const core::TodoItem* todo = store_->findTodo(id)) {
                std::wstring row = formatTodoRow(*todo);
                if (i < static_cast<int>(todoModel_.rows.size())) {
                    todoModel_.rows[static_cast<std::size_t>(i)] =
                        (batchSelected_.count(id) != 0 ? L"☑ " : L"☐ ") + row;
                }
            }
        }
        break;
    }
    // Clear the row highlight so clicking the same row again still fires selection change.
    suppressTodoSelection_ = true;
    todoList_->setSelectedIndex(-1);
    selectedTodoRow_ = -1;
    suppressTodoSelection_ = false;
    todoList_->invalidate();
    updateBatchHint();
}

void ItemsPage::setBatchMode(bool enabled)
{
    if (enabled && (tab_ != 0 || filteredIds_.empty())) {
        return;
    }
    batchMode_ = enabled;
    batchSelected_.clear();
    if (enabled) {
        todoDetailOpen_ = false;
    }
    batchModeButton_->setText(enabled ? L"退出批量" : L"选择");
    updateBatchVisibility();
    if (tab_ == 0) {
        refreshTodos();
    }
    if (enabled) {
        updateBatchHint();
    }
}

void ItemsPage::updateSubtaskControls()
{
    core::TodoItem* todo = selectedTodo();
    const bool has = todo != nullptr;
    const int row = subtaskList_ != nullptr ? subtaskList_->selectedIndex() : -1;
    const bool hasSelected = has && row >= 0 && row < static_cast<int>(todo->subtasks.size());
    todoSubtaskInput_->setEnabled(has);
    addSubtaskButton_->setEnabled(has);
    deleteSubtaskButton_->setEnabled(hasSelected);
    deleteSubtaskButton_->setVisible(hasSelected);
}

void ItemsPage::refreshSubtasks()
{
    subtaskModel_.rows.clear();
    if (core::TodoItem* todo = selectedTodo()) {
        for (const core::TodoSubtask& subtask : todo->subtasks) {
            subtaskModel_.rows.push_back((subtask.done ? L"☑  " : L"☐  ") + subtask.text);
        }
    }
    const int previous = subtaskList_->selectedIndex();
    subtaskList_->setModel(&subtaskModel_);
    if (!subtaskModel_.rows.empty()) {
        const int clamped = std::clamp(previous < 0 ? 0 : previous, 0,
                                       static_cast<int>(subtaskModel_.rows.size()) - 1);
        subtaskList_->setSelectedIndex(clamped);
    } else {
        subtaskList_->setSelectedIndex(-1);
    }
    subtaskList_->invalidate();
    updateSubtaskControls();
}

void ItemsPage::addSubtaskFromInput()
{
    const int id = selectedTodoId();
    if (store_ == nullptr || id < 0) {
        return;
    }
    const std::wstring text = trimText(todoSubtaskInput_->text());
    if (text.empty()) {
        return;
    }
    if (!store_->addTodoSubtask(static_cast<std::uint32_t>(id), text)) {
        todoHint_->setText(L"子任务为空或已达上限");
        return;
    }
    todoSubtaskInput_->setText(L"");
    persistTodos();
    refreshTodos();
}

void ItemsPage::beginQuickNote()
{
    showTab(1);
    if (store_ == nullptr) {
        return;
    }
    noteTrashView_ = false;
    noteTrashButton_->setText(L"回收站");
    addNoteAndSelect();
}

void ItemsPage::convertSelectedNoteToTodo()
{
    core::NoteItem* note = selectedNote();
    if (store_ == nullptr || note == nullptr || note->deletedAt != 0) {
        return;
    }
    std::wstring title = trimText(note->title);
    if (title.empty()) {
        const std::size_t lineEnd = note->body.find(L'\n');
        title = trimText(note->body.substr(0, lineEnd));
        if (title.empty()) {
            title = L"未命名待办";
        }
        if (title.size() > 60) {
            title.resize(60);
        }
    }
    core::TodoItem& todo = store_->addTodo(title);
    todo.detail = note->body;
    todo.listName = L"收集箱";
    if (note->reminderDate > 0 && !note->reminder.empty()) {
        todo.dueDate = note->reminderDate;
        todo.reminder = note->reminder;
    }
    persistTodos();
    refreshCalendarInfo();
    noteHint_->setText(L"已转为待办");
}

void ItemsPage::duplicateSelectedNote()
{
    core::NoteItem* source = selectedNote();
    if (store_ == nullptr || source == nullptr || source->deletedAt != 0) {
        return;
    }
    const core::NoteItem copy = *source;
    core::NoteItem& created = store_->addNote();
    created.title = (copy.title.empty() ? L"未命名便签" : copy.title) + L" 副本";
    created.body = copy.body;
    created.color = copy.color;
    created.bodyFormat = copy.bodyFormat;
    created.images = copy.images;
    created.pinned = false;
    created.reminderDate = 0;
    created.reminder.clear();
    created.remindedFor.clear();
    created.deletedAt = 0;
    created.sticky = false;
    created.stickySleep = false;
    const std::int64_t now = static_cast<std::int64_t>(std::time(nullptr));
    created.createdAt = now;
    created.updatedAt = now;
    const std::uint32_t newId = created.id;
    persistNotes();
    refreshNotes();
    openNoteById(newId);
    noteHint_->setText(L"已复制便签");
}

void ItemsPage::toggleSelectedNoteTrash()
{
    const int id = selectedNoteId();
    if (store_ == nullptr || id < 0) {
        return;
    }
    if (noteTrashView_) {
        store_->restoreNote(static_cast<std::uint32_t>(id));
        if (lastDeletedNoteId_ == static_cast<std::uint32_t>(id)) {
            lastDeletedNoteId_ = 0;
        }
    } else if (store_->removeNote(static_cast<std::uint32_t>(id))) {
        lastDeletedNoteId_ = static_cast<std::uint32_t>(id);
        noteHint_->setText(L"已移入回收站");
    }
    if (onStickyRequested_) {
        onStickyRequested_(static_cast<std::uint32_t>(id));
    }
    persistNotes();
    refreshNotes();
    updateNoteButtons();
}

void ItemsPage::convertSelectedTodoToNote()
{
    core::TodoItem* todo = selectedTodo();
    if (store_ == nullptr || todo == nullptr || todo->deletedAt != 0) {
        return;
    }
    core::NoteItem& note = store_->addNote();
    note.title = todo->title.empty() ? L"未命名便签" : todo->title;
    std::wstring body = todo->detail;
    for (const core::TodoSubtask& subtask : todo->subtasks) {
        if (!body.empty()) {
            body.push_back(L'\n');
        }
        body += subtask.done ? L"☑ " : L"☐ ";
        body += subtask.text;
    }
    note.body = body;
    note.color = 0;
    note.pinned = false;
    if (todo->dueDate > 0 && !todo->reminder.empty()) {
        note.reminderDate = todo->dueDate;
        note.reminder = todo->reminder;
    } else {
        note.reminderDate = 0;
        note.reminder.clear();
    }
    const std::int64_t now = static_cast<std::int64_t>(std::time(nullptr));
    note.createdAt = now;
    note.updatedAt = now;
    persistNotes();
    refreshCalendarInfo();
    todoHint_->setText(L"已转为便签");
}

int ItemsPage::selectedTodoId() const
{
    if (selectedTodoRow_ < 0 || selectedTodoRow_ >= static_cast<int>(filteredIds_.size())) {
        return -1;
    }
    return static_cast<int>(filteredIds_[static_cast<std::size_t>(selectedTodoRow_)]);
}

int ItemsPage::selectedNoteId() const
{
    if (store_ == nullptr || selectedNoteRow_ < 0 || selectedNoteRow_ >= static_cast<int>(noteRows_.size())) {
        return -1;
    }
    const int idx = noteRows_[static_cast<std::size_t>(selectedNoteRow_)];
    if (idx < 0 || idx >= static_cast<int>(store_->notes().size())) {
        return -1;
    }
    return static_cast<int>(store_->notes()[static_cast<std::size_t>(idx)].id);
}

core::TodoItem* ItemsPage::selectedTodo()
{
    const int id = selectedTodoId();
    return (store_ != nullptr && id >= 0) ? store_->findTodo(static_cast<std::uint32_t>(id)) : nullptr;
}

core::NoteItem* ItemsPage::selectedNote()
{
    const int id = selectedNoteId();
    return (store_ != nullptr && id >= 0) ? store_->findNote(static_cast<std::uint32_t>(id)) : nullptr;
}

void ItemsPage::loadSelectedTodo()
{
    loadingTodo_ = true;
    core::TodoItem* todo = selectedTodo();
    if (todo == nullptr) {
        todoTitleInput_->setText(L"");
        todoDetailInput_->setText(L"");
        todoListInput_->setText(L"");
        todoTagsInput_->setText(L"");
        todoTimeInput_->setText(L"");
        todoRepeatSelect_->setSelectedIndex(0);
    } else {
        todoTitleInput_->setText(todo->title);
        todoDetailInput_->setText(todo->detail);
        todoListInput_->setText(todo->listName);
        todoTagsInput_->setText(todo->tags);
        todoTimeInput_->setText(todo->reminder);
        int repeatIndex = 0;
        for (int i = 0; i < static_cast<int>(sizeof(kRepeatChoices) / sizeof(kRepeatChoices[0])); ++i) {
            if (kRepeatChoices[i].repeat == todo->repeat &&
                (todo->repeat != core::TodoRepeat::CustomDays ||
                 kRepeatChoices[i].interval == std::max(1, todo->repeatInterval))) {
                repeatIndex = i;
                break;
            }
        }
        todoRepeatSelect_->setSelectedIndex(repeatIndex);
        todoListInput_->setText(todo->listName);
    }
    loadingTodo_ = false;
    updateTodoButtons();
    refreshSubtasks();
}

void ItemsPage::deleteSelectedTodoFromDetail()
{
    const int id = selectedTodoId();
    if (store_ == nullptr || id < 0) {
        return;
    }
    core::TodoItem* todo = selectedTodo();
    if (todo != nullptr && todo->deletedAt != 0) {
        store_->restoreTodo(static_cast<std::uint32_t>(id));
        if (lastDeletedTodoId_ == static_cast<std::uint32_t>(id)) {
            lastDeletedTodoId_ = 0;
        }
    } else {
        if (store_->removeTodo(static_cast<std::uint32_t>(id))) {
            lastDeletedTodoId_ = static_cast<std::uint32_t>(id);
            todoHint_->setText(L"已移入回收站");
        }
    }
    persistTodos();
    refreshFilters();
    refreshTodos();
    refreshCalendarInfo();
    todoDetailOpen_ = false;
    updateTodoViewVisibility();
}

void ItemsPage::updateTodoButtons()
{
    core::TodoItem* todo = selectedTodo();
    updateSubtaskControls();
    const bool has = todo != nullptr;
    todoTitleInput_->setEnabled(has);
    todoDetailInput_->setEnabled(has);
    todoListInput_->setEnabled(has);
    todoTagsInput_->setEnabled(has);
    todoListRow_->setEnabled(has);
    todoTagsRow_->setEnabled(has);
    todoTimeInput_->setEnabled(has);
    todoRepeatSelect_->setEnabled(has);
    todoToggleButton_->setEnabled(has);
    todoImportantButton_->setEnabled(has);
    todoDeleteButton_->setEnabled(has);
    todoPinDateButton_->setEnabled(has);
    todoReminderButton_->setEnabled(has);
    todoToNoteButton_->setEnabled(has && todo != nullptr && todo->deletedAt == 0);
    todoUndoButton_->setVisible(tab_ == 0 && !batchMode_ && !todoDetailOpen_ && lastDeletedTodoId_ != 0);
    todoUndoButton_->setEnabled(lastDeletedTodoId_ != 0);
    if (!has) {
        todoToggleButton_->setText(L"完成");
        todoDateRow_->setValue(L"无", true);
        todoRemindRow_->setValue(L"无", true);
        todoRepeatRow_->setValue(L"不重复", true);
        todoListRow_->setValue(L"收集箱", true);
        todoTagsRow_->setValue(L"无", true);
        todoMoreMenu_->setItems(std::vector<ui::CommandItem>{ { L"转为便签", L"convert" }, { L"移入回收站", L"delete" } });
        todoImportantButton_->clearSurfaceColors();
        todoDeleteButton_->setText(L"移入回收站");
        todoPinDateButton_->setText(L"日期：无");
        todoReminderButton_->setText(L"提醒：无");
        todoHint_->setText(lastDeletedTodoId_ != 0 ? L"已移入回收站" : L"勾选框完成任务 · 点击行打开详情");
        return;
    }
    todoToggleButton_->setText(todo->done ? L"已完成" : L"完成");
    todoDateRow_->setValue(todo->dueDate != 0 ? shortDateText(todo->dueDate) : L"无", todo->dueDate == 0);
    const std::wstring lead = remindLeadText(todo->remindBefore);
    if (todo->reminder.empty()) {
        todoRemindRow_->setValue(L"无", true);
    } else {
        std::wstring value = todo->dueDate != 0 ? shortDateText(todo->dueDate) + L" " + todo->reminder : todo->reminder;
        if (!lead.empty()) {
            value += L" · " + lead;
        }
        if (todo->remindEvery > 0) {
            value += todo->remindEvery % 60 == 0
                         ? L" · 每" + std::to_wstring(todo->remindEvery / 60) + L"小时"
                         : L" · 每" + std::to_wstring(todo->remindEvery) + L"分钟";
        }
        todoRemindRow_->setValue(value, false);
    }
    if (todoReminderMenu_ != nullptr) {
        struct LeadChoice {
            int minutes;
            const wchar_t* label;
        };
        static const LeadChoice kLeadChoices[] = {
            { 0, L"准点提醒" }, { 5, L"提前5分钟" }, { 15, L"提前15分钟" },
            { 30, L"提前30分钟" }, { 60, L"提前1小时" }, { 1440, L"提前1天" },
        };
        std::vector<ui::CommandItem> remindItems{ ui::CommandItem{ L"设置提醒时间…", L"time" } };
        for (const LeadChoice& choice : kLeadChoices) {
            std::wstring label = todo->remindBefore == choice.minutes ? std::wstring(L"✓ ") + choice.label
                                                                     : std::wstring(choice.label);
            remindItems.push_back(ui::CommandItem{ label, L"lead:" + std::to_wstring(choice.minutes) });
        }
        struct EveryChoice {
            int minutes;
            const wchar_t* label;
        };
        static const EveryChoice kEveryChoices[] = {
            { 0, L"不重复提醒" }, { 10, L"每10分钟提醒" }, { 30, L"每30分钟提醒" }, { 60, L"每1小时提醒" },
        };
        for (const EveryChoice& choice : kEveryChoices) {
            std::wstring label = todo->remindEvery == choice.minutes ? std::wstring(L"✓ ") + choice.label
                                                                     : std::wstring(choice.label);
            remindItems.push_back(ui::CommandItem{ label, L"every:" + std::to_wstring(choice.minutes) });
        }
        todoReminderMenu_->setItems(remindItems);
    }
    todoRepeatRow_->setValue(repeatDisplayText(*todo), todo->repeat == core::TodoRepeat::None);
    if (todoRepeatMenu_ != nullptr) {
        std::vector<ui::CommandItem> repeatItems;
        const int repeatCount = static_cast<int>(sizeof(kRepeatChoices) / sizeof(kRepeatChoices[0]));
        for (int i = 0; i < repeatCount; ++i) {
            repeatItems.push_back(ui::CommandItem{
                core::repeatLabel(kRepeatChoices[i].repeat, kRepeatChoices[i].interval), std::to_wstring(i) });
        }
        repeatItems.push_back(ui::CommandItem{ L"自定义天数…", L"custom_days" });
        repeatItems.push_back(ui::CommandItem{ L"自定义星期…", L"weekdays" });
        if (todo->repeat != core::TodoRepeat::None) {
            repeatItems.push_back(ui::CommandItem{ L"设置结束日期…", L"end" });
            if (todo->repeatEndDate > 0) {
                repeatItems.push_back(ui::CommandItem{ L"清除结束日期", L"clear_end" });
            }
        }
        todoRepeatMenu_->setItems(repeatItems);
    }
    const std::wstring listName = trimText(todo->listName);
    todoListRow_->setValue(listName.empty() ? L"收集箱" : listName, listName.empty());
    const std::wstring tagsText = joinTags(splitTags(todo->tags));
    todoTagsRow_->setValue(tagsText.empty() ? L"无" : tagsText, tagsText.empty());
    if (todo->important) {
        todoImportantButton_->setSurfaceColors(Color::rgba(255, 170, 80, 62), Color::rgba(255, 170, 80, 92),
                                               Color::rgba(255, 170, 80, 112), Color::rgb(255, 204, 130));
    } else {
        todoImportantButton_->clearSurfaceColors();
    }
    if (todo->deletedAt != 0) {
        todoMoreMenu_->setItems(std::vector<ui::CommandItem>{ { L"恢复", L"delete" } });
    } else {
        todoMoreMenu_->setItems(std::vector<ui::CommandItem>{
            { todo->pinned ? L"取消置顶" : L"置顶任务", L"pin" }, { L"转为便签", L"convert" },
            { L"移入回收站", L"delete" } });
    }
    todoDeleteButton_->setText(todo->deletedAt != 0 ? L"恢复" : L"移入回收站");
    todoPinDateButton_->setText(todo->dueDate != 0 ? (L"日期：" + shortDateText(todo->dueDate)) : L"日期：无");
    if (todo->reminder.empty()) {
        todoReminderButton_->setText(L"提醒：无");
    } else if (todo->dueDate != 0) {
        todoReminderButton_->setText(L"提醒：" + shortDateText(todo->dueDate) + L" " + todo->reminder);
    } else {
        todoReminderButton_->setText(L"提醒：" + todo->reminder);
    }
    std::wstring hint = L"勾选框完成任务 · 点击行打开详情";
    if (todo->dueDate != 0) {
        hint = L"截止 " + shortDateText(todo->dueDate);
    }
    if (lastDeletedTodoId_ != 0) {
        hint = L"已移入回收站";
    }
    todoHint_->setText(hint);
    todoUndoButton_->setVisible(tab_ == 0 && !batchMode_ && !todoDetailOpen_ && lastDeletedTodoId_ != 0);
}

void ItemsPage::applyTodoEdit(bool refreshList)
{
    if (loadingTodo_ || store_ == nullptr) {
        return;
    }
    core::TodoItem* todo = selectedTodo();
    if (todo == nullptr) {
        return;
    }
    const std::wstring title = trimText(todoTitleInput_->text());
    todo->title = title.empty() ? L"未命名待办" : title;
    todo->detail = todoDetailInput_->text();
    todo->tags = trimText(todoTagsInput_->text());
    const std::wstring previousList = todo->listName;
    todo->listName = trimText(todoListInput_->text());
    if (todo->listName.empty()) {
        todo->listName = L"收集箱";
    }
    if (todo->listName != previousList) {
        refreshFilters();
    }
    persistTodos();
    if (refreshList && selectedTodoRow_ >= 0 && selectedTodoRow_ < static_cast<int>(todoModel_.rows.size())) {
        todoModel_.rows[static_cast<std::size_t>(selectedTodoRow_)] = formatTodoRow(*todo);
        todoList_->invalidate();
    }
    updateTodoButtons();
}

void ItemsPage::addTodoFromInput()
{
    if (store_ == nullptr) {
        return;
    }
    const std::wstring raw = trimText(todoInput_->text());
    if (raw.empty()) {
        return;
    }
    const int today = core::todayDate();
    const std::wstring title = raw;
    // 不再解析 #清单 / @标签 / !重要 等自定义语法：标题就是用户输入的内容。
    std::wstring listName = quickAddList_;
    if (listName.empty()) {
        listName = listFilterActive_ ? listFilter_ : L"收集箱";
    }
    int dueDate = quickAddDate_;
    if (dueDate == 0) {
        if (filter_ == core::TodoFilter::Today && !listFilterActive_) {
            dueDate = today;
        } else if (dateFilterActive_) {
            dueDate = selectedDay_;
        }
    }
    std::wstring reminder = quickAddReminder_;
    if (!reminder.empty() && dueDate == 0) {
        dueDate = (dateFilterActive_ && selectedDay_ > 0) ? selectedDay_ : today;
    }

    core::TodoItem& added = store_->addTodo(title, dueDate, false);
    added.reminder = reminder;
    added.listName = listName;
    todoInput_->setText(L"");
    quickAddDate_ = 0;
    quickAddReminder_.clear();
    if (!listFilterActive_ && filter_ != core::TodoFilter::Today && !dateFilterActive_) {
        filter_ = core::TodoFilter::All;
    }
    persistTodos();
    refreshFilters();
    refreshTodos();
    refreshCalendarInfo();
    updateQuickAddControls();
    updateTodoViewVisibility();
}

void ItemsPage::loadSelectedNote()
{
    loadingNote_ = true;
    core::NoteItem* note = selectedNote();
    if (note == nullptr) {
        noteTitle_->setText(L"");
        noteBody_->setText(L"");
        noteBody_->setFormats({});
        noteTimeInput_->setText(L"");
        noteHint_->setText(L"修改自动保存");
    } else {
        noteTitle_->setText(note->title);
        noteBody_->setText(note->body);
        noteBody_->setFormats(uiFormatsFromCore(note->bodyFormat));
        noteTimeInput_->setText(note->reminder);
        std::wstring hint = L"修改自动保存";
        if (note->reminderDate != 0 && !note->reminder.empty()) {
            hint = L"提醒 " + shortDateText(note->reminderDate) + L" " + note->reminder + L" · 修改自动保存";
        }
        noteHint_->setText(hint);
    }
    loadingNote_ = false;
    refreshNoteImages();
    updateNoteButtons();
}

void ItemsPage::updateNoteButtons()
{
    core::NoteItem* note = selectedNote();
    const bool has = note != nullptr;
    noteTitle_->setEnabled(has);
    noteEditor_->setEditingEnabled(has);
    const bool canRemoveImage = has && noteImages_ != nullptr && noteImages_->selectedIndex() >= 0 &&
                                noteImages_->selectedIndex() < static_cast<int>(note->images.size());
    noteRemoveImageButton_->setEnabled(canRemoveImage);
    noteImages_->setEnabled(has);
    noteColorButton_->setEnabled(has);
    notePinButton_->setEnabled(has);
    noteRemindButton_->setEnabled(has);
    noteClearReminderButton_->setEnabled(has);
    deleteNoteButton_->setEnabled(has);
    noteMoreMenu_->setEnabled(has);
    if (noteMoreMenu_ != nullptr) {
        if (noteTrashView_) {
            noteMoreMenu_->setItems(std::vector<ui::CommandItem>{ { L"恢复便签", L"delete" } });
        } else {
            noteMoreMenu_->setItems(std::vector<ui::CommandItem>{ { L"复制便签", L"duplicate" },
                                                                  { L"转为待办", L"convert" },
                                                                  { L"移入回收站", L"delete" } });
        }
    }
    noteToTodoButton_->setEnabled(has && !noteTrashView_ && note != nullptr &&
                                 (note->deletedAt == 0));
    noteStickyButton_->setEnabled(has && !noteTrashView_ && note != nullptr && note->deletedAt == 0);
    noteUndoButton_->setVisible(tab_ == 1 && lastDeletedNoteId_ != 0);
    noteUndoButton_->setEnabled(lastDeletedNoteId_ != 0);
    noteTimeInput_->setEnabled(has);
    noteRemoveImageButton_->setVisible(tab_ == 1 && canRemoveImage);
    noteImages_->setVisible(tab_ == 1 && has && !note->images.empty());
    noteClearReminderButton_->setVisible(tab_ == 1 && has && note != nullptr && !note->reminder.empty());
    const bool prevLoading = loadingNote_;
    loadingNote_ = true;
    if (noteColorSelect_ != nullptr) {
        noteColorSelect_->setSelectedIndex(has ? std::clamp(note->color, 0, 5) : 0);
    }
    loadingNote_ = prevLoading;
    if (noteColorDots_ != nullptr) {
        noteColorDots_->setSelected(has ? std::clamp(note->color, 0, 5) : 0);
    }
    if (noteEditor_ != nullptr) {
        // 色卡表达的是便签本身/贴桌面卡片颜色，富文本编辑框保持统一深蓝输入区。
        noteEditor_->clearSurfaceTint();
    }
    if (noteList_ != nullptr) {
        noteList_->invalidate();
    }
    notePinButton_->clearSurfaceColors();
    noteStickyButton_->clearSurfaceColors();
    refreshNoteFormatButtons();
    deleteNoteButton_->setIcon(noteTrashView_ ? kSvgRestore : kSvgTrash);
    deleteNoteButton_->setTooltip(noteTrashView_ ? L"恢复便签" : L"移入回收站");
    noteMoreMenu_->setTooltip(noteTrashView_ ? L"更多操作" : L"更多操作");
    if (!has) {
        notePinButton_->setTooltip(L"置顶便签");
        noteStickyButton_->setTooltip(L"贴桌面");
        noteRemindButton_->setText(L"添加提醒");
        noteRemindButton_->setTooltip(L"添加提醒");
        return;
    }
    notePinButton_->setTooltip(note->pinned ? L"取消置顶" : L"置顶便签");
    noteStickyButton_->setTooltip(note->sticky ? (note->stickySleep ? L"唤醒便签" : L"取消贴桌面") : L"贴桌面");
    if (note->pinned) {
        notePinButton_->setSurfaceColors(Color::rgba(80, 140, 255, 58), Color::rgba(80, 140, 255, 88),
                                         Color::rgba(80, 140, 255, 110), Color::rgb(162, 204, 255));
    }
    if (note->sticky) {
        const Color bg = note->stickySleep ? Color::rgba(150, 170, 200, 42) : Color::rgba(60, 190, 150, 54);
        const Color fg = note->stickySleep ? Color::rgb(184, 200, 220) : Color::rgb(136, 228, 192);
        noteStickyButton_->setSurfaceColors(bg, bg.withAlpha(static_cast<std::uint8_t>(bg.a + 22)),
                                            bg.withAlpha(static_cast<std::uint8_t>(bg.a + 38)), fg);
    }
    if (!note->reminder.empty()) {
        noteRemindButton_->setText(shortDateText(note->reminderDate) + L" " + note->reminder);
        noteRemindButton_->setTooltip(L"修改提醒");
    } else {
        noteRemindButton_->setText(L"添加提醒");
        noteRemindButton_->setTooltip(L"添加提醒");
    }
}

void ItemsPage::applyNoteEdit(bool refreshList)
{
    if (loadingNote_ || store_ == nullptr) {
        return;
    }
    core::NoteItem* note = selectedNote();
    if (note == nullptr) {
        return;
    }
    const std::wstring title = trimText(noteTitle_->text());
    note->title = title.empty() ? L"未命名便签" : title;
    note->body = noteBody_->text();
    note->bodyFormat = uiFormatsToCore(noteBody_->formats());
    note->updatedAt = static_cast<std::int64_t>(std::time(nullptr));
    persistNotes();
    if (refreshList && selectedNoteRow_ >= 0 && selectedNoteRow_ < static_cast<int>(noteModel_.rows.size())) {
        noteModel_.rows[static_cast<std::size_t>(selectedNoteRow_)] = formatNoteRow(*note);
        noteList_->invalidate();
    }
    noteHint_->setText(L"已自动保存");
    refreshNoteFormatButtons();
}

void ItemsPage::toggleNoteFormat(unsigned flag)
{
    core::NoteItem* note = selectedNote();
    if (note == nullptr || store_ == nullptr) {
        return;
    }
    if (!noteBody_->toggleSelectionFormat(flag)) {
        noteHint_->setText(L"请先在正文中选中文字，再设置格式");
    } else {
        refreshNoteFormatButtons();
    }
}

void ItemsPage::refreshNoteFormatButtons()
{
    if (noteEditor_ != nullptr) {
        noteEditor_->refreshFormatState();
    }
}

void ItemsPage::pickNoteImages()
{
    core::NoteItem* note = selectedNote();
    if (note == nullptr || store_ == nullptr) {
        return;
    }
#ifdef _WIN32
    wchar_t fileBuffer[4096]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = L"图片 (*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp\0所有文件\0*.*\0";
    ofn.lpstrFile = fileBuffer;
    ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuffer));
    ofn.lpstrTitle = L"选择要插入便签的图片";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    if (!GetOpenFileNameW(&ofn)) {
        return;
    }
    const std::wstring relative = store_->importNoteImage(note->id, fileBuffer);
    if (relative.empty()) {
        noteHint_->setText(L"图片导入失败，请选择有效的 PNG/JPG/BMP/GIF/WebP 图片");
        return;
    }
    note->images.push_back(relative);
    note->updatedAt = static_cast<std::int64_t>(std::time(nullptr));
    persistNotes();
    refreshNoteImages();
    noteImages_->setSelectedIndex(static_cast<int>(note->images.size()) - 1);
    updateNoteButtons();
    if (selectedNoteRow_ >= 0 && selectedNoteRow_ < static_cast<int>(noteModel_.rows.size())) {
        noteModel_.rows[static_cast<std::size_t>(selectedNoteRow_)] = formatNoteRow(*note);
        noteList_->invalidate();
    }
    noteHint_->setText(L"已添加图片");
#else
    (void)note;
#endif
}

void ItemsPage::removeSelectedNoteImage()
{
    core::NoteItem* note = selectedNote();
    if (note == nullptr || store_ == nullptr || noteImages_ == nullptr) {
        return;
    }
    const int index = noteImages_->selectedIndex();
    if (index < 0 || index >= static_cast<int>(note->images.size())) {
        return;
    }
    const std::wstring relative = note->images[static_cast<std::size_t>(index)];
    note->images.erase(note->images.begin() + index);
    store_->deleteAssetFile(relative);
    note->updatedAt = static_cast<std::int64_t>(std::time(nullptr));
    persistNotes();
    refreshNoteImages();
    updateNoteButtons();
    if (selectedNoteRow_ >= 0 && selectedNoteRow_ < static_cast<int>(noteModel_.rows.size())) {
        noteModel_.rows[static_cast<std::size_t>(selectedNoteRow_)] = formatNoteRow(*note);
        noteList_->invalidate();
    }
    noteHint_->setText(L"已移除图片");
}

void ItemsPage::refreshNoteImages()
{
    if (noteImages_ == nullptr) {
        return;
    }
    noteImages_->clearSelection();
    core::NoteItem* note = selectedNote();
    if (note == nullptr || store_ == nullptr) {
        noteImages_->setImages({});
        return;
    }
    std::vector<std::wstring> paths;
    paths.reserve(note->images.size());
    for (const std::wstring& relative : note->images) {
        paths.push_back(store_->resolveAssetPath(relative));
    }
    noteImages_->setImages(std::move(paths));
}

void ItemsPage::addNoteAndSelect()
{
    if (store_ == nullptr) {
        return;
    }
    noteFilter_ = 0;
    loadingNote_ = true;
    noteFilterSelect_->setSelectedIndex(0);
    loadingNote_ = false;
    noteTrashView_ = false;
    dateFilterActive_ = false;
    core::NoteItem& added = store_->addNote();
    const std::uint32_t id = added.id;
    persistNotes();
    selectedNoteRow_ = -1;
    refreshNotes();
    for (int i = 0; i < static_cast<int>(noteRows_.size()); ++i) {
        const int idx = noteRows_[static_cast<std::size_t>(i)];
        if (idx >= 0 && idx < static_cast<int>(store_->notes().size()) &&
            store_->notes()[static_cast<std::size_t>(idx)].id == id) {
            suppressNoteSelection_ = true;
            selectedNoteRow_ = i;
            noteList_->setSelectedIndex(i);
            suppressNoteSelection_ = false;
            loadSelectedNote();
            break;
        }
    }
    refreshCalendarInfo();
}

void ItemsPage::updateQuickAddControls()
{
    if (quickDateChip_ == nullptr || quickRemindChip_ == nullptr || quickListSelect_ == nullptr) {
        return;
    }
    loadingQuick_ = true;
    const int today = core::todayDate();
    const int tomorrow = core::addDays(today, 1);
    if (quickAddDate_ == 0) {
        quickDateChip_->setValue(L"无", false);
    } else if (quickAddDate_ == today) {
        quickDateChip_->setValue(L"今天", true);
    } else if (quickAddDate_ == tomorrow) {
        quickDateChip_->setValue(L"明天", true);
    } else {
        quickDateChip_->setValue(shortDateText(quickAddDate_), true);
    }
    quickRemindChip_->setValue(quickAddReminder_.empty() ? L"无" : quickAddReminder_, !quickAddReminder_.empty());

    quickListSelect_->setOptions(customLists_.empty() ? std::vector<std::wstring>{ L"收集箱" } : customLists_);
    if (std::find(customLists_.begin(), customLists_.end(), quickAddList_) == customLists_.end()) {
        quickAddList_ = listFilterActive_ ? listFilter_ : L"收集箱";
    }
    int listIndex = 0;
    for (int i = 0; i < static_cast<int>(customLists_.size()); ++i) {
        if (customLists_[static_cast<std::size_t>(i)] == quickAddList_) {
            listIndex = i;
            break;
        }
    }
    quickListSelect_->setSelectedIndex(listIndex);
    loadingQuick_ = false;
}

void ItemsPage::updateTodoViewVisibility()
{
    const bool todo = tab_ == 0;
    const bool listMode = todo && !batchMode_ && !todoDetailOpen_;
    const bool detailMode = todo && !batchMode_ && todoDetailOpen_;
    const bool batchVisible = todo && batchMode_ && !todoDetailOpen_;
    filterList_->setVisible(todo);
    batchModeButton_->setVisible(todo && !todoDetailOpen_);
    batchModeButton_->setText(batchMode_ ? L"退出批量" : L"选择");
    clearDateButton_->setVisible(todo && dateFilterActive_ && listMode);
    for (Widget* w : { static_cast<Widget*>(todoHeaderLabel_), static_cast<Widget*>(todoInput_),
                       static_cast<Widget*>(addTodoButton_), static_cast<Widget*>(quickListSelect_) }) {
        w->setVisible(listMode);
    }
    quickDateChip_->setVisible(listMode);
    quickRemindChip_->setVisible(listMode);
    quickDateSelect_->setVisible(false);
    quickRemindSelect_->setVisible(false);
    todoList_->setVisible(todo && !todoDetailOpen_);
    todoHint_->setVisible(listMode);
    todoUndoButton_->setVisible(listMode && lastDeletedTodoId_ != 0);
    for (Widget* w : { static_cast<Widget*>(todoDetailBackButton_), static_cast<Widget*>(todoToggleButton_),
                       static_cast<Widget*>(todoTitleInput_), static_cast<Widget*>(todoDetailInput_),
                       static_cast<Widget*>(todoImportantButton_), static_cast<Widget*>(todoDateRow_),
                       static_cast<Widget*>(todoRemindRow_), static_cast<Widget*>(todoRepeatRow_),
                       static_cast<Widget*>(todoListRow_), static_cast<Widget*>(todoTagsRow_),
                       static_cast<Widget*>(todoSubtaskInput_),
                       static_cast<Widget*>(addSubtaskButton_),
                       static_cast<Widget*>(subtaskHeaderLabel_), static_cast<Widget*>(subtaskList_),
                       static_cast<Widget*>(todoToNoteButton_), static_cast<Widget*>(todoDeleteButton_),
                       static_cast<Widget*>(todoMoreMenu_) }) {
        w->setVisible(detailMode);
    }
    todoListInput_->setVisible(false);
    todoTagsInput_->setVisible(false);
    todoTimeInput_->setVisible(false);
    noteTimeInput_->setVisible(false);
    if (!detailMode && propertyPicker_ != nullptr) {
        propertyPicker_->close();
    }
    for (Widget* w : { static_cast<Widget*>(batchHint_), static_cast<Widget*>(batchSelectAllButton_),
                       static_cast<Widget*>(batchDoneButton_), static_cast<Widget*>(batchImportantButton_),
                       static_cast<Widget*>(batchDeleteButton_) }) {
        w->setVisible(batchVisible);
    }
}

void ItemsPage::showTab(int index)
{
    tab_ = index < 0 || index > 1 ? 0 : index;
    tabPanel_->setSelectedIndex(tab_);
    if (picker_ != nullptr) {
        picker_->close();
    }
    if (todoMoreMenu_ != nullptr) {
        todoMoreMenu_->close();
    }
    if (propertyPicker_ != nullptr) {
        propertyPicker_->close();
    }
    if (noteMoreMenu_ != nullptr) {
        noteMoreMenu_->close();
    }
    const bool todo = tab_ == 0;
    searchInput_->setBounds(Rect{ 16.0f, 53.0f, todo ? 168.0f : 108.0f, 32.0f });
    addNoteButton_->setBounds(Rect{ 130.0f, 54.0f, 54.0f, 30.0f });
    if (!todo && batchMode_) {
        batchMode_ = false;
        batchSelected_.clear();
        batchModeButton_->setText(L"选择");
    }
    searchInput_->setVisible(true);
    filterList_->setVisible(todo);
    noteFilterSelect_->setVisible(!todo);
    noteList_->setVisible(!todo);
    addNoteButton_->setVisible(!todo);
    noteTitle_->setVisible(!todo);
    noteEditor_->setVisible(!todo);
    noteImages_->setVisible(false);
    noteColorSelect_->setVisible(false);
    noteColorDots_->setVisible(!todo);
    notePinButton_->setVisible(!todo);
    noteRemindButton_->setVisible(!todo);
    clearDateButton_->setVisible(dateFilterActive_ && !todo);
    deleteNoteButton_->setVisible(!todo);
    noteMoreMenu_->setVisible(!todo);
    noteToTodoButton_->setVisible(!todo);
    noteStickyButton_->setVisible(!todo);
    noteTimeInput_->setVisible(false);
    quickDateChip_->setVisible(false);
    quickRemindChip_->setVisible(false);
    quickDateSelect_->setVisible(false);
    quickRemindSelect_->setVisible(false);
    noteHint_->setVisible(!todo);
    noteClearReminderButton_->setVisible(false);
    noteRemoveImageButton_->setVisible(false);
    noteTrashButton_->setVisible(false);
    noteColorButton_->setVisible(false);

    if (todo) {
        if (todoRepeatSelect_ != nullptr) {
            todoRepeatSelect_->close();
        }
        updateTodoViewVisibility();
        refreshFilters();
        refreshTodos();
    } else {
        for (Widget* w : { static_cast<Widget*>(todoHeaderLabel_), static_cast<Widget*>(todoInput_),
                           static_cast<Widget*>(addTodoButton_), static_cast<Widget*>(quickListSelect_),
                           static_cast<Widget*>(quickDateChip_), static_cast<Widget*>(quickRemindChip_),
                           static_cast<Widget*>(quickDateSelect_), static_cast<Widget*>(quickRemindSelect_),
                           static_cast<Widget*>(todoList_), static_cast<Widget*>(batchModeButton_),
                           static_cast<Widget*>(todoDetailBackButton_), static_cast<Widget*>(todoToggleButton_),
                           static_cast<Widget*>(todoTitleInput_), static_cast<Widget*>(todoDetailInput_),
                           static_cast<Widget*>(todoImportantButton_), static_cast<Widget*>(todoPinDateButton_),
                           static_cast<Widget*>(todoReminderButton_), static_cast<Widget*>(todoTimeInput_),
                           static_cast<Widget*>(todoRepeatSelect_), static_cast<Widget*>(todoDateRow_),
                           static_cast<Widget*>(todoRemindRow_), static_cast<Widget*>(todoRepeatRow_),
                           static_cast<Widget*>(todoListRow_), static_cast<Widget*>(todoTagsRow_),
                           static_cast<Widget*>(todoSubtaskInput_),
                           static_cast<Widget*>(addSubtaskButton_), static_cast<Widget*>(deleteSubtaskButton_),
                           static_cast<Widget*>(subtaskHeaderLabel_), static_cast<Widget*>(subtaskList_),
                           static_cast<Widget*>(todoToNoteButton_), static_cast<Widget*>(todoDeleteButton_),
                           static_cast<Widget*>(todoMoreMenu_),
                           static_cast<Widget*>(todoHint_), static_cast<Widget*>(todoUndoButton_),
                           static_cast<Widget*>(batchHint_), static_cast<Widget*>(batchSelectAllButton_),
                           static_cast<Widget*>(batchDoneButton_), static_cast<Widget*>(batchImportantButton_),
                           static_cast<Widget*>(batchDeleteButton_), static_cast<Widget*>(batchModeButton_) }) {
            w->setVisible(false);
        }
        refreshNotes();
    }
    setSearchPlaceholder();
    refreshCalendarInfo();
}

void ItemsPage::setSearchPlaceholder()
{
    searchInput_->setPlaceholder(tab_ == 0 ? L"搜索待办" : L"搜索便签");
}

void ItemsPage::persistTodos()
{
    if (onTodosChanged_) {
        onTodosChanged_();
    }
}

void ItemsPage::persistNotes()
{
    if (onNotesChanged_) {
        onNotesChanged_();
    }
}

} // namespace app