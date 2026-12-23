#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "app/pages/common/feature_page.h"
#include "notes/items_store.h"

namespace app {

class ItemsPage : public FeaturePage {
public:
    static constexpr float kWidth = 900.0f;
    static constexpr float kHeight = 560.0f;

    ItemsPage();

    void setStore(core::ItemsStore* store);
    void setOnTodosChanged(std::function<void()> callback);
    void setOnNotesChanged(std::function<void()> callback);
    void showTab(int index);
    void refreshAll();

private:
    class StringModel : public ui::ItemModel {
    public:
        std::vector<std::wstring> rows;
        int rowCount() const override { return static_cast<int>(rows.size()); }
        std::wstring data(int row, int column, ui::ItemRole role) const override;
    };

    void refreshFilters();
    void refreshTodos();
    void refreshNotes();
    void refreshDayTodos();
    void loadSelectedNote();
    void selectNoteRow(int row);
    void updateTodoButtons();
    void persistTodos();
    void persistNotes();
    int selectedTodoId() const;

    core::ItemsStore* store_ = nullptr;
    int tab_ = 0;
    core::TodoFilter filter_ = core::TodoFilter::All;
    std::vector<std::uint32_t> filteredIds_;
    std::vector<std::uint32_t> dayIds_;
    std::vector<int> noteRows_;
    int selectedTodoRow_ = -1;
    int selectedNoteRow_ = -1;
    int selectedDay_ = 0;
    int selectedDayYear_ = 0;
    int selectedDayMonth_ = 0;
    int selectedDayOfMonth_ = 0;
    bool loadingNote_ = false;

    ui::Tabs* tabs_ = nullptr;
    ui::Divider* dividerLeft_ = nullptr;
    ui::Divider* dividerRight_ = nullptr;

    ui::VirtualList* filterList_ = nullptr;
    ui::VirtualList* noteList_ = nullptr;
    ui::Label* leftInfo_ = nullptr;

    ui::Input* todoInput_ = nullptr;
    ui::Button* addTodoButton_ = nullptr;
    ui::VirtualList* todoList_ = nullptr;
    ui::Button* toggleButton_ = nullptr;
    ui::Button* importantButton_ = nullptr;
    ui::Button* deleteTodoButton_ = nullptr;
    ui::Label* todoHint_ = nullptr;

    ui::Input* noteTitle_ = nullptr;
    ui::TextArea* noteBody_ = nullptr;
    ui::Button* addNoteButton_ = nullptr;
    ui::Button* deleteNoteButton_ = nullptr;
    ui::Label* noteHint_ = nullptr;

    ui::Label* calDateLabel_ = nullptr;
    ui::VirtualList* calDayList_ = nullptr;

    ui::Label* weatherLabel_ = nullptr;
    ui::Calendar* calendar_ = nullptr;
    ui::Label* rightInfo_ = nullptr;

    StringModel filterModel_;
    StringModel todoModel_;
    StringModel noteModel_;
    StringModel dayModel_;

    std::function<void()> onTodosChanged_;
    std::function<void()> onNotesChanged_;
};

} // namespace app