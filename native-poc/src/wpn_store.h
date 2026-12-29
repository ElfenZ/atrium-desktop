// Synthetic stand-in for the part of WpnUserService the listener reads: a real SQLite file with the
// notification table the production reader queries, kept in WAL mode with a live writer connection
// so wpndatabase.db-wal and wpndatabase.db-shm exist exactly as the production watcher expects.
// No real Windows notification is read or written; the rows are made up by the tests.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct sqlite3;

namespace poc {

struct SyntheticToast {
    uint32_t id = 0;
    std::wstring text;
    std::wstring appId; // AUMID-equivalent, used by the source-filter checks
    std::wstring app;   // sender display name
    std::wstring type = L"toast";
};

class SyntheticWpnStore {
public:
    SyntheticWpnStore() = default;
    ~SyntheticWpnStore();
    SyntheticWpnStore(const SyntheticWpnStore&) = delete;
    SyntheticWpnStore& operator=(const SyntheticWpnStore&) = delete;

    bool Open(const std::wstring& directory);
    void Close();

    // A toast arrives in the store (a commit goes through the WAL).
    bool Insert(const SyntheticToast& toast);
    // The sender updates its toast in place: same Id, new text.
    bool UpdateText(uint32_t id, const std::wstring& text);
    bool Checkpoint();
    // Escape hatch for the tests' DELETE statements.
    bool Exec(const char* sql);

    std::wstring DbPath() const;
    std::wstring ShmPath() const;
    std::wstring WalPath() const;

    // Reader side: the rows as the listener would enumerate them, oldest id first.
    std::vector<SyntheticToast> ReadAll() const;

    // A store whose schema does not match the production query (for the "schema differs" path).
    static bool WriteForeignSchema(const std::wstring& dbPath);

private:
    sqlite3* db_ = nullptr;
    std::wstring dir_;
};

} // namespace poc
