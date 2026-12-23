#include "app/pages/items_page.h"

#include <algorithm>
#include <ctime>
#include <cwchar>
#include <memory>
#include <utility>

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

const wchar_t* weekdayLabel(int wday)
{
    static const wchar_t* const names[7] = { L"日", L"一", L"二", L"三", L"四", L"五", L"六" };
    return names[wday % 7];
}

std::wstring dateText(int year, int month, int day)
{
    wchar_t buffer[32];
    swprintf(buffer, 32, L"%04d-%02d-%02d", year, month, day);
    return buffer;
}

class ItemsLayout : public Layout {
public:
    ItemsLayout(ItemsPage* page, Tabs* tabs, Divider* leftDivider, Divider* rightDivider,
                VirtualList* filterList, VirtualList* noteList, Label* leftInfo, Input* todoInput,
                Button* addTodo, VirtualList* todoList, Button* toggle, Button* important,
                Button* deleteTodo, Label* todoHint, Input* noteTitle, TextArea* noteBody,
                Button* addNote, Button* deleteNote, Label* noteHint, Label* calDate,
                VirtualList* calDayList, Label* weather, Calendar* calendar, Label* rightInfo)
        : page_(page), tabs_(tabs), leftDivider_(leftDivider), rightDivider_(rightDivider),
          filterList_(filterList), noteList_(noteList), leftInfo_(leftInfo), todoInput_(todoInput),
          addTodo_(addTodo), todoList_(todoList), toggle_(toggle), important_(important),
          deleteTodo_(deleteTodo), todoHint_(todoHint), noteTitle_(noteTitle), noteBody_(noteBody),
          addNote_(addNote), deleteNote_(deleteNote), noteHint_(noteHint), calDate_(calDate),
          calDayList_(calDayList), weather_(weather), calendar_(calendar), rightInfo_(rightInfo)
    {
        (void)page_;
    }

    void apply(Widget& host) const override
    {
        const float h = host.height();
        tabs_->setBounds(Rect{ 20.0f, 2.0f, 260.0f, 34.0f });
        leftDivider_->setBounds(Rect{ 220.0f, 0.0f, 1.0f, h });
        rightDivider_->setBounds(Rect{ 640.0f, 0.0f, 1.0f, h });

        filterList_->setBounds(Rect{ 20.0f, 46.0f, 180.0f, h - 60.0f });
        noteList_->setBounds(Rect{ 20.0f, 46.0f, 180.0f, h - 60.0f });
        leftInfo_->setBounds(Rect{ 20.0f, 46.0f, 180.0f, 160.0f });

        todoInput_->setBounds(Rect{ 240.0f, 44.0f, 286.0f, 32.0f });
        addTodo_->setBounds(Rect{ 534.0f, 44.0f, 86.0f, 32.0f });
        todoList_->setBounds(Rect{ 240.0f, 88.0f, 380.0f, 356.0f });
        toggle_->setBounds(Rect{ 240.0f, 458.0f, 92.0f, 30.0f });
        important_->setBounds(Rect{ 340.0f, 458.0f, 92.0f, 30.0f });
        deleteTodo_->setBounds(Rect{ 440.0f, 458.0f, 64.0f, 30.0f });
        todoHint_->setBounds(Rect{ 512.0f, 461.0f, 112.0f, 24.0f });

        noteTitle_->setBounds(Rect{ 240.0f, 44.0f, 380.0f, 32.0f });
        noteBody_->setBounds(Rect{ 240.0f, 88.0f, 380.0f, 356.0f });
        addNote_->setBounds(Rect{ 240.0f, 458.0f, 88.0f, 30.0f });
        deleteNote_->setBounds(Rect{ 336.0f, 458.0f, 64.0f, 30.0f });
        noteHint_->setBounds(Rect{ 412.0f, 461.0f, 208.0f, 24.0f });

        calDate_->setBounds(Rect{ 240.0f, 44.0f, 380.0f, 32.0f });
        calDayList_->setBounds(Rect{ 240.0f, 88.0f, 380.0f, 396.0f });

        weather_->setBounds(Rect{ 660.0f, 44.0f, 220.0f, 24.0f });
        calendar_->setBounds(Rect{ 660.0f, 78.0f, 220.0f, 250.0f });
        rightInfo_->setBounds(Rect{ 660.0f, 342.0f, 220.0f, 132.0f });
    }

    Size measure(const Widget& host) const override { return Size{ host.width(), host.height() }; }

private:
    ItemsPage* page_ = nullptr;
    Tabs* tabs_ = nullptr;
    Divider* leftDivider_ = nullptr;
    Divider* rightDivider_ = nullptr;
    VirtualList* filterList_ = nullptr;
    VirtualList* noteList_ = nullptr;
    Label* leftInfo_ = nullptr;
    Input* todoInput_ = nullptr;
    Button* addTodo_ = nullptr;
    VirtualList* todoList_ = nullptr;
    Button* toggle_ = nullptr;
    Button* important_ = nullptr;
    Button* deleteTodo_ = nullptr;
    Label* todoHint_ = nullptr;
    Input* noteTitle_ = nullptr;
    TextArea* noteBody_ = nullptr;
    Button* addNote_ = nullptr;
    Button* deleteNote_ = nullptr;
    Label* noteHint_ = nullptr;
    Label* calDate_ = nullptr;
    VirtualList* calDayList_ = nullptr;
    Label* weather_ = nullptr;
    Calendar* calendar_ = nullptr;
    Label* rightInfo_ = nullptr;
};

} // namespace

ItemsPage::ItemsPage() : FeaturePage(L"便签 / 待办 / 日历")
{
    tabs_ = body()->add<Tabs>(std::vector<std::wstring>{ L"待办", L"便签", L"日历" });
    dividerLeft_ = body()->add<Divider>(Divider::Orientation::Vertical);
    dividerRight_ = body()->add<Divider>(Divider::Orientation::Vertical);
    filterList_ = body()->add<VirtualList>(&filterModel_);
    noteList_ = body()->add<VirtualList>(&noteModel_);
    leftInfo_ = body()->add<Label>(L"点击右侧日历选择日期，\n中间显示当天待办。", Label::TextType::Secondary);
    leftInfo_->setFontSize(12.0f);
    leftInfo_->setColor(theme::tokens().textTertiary);

    todoInput_ = body()->add<Input>();
    todoInput_->setPlaceholder(L"添加待办任务，回车确认");
    todoInput_->setMaxLength(60);
    addTodoButton_ = body()->add<Button>(L"添加任务", Button::Kind::Primary);
    addTodoButton_->setTextSize(12.0f);
    todoList_ = body()->add<VirtualList>(&todoModel_);
    toggleButton_ = body()->add<Button>(L"标记完成", Button::Kind::Default);
    toggleButton_->setTextSize(12.0f);
    importantButton_ = body()->add<Button>(L"标为重要", Button::Kind::Default);
    importantButton_->setTextSize(12.0f);
    deleteTodoButton_ = body()->add<Button>(L"删除", Button::Kind::Danger);
    deleteTodoButton_->setTextSize(12.0f);
    todoHint_ = body()->add<Label>(L"双击可切换完成", Label::TextType::Caption);
    todoHint_->setFontSize(11.0f);
    todoHint_->setHitTransparent(true);

    noteTitle_ = body()->add<Input>();
    noteTitle_->setPlaceholder(L"便签标题");
    noteTitle_->setMaxLength(40);
    noteBody_ = body()->add<TextArea>();
    noteBody_->setPlaceholder(L"在这里记录内容…");
    addNoteButton_ = body()->add<Button>(L"新建便签", Button::Kind::Primary);
    addNoteButton_->setTextSize(12.0f);
    deleteNoteButton_ = body()->add<Button>(L"删除", Button::Kind::Danger);
    deleteNoteButton_->setTextSize(12.0f);
    noteHint_ = body()->add<Label>(L"内容修改后自动保存", Label::TextType::Caption);
    noteHint_->setFontSize(11.0f);
    noteHint_->setHitTransparent(true);

    calDateLabel_ = body()->add<Label>(L"", Label::TextType::Heading);
    calDateLabel_->setFontSize(13.0f);
    calDateLabel_->setHitTransparent(true);
    calDayList_ = body()->add<VirtualList>(&dayModel_);

    weatherLabel_ = body()->add<Label>(L"天气　—°", Label::TextType::Secondary);
    weatherLabel_->setFontSize(12.0f);
    weatherLabel_->setHitTransparent(true);
    calendar_ = body()->add<Calendar>(2026, 12);
    rightInfo_ = body()->add<Label>(L"", Label::TextType::Secondary);
    rightInfo_->setFontSize(12.0f);
    rightInfo_->setHitTransparent(true);

    // Replace the placeholder layout (dialogs moved out of Layout construction).
    body()->setLayout(std::make_unique<ItemsLayout>(
        this, tabs_, dividerLeft_, dividerRight_, filterList_, noteList_, leftInfo_, todoInput_,
        addTodoButton_, todoList_, toggleButton_, importantButton_, deleteTodoButton_, todoHint_,
        noteTitle_, noteBody_, addNoteButton_, deleteNoteButton_, noteHint_, calDateLabel_,
        calDayList_, weatherLabel_, calendar_, rightInfo_));

    tabs_->setOnChanged([this](int index) { showTab(index); });

    filterModel_.rows = { L"全部任务", L"今天", L"重要", L"已完成" };
    filterList_->setOnSelectionChanged([this](int row) {
        if (row < 0 || row > 3) {
            return;
        }
        filter_ = static_cast<core::TodoFilter>(row);
        refreshTodos();
    });
    filterList_->setSelectedIndex(0);

    noteList_->setOnSelectionChanged([this](int row) { selectNoteRow(row); });

    auto addTodoFromInput = [this] {
        if (store_ == nullptr) {
            return;
        }
        const std::wstring title = todoInput_->text();
        if (title.empty()) {
            return;
        }
        store_->addTodo(title, core::todayDate(), false);
        todoInput_->setText(L"");
        persistTodos();
        refreshTodos();
        refreshDayTodos();
    };
    addTodoButton_->setOnClicked(addTodoFromInput);
    todoInput_->setOnSubmit([addTodoFromInput](const std::wstring&) { addTodoFromInput(); });

    todoList_->setOnSelectionChanged([this](int row) {
        selectedTodoRow_ = row;
        updateTodoButtons();
    });
    todoList_->setOnActivated([this](int row) {
        selectedTodoRow_ = row;
        if (store_ == nullptr || row < 0 || row >= static_cast<int>(filteredIds_.size())) {
            return;
        }
        store_->toggleTodoDone(filteredIds_[static_cast<std::size_t>(row)]);
        persistTodos();
        refreshTodos();
        refreshDayTodos();
    });
    toggleButton_->setOnClicked([this] {
        const int id = selectedTodoId();
        if (store_ == nullptr || id < 0) {
            return;
        }
        store_->toggleTodoDone(static_cast<std::uint32_t>(id));
        persistTodos();
        refreshTodos();
        refreshDayTodos();
    });
    importantButton_->setOnClicked([this] {
        const int id = selectedTodoId();
        if (store_ == nullptr || id < 0) {
            return;
        }
        for (auto& todo : store_->mutableTodos()) {
            if (todo.id == static_cast<std::uint32_t>(id)) {
                todo.important = !todo.important;
                break;
            }
        }
        persistTodos();
        refreshTodos();
        refreshDayTodos();
    });
    deleteTodoButton_->setOnClicked([this] {
        const int id = selectedTodoId();
        if (store_ == nullptr || id < 0) {
            return;
        }
        store_->removeTodo(static_cast<std::uint32_t>(id));
        persistTodos();
        refreshTodos();
        refreshDayTodos();
    });

    addNoteButton_->setOnClicked([this] {
        if (store_ == nullptr) {
            return;
        }
        const auto& added = store_->addNote();
        const std::uint32_t id = added.id;
        persistNotes();
        refreshNotes();
        const auto& notes = store_->notes();
        for (int i = 0; i < static_cast<int>(notes.size()); ++i) {
            if (notes[static_cast<std::size_t>(i)].id == id) {
                noteList_->setSelectedIndex(i);
                selectNoteRow(i);
                break;
            }
        }
    });
    deleteNoteButton_->setOnClicked([this] {
        if (store_ == nullptr || selectedNoteRow_ < 0) {
            return;
        }
        const auto& notes = store_->notes();
        if (selectedNoteRow_ >= static_cast<int>(notes.size())) {
            return;
        }
        const std::uint32_t id = notes[static_cast<std::size_t>(selectedNoteRow_)].id;
        store_->removeNote(id);
        persistNotes();
        selectedNoteRow_ = -1;
        refreshNotes();
        loadSelectedNote();
    });

    noteTitle_->setOnChanged([this](const std::wstring& value) {
        if (loadingNote_ || store_ == nullptr || selectedNoteRow_ < 0) {
            return;
        }
        const auto& notes = store_->notes();
        if (selectedNoteRow_ >= static_cast<int>(notes.size())) {
            return;
        }
        const std::uint32_t id = notes[static_cast<std::size_t>(selectedNoteRow_)].id;
        store_->updateNote(id, value, noteBody_->text());
        persistNotes();
        const int keep = selectedNoteRow_;
        refreshNotes();
        noteList_->setSelectedIndex(keep);
    });
    noteBody_->setOnChanged([this](const std::wstring& value) {
        if (loadingNote_ || store_ == nullptr || selectedNoteRow_ < 0) {
            return;
        }
        const auto& notes = store_->notes();
        if (selectedNoteRow_ >= static_cast<int>(notes.size())) {
            return;
        }
        const std::uint32_t id = notes[static_cast<std::size_t>(selectedNoteRow_)].id;
        store_->updateNote(id, noteTitle_->text(), value);
        persistNotes();
    });

    calDayList_->setOnActivated([this](int row) {
        if (store_ == nullptr || row < 0 || row >= static_cast<int>(dayIds_.size())) {
            return;
        }
        store_->toggleTodoDone(dayIds_[static_cast<std::size_t>(row)]);
        persistTodos();
        refreshDayTodos();
        refreshTodos();
    });

    calendar_->setToday(2026, 12, 22);
    calendar_->setSelectedDate(2026, 12, 22);
    calendar_->setOnDateSelected([this](int year, int month, int day) {
        selectedDayYear_ = year;
        selectedDayMonth_ = month;
        selectedDayOfMonth_ = day;
        selectedDay_ = core::makeDate(year, month, day);
        refreshDayTodos();
    });
    selectedDayYear_ = 2026;
    selectedDayMonth_ = 12;
    selectedDayOfMonth_ = 22;
    selectedDay_ = core::makeDate(2026, 12, 22);

    body()->applyLayout();
    showTab(0);
}

void ItemsPage::setStore(core::ItemsStore* store)
{
    store_ = store;
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    const int year = local.tm_year + 1900;
    const int month = local.tm_mon + 1;
    const int day = local.tm_mday;
    selectedDayYear_ = year;
    selectedDayMonth_ = month;
    selectedDayOfMonth_ = day;
    selectedDay_ = core::makeDate(year, month, day);
    calendar_->setToday(year, month, day);
    calendar_->setSelectedDate(year, month, day);
    calendar_->setDisplayedMonth(year, month);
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

void ItemsPage::refreshAll()
{
    refreshFilters();
    refreshTodos();
    refreshNotes();
    loadSelectedNote();
    refreshDayTodos();
}

void ItemsPage::refreshFilters()
{
    filterList_->setModel(&filterModel_);
    filterList_->setSelectedIndex(static_cast<int>(filter_));
}

void ItemsPage::refreshTodos()
{
    filteredIds_.clear();
    todoModel_.rows.clear();
    if (store_ != nullptr) {
        const int today = core::todayDate();
        filteredIds_ = store_->filterTodos(filter_, today);
        for (std::uint32_t id : filteredIds_) {
            for (const auto& todo : store_->todos()) {
                if (todo.id != id) {
                    continue;
                }
                std::wstring label = todo.done ? L"✓  " : L"○  ";
                if (todo.important) {
                    label += L"★ ";
                }
                label += todo.title;
                if (todo.dueDate != 0) {
                    int y = 0, m = 0, d = 0;
                    core::splitDate(todo.dueDate, y, m, d);
                    wchar_t buf[24];
                    swprintf(buf, 24, L"　%02d-%02d", m, d);
                    label += buf;
                }
                todoModel_.rows.push_back(std::move(label));
                break;
            }
        }
    }
    todoList_->setModel(&todoModel_);
    if (filteredIds_.empty()) {
        selectedTodoRow_ = -1;
    } else if (selectedTodoRow_ < 0 || selectedTodoRow_ >= static_cast<int>(filteredIds_.size())) {
        selectedTodoRow_ = 0;
    }
    todoList_->setSelectedIndex(selectedTodoRow_);
    todoList_->invalidate();
    updateTodoButtons();
}

void ItemsPage::refreshNotes()
{
    noteModel_.rows.clear();
    noteRows_.clear();
    if (store_ != nullptr) {
        const auto& notes = store_->notes();
        for (int i = 0; i < static_cast<int>(notes.size()); ++i) {
            std::wstring title = notes[static_cast<std::size_t>(i)].title;
            if (title.empty()) {
                title = L"无标题便签";
            }
            noteModel_.rows.push_back(std::move(title));
            noteRows_.push_back(i);
        }
    }
    noteList_->setModel(&noteModel_);
    if (selectedNoteRow_ < 0 && !noteModel_.rows.empty()) {
        selectedNoteRow_ = 0;
    }
    if (selectedNoteRow_ >= static_cast<int>(noteModel_.rows.size())) {
        selectedNoteRow_ = noteModel_.rows.empty() ? -1 : static_cast<int>(noteModel_.rows.size()) - 1;
    }
    if (selectedNoteRow_ >= 0) {
        noteList_->setSelectedIndex(selectedNoteRow_);
    }
}

void ItemsPage::selectNoteRow(int row)
{
    selectedNoteRow_ = row;
    loadSelectedNote();
}

void ItemsPage::loadSelectedNote()
{
    loadingNote_ = true;
    if (store_ == nullptr || selectedNoteRow_ < 0) {
        noteTitle_->setText(L"");
        noteBody_->setText(L"");
        deleteNoteButton_->setEnabled(false);
    } else {
        const auto& notes = store_->notes();
        if (selectedNoteRow_ < static_cast<int>(notes.size())) {
            const auto& note = notes[static_cast<std::size_t>(selectedNoteRow_)];
            noteTitle_->setText(note.title);
            noteBody_->setText(note.body);
            deleteNoteButton_->setEnabled(true);
        } else {
            noteTitle_->setText(L"");
            noteBody_->setText(L"");
            deleteNoteButton_->setEnabled(false);
        }
    }
    loadingNote_ = false;
}

void ItemsPage::refreshDayTodos()
{
    dayIds_.clear();
    dayModel_.rows.clear();
    if (store_ != nullptr) {
        dayIds_ = store_->todosOnDate(selectedDay_);
        for (std::uint32_t id : dayIds_) {
            for (const auto& todo : store_->todos()) {
                if (todo.id == id) {
                    dayModel_.rows.push_back((todo.done ? L"✓  " : L"○  ") + todo.title);
                    break;
                }
            }
        }
    }
    calDayList_->setModel(&dayModel_);
    calDayList_->invalidate();

    std::tm tm{};
    tm.tm_year = selectedDayYear_ - 1900;
    tm.tm_mon = selectedDayMonth_ - 1;
    tm.tm_mday = selectedDayOfMonth_;
    tm.tm_isdst = -1;
    std::mktime(&tm);
    std::wstring label = dateText(selectedDayYear_, selectedDayMonth_, selectedDayOfMonth_) + L"　星期" +
                         weekdayLabel(tm.tm_wday) + L"　共 " + std::to_wstring(dayIds_.size()) + L" 项待办";
    calDateLabel_->setText(label);
    rightInfo_->setText(L"当前筛选：" + std::wstring(tab_ == 0 ? L"待办" : (tab_ == 1 ? L"便签" : L"日历")) +
                        L"\n共 " + std::to_wstring(store_ != nullptr ? store_->todos().size() : 0) + L" 项待办、" +
                        std::to_wstring(store_ != nullptr ? store_->notes().size() : 0) + L" 条便签");
}

void ItemsPage::showTab(int index)
{
    tab_ = index < 0 || index > 2 ? 0 : index;
    tabs_->setSelectedIndex(tab_);
    const bool todo = tab_ == 0;
    const bool notes = tab_ == 1;
    const bool cal = tab_ == 2;

    filterList_->setVisible(todo);
    todoInput_->setVisible(todo);
    addTodoButton_->setVisible(todo);
    todoList_->setVisible(todo);
    toggleButton_->setVisible(todo);
    importantButton_->setVisible(todo);
    deleteTodoButton_->setVisible(todo);
    todoHint_->setVisible(todo);

    noteList_->setVisible(notes);
    noteTitle_->setVisible(notes);
    noteBody_->setVisible(notes);
    addNoteButton_->setVisible(notes);
    deleteNoteButton_->setVisible(notes);
    noteHint_->setVisible(notes);

    leftInfo_->setVisible(cal);
    calDateLabel_->setVisible(cal);
    calDayList_->setVisible(cal);

    refreshDayTodos();
}

void ItemsPage::updateTodoButtons()
{
    const bool has = selectedTodoId() >= 0;
    toggleButton_->setEnabled(has);
    importantButton_->setEnabled(has);
    deleteTodoButton_->setEnabled(has);
    if (!has || store_ == nullptr) {
        toggleButton_->setText(L"标记完成");
        importantButton_->setText(L"标为重要");
        return;
    }
    const int id = selectedTodoId();
    for (const auto& todo : store_->todos()) {
        if (todo.id == static_cast<std::uint32_t>(id)) {
            toggleButton_->setText(todo.done ? L"设为未完成" : L"标记完成");
            importantButton_->setText(todo.important ? L"取消重要" : L"标为重要");
            break;
        }
    }
}

int ItemsPage::selectedTodoId() const
{
    if (selectedTodoRow_ < 0 || selectedTodoRow_ >= static_cast<int>(filteredIds_.size())) {
        return -1;
    }
    return static_cast<int>(filteredIds_[static_cast<std::size_t>(selectedTodoRow_)]);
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