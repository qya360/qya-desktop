#pragma once

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "app/pages/common/feature_page.h"
#include "notes/items_store.h"

namespace ui {
class ImageStrip;
class RichTextEditor;
class Menu;
class ContextMenu;
class SearchBox;
}

namespace app {

class ItemsTabPanel;
class FieldChip;
class DateTimePickerOverlay;
class ColorSwatchRow;
class PropertyRow;
class PropertyPickerOverlay;

class ItemsPage : public FeaturePage {
public:
    static constexpr float kWidth = 900.0f;
    static constexpr float kHeight = 560.0f;

    ItemsPage();

    void setStore(core::ItemsStore* store);
    void setOnTodosChanged(std::function<void()> callback);
    void setOnNotesChanged(std::function<void()> callback);
    void setOnStickyRequested(std::function<void(std::uint32_t)> callback);
    void showTab(int index);
    int activeTab() const { return tab_; }
    void setWeatherText(std::wstring text);
    void refreshAll();
    void openTodoById(std::uint32_t id);
    void openNoteById(std::uint32_t id);
    void beginQuickNote();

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
    void refreshCalendarInfo();
    void refreshSubtasks();
    void loadSelectedTodo();
    void loadSelectedNote();
    void updateTodoButtons();
    void updateSubtaskControls();
    void updateNoteButtons();
    void persistTodos();
    void persistNotes();
    void addTodoFromInput();
    void addSubtaskFromInput();
    void convertSelectedNoteToTodo();
    void duplicateSelectedNote();
    void toggleSelectedNoteTrash();
    void convertSelectedTodoToNote();
    void setBatchMode(bool enabled);
    void updateBatchVisibility();
    void updateBatchHint();
    void toggleBatchItem(std::uint32_t id);
    void addNoteAndSelect();
    void applyTodoEdit(bool refreshList);
    void applyNoteEdit(bool refreshList);
    void toggleNoteFormat(unsigned flag);
    void refreshNoteFormatButtons();
    void pickNoteImages();
    void removeSelectedNoteImage();
    void refreshNoteImages();
    void updateTodoViewVisibility();
    void updateQuickAddControls();
    void clearDateFilter();
    void deleteSelectedTodoFromDetail();

    int selectedTodoId() const;
    int selectedNoteId() const;
    core::TodoItem* selectedTodo();
    core::NoteItem* selectedNote();
    std::wstring searchQuery() const;
    void setSearchPlaceholder();

    core::ItemsStore* store_ = nullptr;
    int tab_ = 0; // 0 todo, 1 note
    core::TodoFilter filter_ = core::TodoFilter::Today;
    bool dateFilterActive_ = false;
    bool listFilterActive_ = false;
    std::wstring listFilter_;
    std::vector<std::wstring> customLists_;
    bool batchMode_ = false;
    std::set<std::uint32_t> batchSelected_;
    bool noteTrashView_ = false;
    std::uint32_t lastDeletedTodoId_ = 0;
    std::uint32_t lastDeletedNoteId_ = 0;
    std::vector<std::uint32_t> filteredIds_;
    std::vector<int> noteRows_;
    int selectedTodoRow_ = -1;
    int rowMenuRow_ = -1;
    int selectedNoteRow_ = -1;
    int selectedDayYear_ = 0;
    int selectedDayMonth_ = 0;
    int selectedDayOfMonth_ = 0;
    int selectedDay_ = 0;
    bool loadingTodo_ = false;
    bool loadingQuick_ = false;
    bool loadingNote_ = false;
    bool suppressTodoSelection_ = false;
    bool suppressNoteSelection_ = false;
    bool todoDetailOpen_ = false;
    int noteFilter_ = 0; // 0 全部, 1 置顶, 2 贴桌面, 3 有提醒, 4 回收站
    int quickAddDate_ = 0;
    int pickerIntent_ = 0; // 1 快速日期 2 快速提醒 3 待办日期 4 待办提醒 5 便签提醒
    std::wstring quickAddReminder_;
    std::wstring quickAddList_;

    ItemsTabPanel* tabPanel_ = nullptr;
    FieldChip* quickDateChip_ = nullptr;
    FieldChip* quickRemindChip_ = nullptr;
    DateTimePickerOverlay* picker_ = nullptr;
    ColorSwatchRow* noteColorDots_ = nullptr;
    PropertyRow* todoDateRow_ = nullptr;
    PropertyRow* todoRemindRow_ = nullptr;
    PropertyRow* todoRepeatRow_ = nullptr;
    PropertyRow* todoListRow_ = nullptr;
    PropertyRow* todoTagsRow_ = nullptr;
    PropertyPickerOverlay* propertyPicker_ = nullptr;
    ui::ContextMenu* todoRepeatMenu_ = nullptr;
    ui::ContextMenu* todoReminderMenu_ = nullptr;
    ui::ContextMenu* todoRowMenu_ = nullptr;
    ui::Button* notifyButton_ = nullptr;
    ui::ContextMenu* notifyMenu_ = nullptr;
    ui::Divider* dividerLeft_ = nullptr;
    ui::Divider* dividerRight_ = nullptr;
    ui::SearchBox* searchInput_ = nullptr;
    ui::VirtualList* filterList_ = nullptr;
    ui::VirtualList* noteList_ = nullptr;
    ui::Button* clearDateButton_ = nullptr;

    ui::Input* todoInput_ = nullptr;
    ui::Button* addTodoButton_ = nullptr;
    ui::VirtualList* todoList_ = nullptr;
    ui::Input* todoTitleInput_ = nullptr;
    ui::TextArea* todoDetailInput_ = nullptr;
    ui::Input* todoListInput_ = nullptr;
    ui::Input* todoTagsInput_ = nullptr;
    ui::Input* todoTimeInput_ = nullptr;
    ui::Select* todoRepeatSelect_ = nullptr;
    ui::Button* todoToggleButton_ = nullptr;
    ui::Button* todoImportantButton_ = nullptr;
    ui::Button* todoDeleteButton_ = nullptr;
    ui::Menu* todoMoreMenu_ = nullptr;
    ui::Button* todoPinDateButton_ = nullptr;
    ui::Button* todoReminderButton_ = nullptr;
    ui::Button* todoToNoteButton_ = nullptr;
    ui::Label* todoHint_ = nullptr;
    ui::Input* todoSubtaskInput_ = nullptr;
    ui::Button* addSubtaskButton_ = nullptr;
    ui::Button* deleteSubtaskButton_ = nullptr;
    ui::Button* todoUndoButton_ = nullptr;
    ui::Button* noteUndoButton_ = nullptr;
    ui::Button* batchModeButton_ = nullptr;
    ui::Button* batchSelectAllButton_ = nullptr;
    ui::Button* batchDoneButton_ = nullptr;
    ui::Button* batchImportantButton_ = nullptr;
    ui::Button* batchDeleteButton_ = nullptr;
    ui::Label* batchHint_ = nullptr;
    ui::VirtualList* subtaskList_ = nullptr;

    ui::Button* addNoteButton_ = nullptr;
    ui::Input* noteTitle_ = nullptr;
    ui::TextArea* noteBody_ = nullptr;
    ui::Button* noteColorButton_ = nullptr;
    ui::Button* notePinButton_ = nullptr;
    ui::Button* noteRemindButton_ = nullptr;
    ui::Button* noteClearReminderButton_ = nullptr;
    ui::Button* deleteNoteButton_ = nullptr;
    ui::Menu* noteMoreMenu_ = nullptr;
    ui::Button* noteTrashButton_ = nullptr;
    ui::Button* noteToTodoButton_ = nullptr;
    ui::Button* noteStickyButton_ = nullptr;
    ui::RichTextEditor* noteEditor_ = nullptr;
    ui::Button* noteRemoveImageButton_ = nullptr;
    ui::ImageStrip* noteImages_ = nullptr;
    ui::Select* noteColorSelect_ = nullptr;
    ui::Select* noteFilterSelect_ = nullptr;
    ui::Label* todoHeaderLabel_ = nullptr;
    ui::Label* subtaskHeaderLabel_ = nullptr;
    ui::Button* todoDetailBackButton_ = nullptr;
    ui::Select* quickDateSelect_ = nullptr;
    ui::Select* quickRemindSelect_ = nullptr;
    ui::Select* quickListSelect_ = nullptr;
    ui::Input* noteTimeInput_ = nullptr;
    ui::Label* noteHint_ = nullptr;

    ui::Calendar* calendar_ = nullptr;
    ui::Label* calInfoLabel_ = nullptr;
    ui::Label* weatherLabel_ = nullptr;

    StringModel filterModel_;
    StringModel todoModel_;
    StringModel noteModel_;
    StringModel subtaskModel_;

    std::function<void()> onTodosChanged_;
    std::function<void()> onNotesChanged_;
    std::function<void(std::uint32_t)> onStickyRequested_;
};

} // namespace app