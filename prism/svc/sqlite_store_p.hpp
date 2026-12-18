#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace prism::svc {

class SqliteDriver;

class SqliteStatement {
public:
    SqliteStatement() noexcept = default;
    SqliteStatement(const SqliteDriver *driver, void *stmt) noexcept;
    ~SqliteStatement() noexcept;

    SqliteStatement(const SqliteStatement &) = delete;
    SqliteStatement &operator=(const SqliteStatement &) = delete;

    SqliteStatement(SqliteStatement &&other) noexcept;
    SqliteStatement &operator=(SqliteStatement &&other) noexcept;

    explicit operator bool() const noexcept
    {
        return stmt_ != nullptr;
    }

    bool BindText(int index, std::string_view text) noexcept;
    bool BindInt64(int index, std::int64_t value) noexcept;

    // Returns 1 on row available (SQLITE_ROW), 0 on done (SQLITE_DONE), -1 on error.
    int Step() noexcept;
    bool Reset() noexcept;

    std::string ColumnText(int col) const;
    std::int64_t ColumnInt64(int col) const noexcept;

private:
    void Finalize() noexcept;

    const SqliteDriver *driver_{nullptr};
    void *stmt_{nullptr};
};

class SqliteDatabase {
public:
    SqliteDatabase();
    ~SqliteDatabase() noexcept;

    SqliteDatabase(const SqliteDatabase &) = delete;
    SqliteDatabase &operator=(const SqliteDatabase &) = delete;

    bool Open(const std::filesystem::path &path, std::string *error = nullptr);
    void Close() noexcept;

    bool IsOpen() const noexcept
    {
        return db_ != nullptr;
    }

    bool Execute(std::string_view sql, std::string *error = nullptr);
    SqliteStatement Prepare(std::string_view sql, std::string *error = nullptr);
    int Changes() const noexcept;
    std::string LastError() const;

private:
    const SqliteDriver *driver_{nullptr};
    void *db_{nullptr};
};

} // namespace prism::svc
