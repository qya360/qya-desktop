#include "app/services/suite_migrator.h"

#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace app {

namespace {

struct ProductEntry {
    const wchar_t* folder;
    const wchar_t* displayName;
    const wchar_t* exeName;
    const wchar_t* upgradeCode;
};

// UpgradeCode stays fixed per product across all versions; ProductCode changes with
// each release version so MajorUpgrade can replace older releases in place while
// suite migration enumerates installed products by UpgradeCode.
const ProductEntry kProducts[] = {
    { L"notes", L"青芽便签待办", L"QYaNotes.exe", L"{22FE54AE-4F61-5F79-8381-37C0A96817E6}" },
    { L"search", L"青芽文件搜索", L"QYaSearch.exe", L"{78CC1D4B-1E44-55CA-8911-0A8CA7A4CEC4}" },
    { L"shot", L"青芽截图", L"QYaShot.exe", L"{D939ED64-7C8B-5CD4-9A88-C5A6A8CBFBB3}" },
    { L"recycle", L"青芽回收站清理", L"QYaRecycle.exe", L"{42069506-D9B3-53F4-A018-11312B9FE2CC}" },
};

constexpr const wchar_t* kDesktopUpgradeCode = L"{FDE178F8-38DA-5063-99F5-53DDD68BDBE3}";

struct SqliteApi {
    HMODULE module = nullptr;
    int (*open_v2)(const char*, void**, int, const char*) = nullptr;
    int (*close_v2)(void*) = nullptr;
    int (*exec)(void*, const char*, void*, void*, char**) = nullptr;
    int (*prepare_v2)(void*, const char*, int, void**, const char**) = nullptr;
    int (*step)(void*) = nullptr;
    int (*finalize)(void*) = nullptr;
    int (*bind_text16)(void*, int, const void*, int, void (*)(void*)) = nullptr;
    int (*bind_int)(void*, int, int) = nullptr;
    int (*bind_int64)(void*, int, long long) = nullptr;
    const void* (*column_text16)(void*, int) = nullptr;
    int (*column_bytes16)(void*, int) = nullptr;
    int (*column_int)(void*, int) = nullptr;
    long long (*column_int64)(void*, int) = nullptr;

    bool load()
    {
        if (module != nullptr) {
            return true;
        }
        module = LoadLibraryW(L"winsqlite3.dll");
        if (module == nullptr) {
            return false;
        }
        open_v2 = reinterpret_cast<decltype(open_v2)>(GetProcAddress(module, "sqlite3_open_v2"));
        close_v2 = reinterpret_cast<decltype(close_v2)>(GetProcAddress(module, "sqlite3_close_v2"));
        exec = reinterpret_cast<decltype(exec)>(GetProcAddress(module, "sqlite3_exec"));
        prepare_v2 = reinterpret_cast<decltype(prepare_v2)>(GetProcAddress(module, "sqlite3_prepare_v2"));
        step = reinterpret_cast<decltype(step)>(GetProcAddress(module, "sqlite3_step"));
        finalize = reinterpret_cast<decltype(finalize)>(GetProcAddress(module, "sqlite3_finalize"));
        bind_text16 = reinterpret_cast<decltype(bind_text16)>(GetProcAddress(module, "sqlite3_bind_text16"));
        bind_int = reinterpret_cast<decltype(bind_int)>(GetProcAddress(module, "sqlite3_bind_int"));
        bind_int64 = reinterpret_cast<decltype(bind_int64)>(GetProcAddress(module, "sqlite3_bind_int64"));
        column_text16 = reinterpret_cast<decltype(column_text16)>(GetProcAddress(module, "sqlite3_column_text16"));
        column_bytes16 = reinterpret_cast<decltype(column_bytes16)>(GetProcAddress(module, "sqlite3_column_bytes16"));
        column_int = reinterpret_cast<decltype(column_int)>(GetProcAddress(module, "sqlite3_column_int"));
        column_int64 = reinterpret_cast<decltype(column_int64)>(GetProcAddress(module, "sqlite3_column_int64"));
        return open_v2 && close_v2 && exec && prepare_v2 && step && finalize && bind_text16 && bind_int &&
               bind_int64 && column_text16 && column_bytes16 && column_int && column_int64;
    }
};

SqliteApi& sqliteApi()
{
    static SqliteApi api;
    api.load();
    return api;
}

void (*transientDestructor())(void*)
{
    return reinterpret_cast<void (*)(void*)>(static_cast<intptr_t>(-1));
}

std::string toUtf8(const std::wstring& text)
{
    if (text.empty()) {
        return std::string();
    }
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr,
                                           nullptr);
    std::string out(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), out.data(), length, nullptr, nullptr);
    return out;
}

std::wstring columnText16(void* stmt, int index)
{
    SqliteApi& api = sqliteApi();
    const void* text = api.column_text16(stmt, index);
    const int bytes = api.column_bytes16(stmt, index);
    if (text == nullptr || bytes <= 0) {
        return std::wstring();
    }
    return std::wstring(static_cast<const wchar_t*>(text), static_cast<std::size_t>(bytes) / sizeof(wchar_t));
}

bool execSql(void* db, const char* sql)
{
    return sqliteApi().exec(db, sql, nullptr, nullptr, nullptr) == 0;
}

void bindText16(void* stmt, int index, const std::wstring& text)
{
    sqliteApi().bind_text16(stmt, index, text.c_str(), static_cast<int>(text.size() * sizeof(wchar_t)),
                            transientDestructor());
}

void* openDatabase(const std::wstring& path, int flags)
{
    SqliteApi& api = sqliteApi();
    if (!api.load()) {
        return nullptr;
    }
    void* db = nullptr;
    const std::string utf8 = toUtf8(path);
    if (api.open_v2(utf8.c_str(), &db, flags, nullptr) != 0 || db == nullptr) {
        if (db != nullptr) {
            api.close_v2(db);
        }
        return nullptr;
    }
    api.exec(db, "PRAGMA busy_timeout=3000;", nullptr, nullptr, nullptr);
    return db;
}

bool tableExists(void* db, const char* table)
{
    SqliteApi& api = sqliteApi();
    const std::string sql = std::string("SELECT count(*) FROM sqlite_master WHERE type='table' AND name='") + table +
                            "';";
    void* stmt = nullptr;
    int count = 0;
    if (api.prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) == 0 && stmt != nullptr) {
        if (api.step(stmt) == 100) {
            count = api.column_int(stmt, 0);
        }
        api.finalize(stmt);
    }
    return count > 0;
}

void ensureTargetSchema(void* db)
{
    execSql(db,
            "CREATE TABLE IF NOT EXISTS settings(key TEXT PRIMARY KEY, value TEXT NOT NULL DEFAULT '');"
            "CREATE TABLE IF NOT EXISTS todos("
            "  id INTEGER PRIMARY KEY, title TEXT NOT NULL, detail TEXT NOT NULL DEFAULT '',"
            "  done INTEGER NOT NULL DEFAULT 0, important INTEGER NOT NULL DEFAULT 0,"
            "  due_date INTEGER NOT NULL DEFAULT 0, repeat_rule INTEGER NOT NULL DEFAULT 0,"
            "  reminder TEXT NOT NULL DEFAULT '', list_name TEXT NOT NULL DEFAULT '',"
            "  created_at INTEGER NOT NULL DEFAULT 0, completed_at INTEGER NOT NULL DEFAULT 0,"
            "  deleted_at INTEGER NOT NULL DEFAULT 0, reminded_for TEXT NOT NULL DEFAULT '',"
            "  subtasks TEXT NOT NULL DEFAULT '', tags TEXT NOT NULL DEFAULT '');"
            "CREATE TABLE IF NOT EXISTS notes("
            "  id INTEGER PRIMARY KEY, title TEXT NOT NULL, body TEXT NOT NULL DEFAULT '',"
            "  color INTEGER NOT NULL DEFAULT 0, pinned INTEGER NOT NULL DEFAULT 0,"
            "  reminder_date INTEGER NOT NULL DEFAULT 0, reminder TEXT NOT NULL DEFAULT '',"
            "  created_at INTEGER NOT NULL DEFAULT 0, updated_at INTEGER NOT NULL DEFAULT 0,"
            "  deleted_at INTEGER NOT NULL DEFAULT 0, reminded_for TEXT NOT NULL DEFAULT '',"
            "  sticky INTEGER NOT NULL DEFAULT 0, sticky_x INTEGER NOT NULL DEFAULT 0,"
            "  sticky_y INTEGER NOT NULL DEFAULT 0, sticky_collapsed INTEGER NOT NULL DEFAULT 0,"
            "  sticky_sleep INTEGER NOT NULL DEFAULT 0, body_format TEXT NOT NULL DEFAULT '',"
            "  images TEXT NOT NULL DEFAULT '');");
    execSql(db, "ALTER TABLE todos ADD COLUMN subtasks TEXT NOT NULL DEFAULT '';");
    execSql(db, "ALTER TABLE todos ADD COLUMN tags TEXT NOT NULL DEFAULT '';");
    execSql(db, "ALTER TABLE notes ADD COLUMN sticky INTEGER NOT NULL DEFAULT 0;");
    execSql(db, "ALTER TABLE notes ADD COLUMN sticky_x INTEGER NOT NULL DEFAULT 0;");
    execSql(db, "ALTER TABLE notes ADD COLUMN sticky_y INTEGER NOT NULL DEFAULT 0;");
    execSql(db, "ALTER TABLE notes ADD COLUMN sticky_collapsed INTEGER NOT NULL DEFAULT 0;");
    execSql(db, "ALTER TABLE notes ADD COLUMN sticky_sleep INTEGER NOT NULL DEFAULT 0;");
    execSql(db, "ALTER TABLE notes ADD COLUMN body_format TEXT NOT NULL DEFAULT '';");
    execSql(db, "ALTER TABLE notes ADD COLUMN images TEXT NOT NULL DEFAULT '';");
}

struct TodoRow {
    long long id = 0;
    std::wstring title;
    std::wstring detail;
    int done = 0;
    int important = 0;
    int dueDate = 0;
    int repeat = 0;
    std::wstring reminder;
    std::wstring listName;
    long long createdAt = 0;
    long long completedAt = 0;
    long long deletedAt = 0;
    std::wstring remindedFor;
    std::wstring subtasks;
    std::wstring tags;
};

struct NoteRow {
    long long id = 0;
    std::wstring title;
    std::wstring body;
    int color = 0;
    int pinned = 0;
    int reminderDate = 0;
    std::wstring reminder;
    long long createdAt = 0;
    long long updatedAt = 0;
    long long deletedAt = 0;
    std::wstring remindedFor;
    int sticky = 0;
    int stickyX = 0;
    int stickyY = 0;
    int stickyCollapsed = 0;
    int stickySleep = 0;
    std::wstring bodyFormat;
    std::wstring images;
};

void readSettings(void* db, std::vector<std::pair<std::wstring, std::wstring>>& out)
{
    SqliteApi& api = sqliteApi();
    if (!tableExists(db, "settings")) {
        return;
    }
    void* stmt = nullptr;
    if (api.prepare_v2(db, "SELECT key,value FROM settings;", -1, &stmt, nullptr) == 0 && stmt != nullptr) {
        while (api.step(stmt) == 100) {
            out.emplace_back(columnText16(stmt, 0), columnText16(stmt, 1));
        }
        api.finalize(stmt);
    }
}

void readTodos(void* db, std::vector<TodoRow>& out)
{
    SqliteApi& api = sqliteApi();
    if (!tableExists(db, "todos")) {
        return;
    }
    void* stmt = nullptr;
    const char* sql = "SELECT id,title,detail,done,important,due_date,repeat_rule,reminder,list_name,"
                      "created_at,completed_at,deleted_at,reminded_for,subtasks,tags FROM todos ORDER BY id;";
    if (api.prepare_v2(db, sql, -1, &stmt, nullptr) == 0 && stmt != nullptr) {
        while (api.step(stmt) == 100) {
            TodoRow row;
            row.id = api.column_int64(stmt, 0);
            row.title = columnText16(stmt, 1);
            row.detail = columnText16(stmt, 2);
            row.done = api.column_int(stmt, 3);
            row.important = api.column_int(stmt, 4);
            row.dueDate = api.column_int(stmt, 5);
            row.repeat = api.column_int(stmt, 6);
            row.reminder = columnText16(stmt, 7);
            row.listName = columnText16(stmt, 8);
            row.createdAt = api.column_int64(stmt, 9);
            row.completedAt = api.column_int64(stmt, 10);
            row.deletedAt = api.column_int64(stmt, 11);
            row.remindedFor = columnText16(stmt, 12);
            row.subtasks = columnText16(stmt, 13);
            row.tags = columnText16(stmt, 14);
            out.push_back(std::move(row));
        }
        api.finalize(stmt);
    }
}

void readNotes(void* db, std::vector<NoteRow>& out)
{
    SqliteApi& api = sqliteApi();
    if (!tableExists(db, "notes")) {
        return;
    }
    void* stmt = nullptr;
    const char* sql = "SELECT id,title,body,color,pinned,reminder_date,reminder,created_at,updated_at,"
                      "deleted_at,reminded_for,sticky,sticky_x,sticky_y,sticky_collapsed,sticky_sleep,"
                      "body_format,images FROM notes ORDER BY id;";
    if (api.prepare_v2(db, sql, -1, &stmt, nullptr) == 0 && stmt != nullptr) {
        while (api.step(stmt) == 100) {
            NoteRow row;
            row.id = api.column_int64(stmt, 0);
            row.title = columnText16(stmt, 1);
            row.body = columnText16(stmt, 2);
            row.color = api.column_int(stmt, 3);
            row.pinned = api.column_int(stmt, 4);
            row.reminderDate = api.column_int(stmt, 5);
            row.reminder = columnText16(stmt, 6);
            row.createdAt = api.column_int64(stmt, 7);
            row.updatedAt = api.column_int64(stmt, 8);
            row.deletedAt = api.column_int64(stmt, 9);
            row.remindedFor = columnText16(stmt, 10);
            row.sticky = api.column_int(stmt, 11);
            row.stickyX = api.column_int(stmt, 12);
            row.stickyY = api.column_int(stmt, 13);
            row.stickyCollapsed = api.column_int(stmt, 14);
            row.stickySleep = api.column_int(stmt, 15);
            row.bodyFormat = columnText16(stmt, 16);
            row.images = columnText16(stmt, 17);
            out.push_back(std::move(row));
        }
        api.finalize(stmt);
    }
}

bool existingTodoMatches(void* db, const TodoRow& row)
{
    SqliteApi& api = sqliteApi();
    void* stmt = nullptr;
    bool match = false;
    if (api.prepare_v2(db, "SELECT title,detail,created_at FROM todos WHERE id=?1;", -1, &stmt, nullptr) == 0 &&
        stmt != nullptr) {
        api.bind_int64(stmt, 1, row.id);
        if (api.step(stmt) == 100) {
            match = columnText16(stmt, 0) == row.title && columnText16(stmt, 1) == row.detail &&
                    api.column_int64(stmt, 2) == row.createdAt;
        }
        api.finalize(stmt);
    }
    return match;
}

bool existingNoteMatches(void* db, const NoteRow& row)
{
    SqliteApi& api = sqliteApi();
    void* stmt = nullptr;
    bool match = false;
    if (api.prepare_v2(db, "SELECT title,body,updated_at,body_format,images FROM notes WHERE id=?1;", -1, &stmt,
                       nullptr) == 0 &&
        stmt != nullptr) {
        api.bind_int64(stmt, 1, row.id);
        if (api.step(stmt) == 100) {
            match = columnText16(stmt, 0) == row.title && columnText16(stmt, 1) == row.body &&
                    api.column_int64(stmt, 2) == row.updatedAt && columnText16(stmt, 3) == row.bodyFormat &&
                    columnText16(stmt, 4) == row.images;
        }
        api.finalize(stmt);
    }
    return match;
}

bool idExists(void* db, const char* table, long long id)
{
    SqliteApi& api = sqliteApi();
    const std::string sql = std::string("SELECT 1 FROM ") + table + " WHERE id=?1;";
    void* stmt = nullptr;
    bool exists = false;
    if (api.prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) == 0 && stmt != nullptr) {
        api.bind_int64(stmt, 1, id);
        exists = api.step(stmt) == 100;
        api.finalize(stmt);
    }
    return exists;
}

long long maxId(void* db, const char* table)
{
    SqliteApi& api = sqliteApi();
    const std::string sql = std::string("SELECT COALESCE(MAX(id),0) FROM ") + table + ";";
    void* stmt = nullptr;
    long long id = 0;
    if (api.prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) == 0 && stmt != nullptr) {
        if (api.step(stmt) == 100) {
            id = api.column_int64(stmt, 0);
        }
        api.finalize(stmt);
    }
    return id;
}

bool insertTodo(void* db, const TodoRow& row, long long id)
{
    SqliteApi& api = sqliteApi();
    void* stmt = nullptr;
    const char* sql = "INSERT INTO todos(id,title,detail,done,important,due_date,repeat_rule,reminder,list_name,"
                      "created_at,completed_at,deleted_at,reminded_for,subtasks,tags) "
                      "VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,?15);";
    if (api.prepare_v2(db, sql, -1, &stmt, nullptr) != 0 || stmt == nullptr) {
        return false;
    }
    api.bind_int64(stmt, 1, id);
    bindText16(stmt, 2, row.title);
    bindText16(stmt, 3, row.detail);
    api.bind_int(stmt, 4, row.done);
    api.bind_int(stmt, 5, row.important);
    api.bind_int(stmt, 6, row.dueDate);
    api.bind_int(stmt, 7, row.repeat);
    bindText16(stmt, 8, row.reminder);
    bindText16(stmt, 9, row.listName);
    api.bind_int64(stmt, 10, row.createdAt);
    api.bind_int64(stmt, 11, row.completedAt);
    api.bind_int64(stmt, 12, row.deletedAt);
    bindText16(stmt, 13, row.remindedFor);
    bindText16(stmt, 14, row.subtasks);
    bindText16(stmt, 15, row.tags);
    const bool ok = api.step(stmt) == 101;
    api.finalize(stmt);
    return ok;
}

bool insertNote(void* db, const NoteRow& row, long long id)
{
    SqliteApi& api = sqliteApi();
    void* stmt = nullptr;
    const char* sql = "INSERT INTO notes(id,title,body,color,pinned,reminder_date,reminder,created_at,updated_at,"
                      "deleted_at,reminded_for,sticky,sticky_x,sticky_y,sticky_collapsed,sticky_sleep,"
                      "body_format,images) VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,?15,?16,?17,?18);";
    if (api.prepare_v2(db, sql, -1, &stmt, nullptr) != 0 || stmt == nullptr) {
        return false;
    }
    api.bind_int64(stmt, 1, id);
    bindText16(stmt, 2, row.title);
    bindText16(stmt, 3, row.body);
    api.bind_int(stmt, 4, row.color);
    api.bind_int(stmt, 5, row.pinned);
    api.bind_int(stmt, 6, row.reminderDate);
    bindText16(stmt, 7, row.reminder);
    api.bind_int64(stmt, 8, row.createdAt);
    api.bind_int64(stmt, 9, row.updatedAt);
    api.bind_int64(stmt, 10, row.deletedAt);
    bindText16(stmt, 11, row.remindedFor);
    api.bind_int(stmt, 12, row.sticky);
    api.bind_int(stmt, 13, row.stickyX);
    api.bind_int(stmt, 14, row.stickyY);
    api.bind_int(stmt, 15, row.stickyCollapsed);
    api.bind_int(stmt, 16, row.stickySleep);
    bindText16(stmt, 17, row.bodyFormat);
    bindText16(stmt, 18, row.images);
    const bool ok = api.step(stmt) == 101;
    api.finalize(stmt);
    return ok;
}

bool mergeDatabase(const std::wstring& targetPath, const std::wstring& sourcePath)
{
    SqliteApi& api = sqliteApi();
    if (!api.load()) {
        return false;
    }
    void* target = openDatabase(targetPath, 0x2 | 0x4 | 0x10000);
    if (target == nullptr) {
        return false;
    }
    ensureTargetSchema(target);
    void* source = openDatabase(sourcePath, 0x2 | 0x10000);
    if (source == nullptr) {
        api.close_v2(target);
        return false;
    }
    // The source is a staging copy, so upgrading its schema is safe and lets older
    // standalone databases (without rich-text/image columns) be read uniformly.
    ensureTargetSchema(source);
    std::vector<std::pair<std::wstring, std::wstring>> settings;
    std::vector<TodoRow> todos;
    std::vector<NoteRow> notes;
    readSettings(source, settings);
    readTodos(source, todos);
    readNotes(source, notes);
    api.close_v2(source);

    bool ok = execSql(target, "BEGIN IMMEDIATE;");
    if (ok) {
        for (const auto& entry : settings) {
            void* stmt = nullptr;
            if (api.prepare_v2(target, "INSERT OR IGNORE INTO settings(key,value) VALUES(?1,?2);", -1, &stmt, nullptr) !=
                    0 ||
                stmt == nullptr) {
                ok = false;
                break;
            }
            bindText16(stmt, 1, entry.first);
            bindText16(stmt, 2, entry.second);
            ok = api.step(stmt) == 101;
            api.finalize(stmt);
            if (!ok) {
                break;
            }
        }
    }
    long long todoMax = maxId(target, "todos");
    long long noteMax = maxId(target, "notes");
    for (const TodoRow& row : todos) {
        if (!ok) {
            break;
        }
        long long targetId = row.id;
        if (idExists(target, "todos", row.id)) {
            if (existingTodoMatches(target, row)) {
                continue;
            }
            targetId = ++todoMax;
        } else {
            todoMax = std::max(todoMax, row.id);
        }
        ok = insertTodo(target, row, targetId);
    }
    for (const NoteRow& row : notes) {
        if (!ok) {
            break;
        }
        long long targetId = row.id;
        if (idExists(target, "notes", row.id)) {
            if (existingNoteMatches(target, row)) {
                continue;
            }
            targetId = ++noteMax;
        } else {
            noteMax = std::max(noteMax, row.id);
        }
        ok = insertNote(target, row, targetId);
    }
    if (ok) {
        ok = execSql(target, "COMMIT;");
    }
    if (!ok) {
        execSql(target, "ROLLBACK;");
    }
    api.close_v2(target);
    return ok;
}

bool removeDirectoryRecursive(const std::wstring& path)
{
    if (path.empty()) {
        return true;
    }
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        return true;
    }
    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        return DeleteFileW(path.c_str()) != 0;
    }
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW((path + L"\\*").c_str(), &data);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring name = data.cFileName;
            if (name == L"." || name == L"..") {
                continue;
            }
            removeDirectoryRecursive(path + L"\\" + name);
        } while (FindNextFileW(find, &data));
        FindClose(find);
    }
    return RemoveDirectoryW(path.c_str()) != 0;
}

bool ensureDirectory(const std::wstring& path)
{
    if (path.empty()) {
        return false;
    }
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return true;
    }
    if (CreateDirectoryW(path.c_str(), nullptr) != 0 || GetLastError() == ERROR_ALREADY_EXISTS) {
        return true;
    }
    const std::size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos || slash == 0) {
        return false;
    }
    if (!ensureDirectory(path.substr(0, slash))) {
        return false;
    }
    return CreateDirectoryW(path.c_str(), nullptr) != 0 || GetLastError() == ERROR_ALREADY_EXISTS;
}

bool copyFileSimple(const std::wstring& from, const std::wstring& to)
{
    return CopyFileW(from.c_str(), to.c_str(), FALSE) != 0;
}

bool copyDirectory(const std::wstring& from, const std::wstring& to)
{
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW((from + L"\\*").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) {
        return false;
    }
    ensureDirectory(to);
    bool ok = true;
    do {
        const std::wstring name = data.cFileName;
        if (name == L"." || name == L"..") {
            continue;
        }
        const std::wstring src = from + L"\\" + name;
        const std::wstring dst = to + L"\\" + name;
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            ok = copyDirectory(src, dst) && ok;
        } else {
            ok = copyFileSimple(src, dst) && ok;
        }
    } while (FindNextFileW(find, &data));
    FindClose(find);
    return ok;
}

bool equalsIgnoreCase(const std::wstring& a, const std::wstring& b)
{
    return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) ==
           CSTR_EQUAL;
}

void stopProcessesByName(const std::wstring& exeName)
{
    const DWORD current = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snap, &entry)) {
        do {
            if (entry.th32ProcessID == current) {
                continue;
            }
            if (!equalsIgnoreCase(entry.szExeFile, exeName)) {
                continue;
            }
            HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, entry.th32ProcessID);
            if (process != nullptr) {
                TerminateProcess(process, 0);
                WaitForSingleObject(process, 2000);
                CloseHandle(process);
            }
        } while (Process32NextW(snap, &entry));
    }
    CloseHandle(snap);
}

std::wstring trimTrailingSlash(std::wstring path)
{
    while (path.size() > 1 && (path.back() == L'\\' || path.back() == L'/')) {
        path.pop_back();
    }
    return path;
}

struct MsiApi {
    HMODULE module = nullptr;
    int(WINAPI* queryProductState)(LPCWSTR) = nullptr;
    UINT(WINAPI* getProductInfo)(LPCWSTR, LPCWSTR, LPWSTR, DWORD*) = nullptr;
    UINT(WINAPI* enumRelatedProducts)(LPCWSTR, DWORD, DWORD, LPWSTR) = nullptr;

    bool load()
    {
        if (module != nullptr) {
            return queryProductState != nullptr && getProductInfo != nullptr && enumRelatedProducts != nullptr;
        }
        module = LoadLibraryW(L"msi.dll");
        if (module == nullptr) {
            return false;
        }
        queryProductState = reinterpret_cast<int(WINAPI*)(LPCWSTR)>(
            reinterpret_cast<void*>(GetProcAddress(module, "MsiQueryProductStateW")));
        getProductInfo = reinterpret_cast<UINT(WINAPI*)(LPCWSTR, LPCWSTR, LPWSTR, DWORD*)>(
            reinterpret_cast<void*>(GetProcAddress(module, "MsiGetProductInfoW")));
        enumRelatedProducts = reinterpret_cast<UINT(WINAPI*)(LPCWSTR, DWORD, DWORD, LPWSTR)>(
            reinterpret_cast<void*>(GetProcAddress(module, "MsiEnumRelatedProductsW")));
        return queryProductState != nullptr && getProductInfo != nullptr && enumRelatedProducts != nullptr;
    }
};

MsiApi& msiApi()
{
    static MsiApi api;
    return api;
}

bool queryRegistryProductLocation(const std::wstring& productCode, std::wstring& location)
{
    struct Entry {
        HKEY root;
        const wchar_t* path;
        REGSAM access;
    };
    const Entry entries[] = {
        { HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall", KEY_READ },
        { HKEY_LOCAL_MACHINE, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
          KEY_READ | KEY_WOW64_64KEY },
        { HKEY_LOCAL_MACHINE, L"Software\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall", KEY_READ },
    };
    for (const Entry& entry : entries) {
        HKEY uninstall = nullptr;
        if (RegOpenKeyExW(entry.root, entry.path, 0, entry.access, &uninstall) != ERROR_SUCCESS) {
            continue;
        }
        HKEY sub = nullptr;
        const LONG openResult = RegOpenKeyExW(uninstall, productCode.c_str(), 0, entry.access, &sub);
        RegCloseKey(uninstall);
        if (openResult != ERROR_SUCCESS) {
            continue;
        }
        wchar_t value[512]{};
        DWORD type = 0;
        DWORD bytes = sizeof(value);
        const bool found = RegQueryValueExW(sub, L"DisplayName", nullptr, &type, reinterpret_cast<LPBYTE>(value),
                                            &bytes) == ERROR_SUCCESS &&
                           type == REG_SZ;
        if (found) {
            wchar_t loc[1024]{};
            DWORD locType = 0;
            DWORD locBytes = sizeof(loc);
            if (RegQueryValueExW(sub, L"InstallLocation", nullptr, &locType, reinterpret_cast<LPBYTE>(loc),
                                 &locBytes) == ERROR_SUCCESS &&
                locType == REG_SZ) {
                location = loc;
            }
        }
        RegCloseKey(sub);
        if (found) {
            return true;
        }
    }
    return false;
}

struct InstalledProduct {
    std::wstring productCode;
    std::wstring location;
};

bool queryInstalledProduct(const std::wstring& productCode, std::wstring& location)
{
    MsiApi& api = msiApi();
    if (!api.load()) {
        return queryRegistryProductLocation(productCode, location);
    }
    // INSTALLSTATE_DEFAULT == 5; other states (absent / advertised / unknown) are not installed.
    if (api.queryProductState(productCode.c_str()) != 5) {
        return false;
    }
    wchar_t buffer[1024]{};
    DWORD length = static_cast<DWORD>(std::size(buffer));
    if (api.getProductInfo(productCode.c_str(), L"InstallLocation", buffer, &length) == ERROR_SUCCESS) {
        location = buffer;
    }
    return true;
}

// Enumerate every installed product version sharing an UpgradeCode. This works for
// legacy builds (ProductCode keyed by product only) and versioned releases alike.
std::vector<InstalledProduct> listInstalledByUpgradeCode(const wchar_t* upgradeCode)
{
    std::vector<InstalledProduct> out;
    MsiApi& api = msiApi();
    if (!api.load() || upgradeCode == nullptr) {
        return out;
    }
    for (DWORD index = 0; index < 32; ++index) {
        wchar_t productCode[64]{};
        const UINT rc = api.enumRelatedProducts(upgradeCode, 0, index, productCode);
        if (rc != ERROR_SUCCESS) {
            break;
        }
        std::wstring location;
        if (queryInstalledProduct(productCode, location)) {
            out.push_back(InstalledProduct{ productCode, location });
        }
    }
    return out;
}

bool uninstallProduct(const std::wstring& productCode)
{
    wchar_t systemDir[MAX_PATH]{};
    const UINT length = GetSystemDirectoryW(systemDir, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return false;
    }
    const std::wstring msiexec = std::wstring(systemDir) + L"\\msiexec.exe";
    std::wstring command = L"\"" + msiexec + L"\" /x \"" + productCode + L"\" /qn /norestart";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back(L'\0');
    if (!CreateProcessW(nullptr, mutableCommand.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si,
                        &pi)) {
        return false;
    }
    WaitForSingleObject(pi.hProcess, 60000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return exitCode == 0 || exitCode == 1605 || exitCode == 3010;
}

bool migrateInstalledProduct(const std::wstring& rootDir, const std::wstring& targetDb, const ProductEntry& product,
                             const std::wstring& productCode, std::wstring installDir)
{
    installDir = trimTrailingSlash(installDir);
    if (installDir.empty()) {
        installDir = trimTrailingSlash(rootDir + L"\\" + product.folder);
    }
    const std::wstring sourceDb = installDir + L"\\qingya.db";
    const DWORD dbAttrs = GetFileAttributesW(sourceDb.c_str());
    const bool hasDatabase = dbAttrs != INVALID_FILE_ATTRIBUTES && (dbAttrs & FILE_ATTRIBUTE_DIRECTORY) == 0;

    std::wstring staging;
    if (hasDatabase) {
        wchar_t tempBuffer[MAX_PATH * 2]{};
        const DWORD tempLength = GetTempPathW(static_cast<DWORD>(std::size(tempBuffer)), tempBuffer);
        if (tempLength == 0 || tempLength >= std::size(tempBuffer)) {
            return false;
        }
        staging = std::wstring(tempBuffer) + L"qingya\\migration\\" + product.folder;
        removeDirectoryRecursive(staging);
        if (!ensureDirectory(staging)) {
            return false;
        }
        stopProcessesByName(product.exeName);
        Sleep(150);
        const std::wstring stagedDb = staging + L"\\qingya.db";
        if (!copyFileSimple(sourceDb, stagedDb)) {
            return false;
        }
        for (const wchar_t* suffix : { L"-wal", L"-shm" }) {
            const std::wstring from = sourceDb + suffix;
            if (GetFileAttributesW(from.c_str()) != INVALID_FILE_ATTRIBUTES) {
                copyFileSimple(from, stagedDb + suffix);
            }
        }
        const std::wstring sourceAssets = installDir + L"\\assets";
        const DWORD assetAttrs = GetFileAttributesW(sourceAssets.c_str());
        if (assetAttrs != INVALID_FILE_ATTRIBUTES && (assetAttrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            copyDirectory(sourceAssets, staging + L"\\assets");
        }
        if (!mergeDatabase(targetDb, stagedDb)) {
            return false; // keep staging for retry/inspection
        }
        const std::wstring stagedAssets = staging + L"\\assets";
        const DWORD stagedAssetAttrs = GetFileAttributesW(stagedAssets.c_str());
        if (stagedAssetAttrs != INVALID_FILE_ATTRIBUTES && (stagedAssetAttrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            const std::size_t dbSlash = targetDb.find_last_of(L"\\/");
            const std::wstring targetDir = dbSlash == std::wstring::npos ? std::wstring() : targetDb.substr(0, dbSlash);
            if (targetDir.empty() || !copyDirectory(stagedAssets, targetDir + L"\\assets")) {
                return false; // keep staging so image assets can be copied on retry
            }
        }
    } else {
        stopProcessesByName(product.exeName);
        Sleep(150);
    }

    // Uninstall the standalone product even when it has no database yet: installing the
    // desktop assistant replaces it in the suite, so it must not stay registered twice.
    if (!uninstallProduct(productCode)) {
        return false; // keep staging until uninstall succeeds on next launch
    }
    // Standalone runtime data (qingya.db) is not tracked by the MSI File table, so
    // uninstalling the MSI leaves it behind. The data is already merged and staged
    // (when present); remove the old product directory so no stale copy remains.
    removeDirectoryRecursive(installDir);
    if (!staging.empty()) {
        removeDirectoryRecursive(staging);
    }
    return true;
}

bool migrateProduct(const std::wstring& rootDir, const std::wstring& targetDb, const ProductEntry& product)
{
    bool allOk = true;
    for (const InstalledProduct& installed : listInstalledByUpgradeCode(product.upgradeCode)) {
        if (!migrateInstalledProduct(rootDir, targetDb, product, installed.productCode, installed.location)) {
            allOk = false;
        }
    }
    return allOk;
}

} // namespace

void SuiteMigrator::runOnce()
{
    wchar_t exe[MAX_PATH * 2]{};
    const DWORD length = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
    if (length == 0 || length >= std::size(exe)) {
        return;
    }
    std::wstring exePath(exe, length);
    const std::size_t exeSlash = exePath.find_last_of(L"\\/");
    if (exeSlash == std::wstring::npos) {
        return;
    }
    const std::wstring exeDir = exePath.substr(0, exeSlash);
    const std::size_t rootSlash = exeDir.find_last_of(L"\\/");
    if (rootSlash == std::wstring::npos) {
        return;
    }
    const std::wstring rootDir = exeDir.substr(0, rootSlash);
    // Only run from the copy registered by the desktop assistant MSI; development
    // build directories have no matching Windows Installer product registration.
    bool installedHere = false;
    for (const InstalledProduct& installed : listInstalledByUpgradeCode(kDesktopUpgradeCode)) {
        const std::wstring installedDir = trimTrailingSlash(installed.location);
        if (installedDir.empty() || equalsIgnoreCase(installedDir, trimTrailingSlash(exeDir))) {
            installedHere = true;
            break;
        }
    }
    if (!installedHere) {
        return;
    }
    const std::wstring targetDb = exeDir + L"\\qingya.db";
    for (const ProductEntry& product : kProducts) {
        migrateProduct(rootDir, targetDb, product);
    }
}

} // namespace app