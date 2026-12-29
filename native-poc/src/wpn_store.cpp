#include "wpn_store.h"

#include "harness.h"

#include <windows.h>

#include <winsqlite/winsqlite3.h>

#include <filesystem>
#include <string>

namespace poc {

namespace {

std::string Utf8(const std::wstring& text)
{
    if (text.empty())
        return {};
    const int need = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size_t(need > 0 ? need : 0), '\0');
    if (need > 0)
        WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), out.data(), need, nullptr, nullptr);
    return out;
}

std::wstring Wide(const std::string& utf8)
{
    if (utf8.empty())
        return {};
    const int need = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0);
    std::wstring out(size_t(need > 0 ? need : 0), L'\0');
    if (need > 0)
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), out.data(), need);
    return out;
}

// The fake sender's identity, stored on the payload's <toast> element (see Insert).
std::wstring Attribute(const std::wstring& payload, const std::wstring& name)
{
    const std::wstring key = name + L"=\"";
    const size_t at = payload.find(key);
    if (at == std::wstring::npos)
        return {};
    const size_t start = at + key.size();
    const size_t end = payload.find(L'"', start);
    return end == std::wstring::npos ? std::wstring{} : payload.substr(start, end - start);
}

std::wstring TextOf(const std::wstring& payload)
{
    const size_t open = payload.find(L"<text>");
    const size_t close = payload.find(L"</text>", open == std::wstring::npos ? 0 : open);
    return open == std::wstring::npos || close == std::wstring::npos ? std::wstring{} : payload.substr(open + 6, close - open - 6);
}

// The notification table's shape as the production reader queries it
// (shell/notification_listener.cpp: SELECT Id, [Order], DataVersion, ArrivalTime, Payload FROM Notification
// WHERE Type LIKE 'toast%' ORDER BY Id).
constexpr const char* kSchema = "CREATE TABLE IF NOT EXISTS Notification ("
                                 "Id INTEGER PRIMARY KEY, "
                                 "[Order] INTEGER NOT NULL DEFAULT 0, "
                                 "DataVersion INTEGER NOT NULL DEFAULT 1, "
                                 "ArrivalTime INTEGER NOT NULL DEFAULT 0, "
                                 "Payload BLOB, "
                                 "Type TEXT NOT NULL DEFAULT 'toast');";

} // namespace

SyntheticWpnStore::~SyntheticWpnStore() { Close(); }

std::wstring SyntheticWpnStore::DbPath() const { return dir_.empty() ? std::wstring{} : dir_ + L"\\wpndatabase.db"; }
std::wstring SyntheticWpnStore::ShmPath() const { return dir_.empty() ? std::wstring{} : dir_ + L"\\wpndatabase.db-shm"; }
std::wstring SyntheticWpnStore::WalPath() const { return dir_.empty() ? std::wstring{} : dir_ + L"\\wpndatabase.db-wal"; }

bool SyntheticWpnStore::Open(const std::wstring& directory)
{
    Close();
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(directory), ec);
    dir_ = directory;
    const std::string path = Utf8(DbPath());
    if (sqlite3_open_v2(path.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK) {
        Close();
        return false;
    }
    sqlite3_busy_timeout(db_, 2000);
    // The real service keeps the store in WAL mode with its own connection open, so -wal and -shm
    // exist for as long as it runs; the tests read those files the same way.
    if (!Exec("PRAGMA journal_mode=WAL;") || !Exec("PRAGMA synchronous=NORMAL;") || !Exec(kSchema))
        return false;
    return true;
}

void SyntheticWpnStore::Close()
{
    if (db_) {
        sqlite3_close_v2(db_);
        db_ = nullptr;
    }
}

bool SyntheticWpnStore::Exec(const char* sql) { return sqlite3_exec(db_, sql, nullptr, nullptr, nullptr) == SQLITE_OK; }

bool SyntheticWpnStore::Insert(const SyntheticToast& toast)
{
    if (!db_)
        return false;
    // The listener takes the sender's identity from AppInfo (WinRT), which a bare SQLite row cannot
    // carry; the fake service keeps it as attributes on the payload so ReadAll can hand back the same
    // (id, text, appId, app) tuple PollOnce works with.
    const std::string payload = Utf8(L"<toast app=\"" + toast.app + L"\" aumid=\"" + toast.appId + L"\"><visual><binding template=\"ToastGeneric\"><text>" +
                                     toast.text + L"</text></binding></visual></toast>");
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "INSERT OR REPLACE INTO Notification (Id, [Order], DataVersion, ArrivalTime, Payload, Type) VALUES (?, ?, 1, ?, ?, ?);",
                           -1, &stmt, nullptr) != SQLITE_OK)
        return false;
    const std::string type = Utf8(toast.type);
    sqlite3_bind_int64(stmt, 1, sqlite3_int64(toast.id));
    sqlite3_bind_int64(stmt, 2, sqlite3_int64(toast.id));
    sqlite3_bind_int64(stmt, 3, sqlite3_int64(GetTickCount64()));
    sqlite3_bind_blob(stmt, 4, payload.data(), int(payload.size()), SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, type.c_str(), -1, SQLITE_TRANSIENT);
    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool SyntheticWpnStore::UpdateText(uint32_t id, const std::wstring& text)
{
    if (!db_)
        return false;
    // The sender updates its toast in place: keep the sender attributes, replace the text.
    std::wstring app, appId;
    {
        sqlite3_stmt* read = nullptr;
        if (sqlite3_prepare_v2(db_, "SELECT Payload FROM Notification WHERE Id = ?;", -1, &read, nullptr) != SQLITE_OK)
            return false;
        sqlite3_bind_int64(read, 1, sqlite3_int64(id));
        if (sqlite3_step(read) == SQLITE_ROW) {
            const auto* blob = static_cast<const char*>(sqlite3_column_blob(read, 0));
            const int bytes = sqlite3_column_bytes(read, 0);
            const std::wstring payload = Wide(std::string(blob ? blob : "", size_t(bytes > 0 ? bytes : 0)));
            app = Attribute(payload, L"app");
            appId = Attribute(payload, L"aumid");
        }
        sqlite3_finalize(read);
        if (app.empty() && appId.empty())
            return false;
    }
    const std::string payload = Utf8(L"<toast app=\"" + app + L"\" aumid=\"" + appId +
                                     L"\"><visual><binding template=\"ToastGeneric\"><text>" + text + L"</text></binding></visual></toast>");
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE Notification SET Payload = ?, DataVersion = DataVersion + 1 WHERE Id = ?;", -1, &stmt, nullptr) != SQLITE_OK)
        return false;
    sqlite3_bind_blob(stmt, 1, payload.data(), int(payload.size()), SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 2, sqlite3_int64(id));
    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool SyntheticWpnStore::Checkpoint() { return db_ && Exec("PRAGMA wal_checkpoint(PASSIVE);"); }

std::vector<SyntheticToast> SyntheticWpnStore::ReadAll() const
{
    std::vector<SyntheticToast> out;
    if (!db_)
        return out;
    sqlite3* reader = nullptr;
    const std::string path = Utf8(DbPath());
    if (sqlite3_open_v2(path.c_str(), &reader, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        if (reader)
            sqlite3_close_v2(reader);
        return out;
    }
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(reader, "SELECT Id, Payload FROM Notification WHERE Type LIKE 'toast%' ORDER BY Id;", -1, &stmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            SyntheticToast t;
            t.id = uint32_t(sqlite3_column_int64(stmt, 0));
            const auto* blob = static_cast<const char*>(sqlite3_column_blob(stmt, 1));
            const int bytes = sqlite3_column_bytes(stmt, 1);
            const std::wstring payload = Wide(std::string(blob ? blob : "", size_t(bytes > 0 ? bytes : 0)));
            t.text = TextOf(payload);
            t.app = Attribute(payload, L"app");
            t.appId = Attribute(payload, L"aumid");
            out.push_back(std::move(t));
        }
    }
    sqlite3_finalize(stmt);
    sqlite3_close_v2(reader);
    return out;
}

bool SyntheticWpnStore::WriteForeignSchema(const std::wstring& dbPath)
{
    sqlite3* db = nullptr;
    const std::string path = Utf8(dbPath);
    if (sqlite3_open_v2(path.c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK) {
        if (db)
            sqlite3_close_v2(db);
        return false;
    }
    const bool ok = sqlite3_exec(db, "CREATE TABLE IF NOT EXISTS SomethingElse (Id INTEGER PRIMARY KEY);", nullptr, nullptr, nullptr) == SQLITE_OK;
    sqlite3_close_v2(db);
    return ok;
}

} // namespace poc
