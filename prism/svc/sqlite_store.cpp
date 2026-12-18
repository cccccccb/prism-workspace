#include "sqlite_store_p.hpp"

#include <array>
#include <cstddef>
#include <dlfcn.h>

namespace prism::svc {

namespace {

#define PRISM_SQLITE_SONAME "libsqlite3.so.0"

constexpr int kSqliteOk = 0;
constexpr int kSqliteRow = 100;
constexpr int kSqliteDone = 101;
constexpr int kSqliteOpenReadWrite = 0x00000002;
constexpr int kSqliteOpenCreate = 0x00000004;
constexpr int kSqliteOpenFullMutex = 0x00010000;

using SqliteDestructor = void (*)(void *);

static SqliteDestructor TransientDestructor() noexcept
{
    return reinterpret_cast<SqliteDestructor>(-1);
}

} // namespace

class SqliteDriver {
public:
    using OpenV2Fn = int (*)(const char *, void **, int, const char *);
    using CloseV2Fn = int (*)(void *);
    using ExecFn = int (*)(void *, const char *, int (*)(void *, int, char **, char **), void *,
                           char **);
    using PrepareV2Fn = int (*)(void *, const char *, int, void **, const char **);
    using StepFn = int (*)(void *);
    using FinalizeFn = int (*)(void *);
    using ResetFn = int (*)(void *);
    using BindTextFn = int (*)(void *, int, const char *, int, SqliteDestructor);
    using BindInt64Fn = int (*)(void *, int, std::int64_t);
    using ColumnTextFn = const unsigned char *(*)(void *, int);
    using ColumnBytesFn = int (*)(void *, int);
    using ColumnInt64Fn = std::int64_t (*)(void *, int);
    using ErrMsgFn = const char *(*)(void *);
    using BusyTimeoutFn = int (*)(void *, int);
    using ChangesFn = int (*)(void *);

    OpenV2Fn open_v2{nullptr};
    CloseV2Fn close_v2{nullptr};
    ExecFn exec{nullptr};
    PrepareV2Fn prepare_v2{nullptr};
    StepFn step{nullptr};
    FinalizeFn finalize{nullptr};
    ResetFn reset{nullptr};
    BindTextFn bind_text{nullptr};
    BindInt64Fn bind_int64{nullptr};
    ColumnTextFn column_text{nullptr};
    ColumnBytesFn column_bytes{nullptr};
    ColumnInt64Fn column_int64{nullptr};
    ErrMsgFn errmsg{nullptr};
    BusyTimeoutFn busy_timeout{nullptr};
    ChangesFn changes{nullptr};

    static const SqliteDriver *Instance()
    {
        static const SqliteDriver driver;
        return driver.loaded_ ? &driver : nullptr;
    }

private:
    template <typename FnPtr> bool Resolve(const char *name, FnPtr &out) noexcept
    {
        void *sym = ::dlsym(handle_, name);
        if (!sym) {
            return false;
        }
        out = reinterpret_cast<FnPtr>(sym);
        return true;
    }

    SqliteDriver()
    {
        handle_ = ::dlopen(PRISM_SQLITE_SONAME, RTLD_LAZY | RTLD_LOCAL);
        if (!handle_) {
            return;
        }

        loaded_ =
            Resolve("sqlite3_open_v2", open_v2) && Resolve("sqlite3_close_v2", close_v2) &&
            Resolve("sqlite3_exec", exec) && Resolve("sqlite3_prepare_v2", prepare_v2) &&
            Resolve("sqlite3_step", step) && Resolve("sqlite3_finalize", finalize) &&
            Resolve("sqlite3_reset", reset) && Resolve("sqlite3_bind_text", bind_text) &&
            Resolve("sqlite3_bind_int64", bind_int64) &&
            Resolve("sqlite3_column_text", column_text) &&
            Resolve("sqlite3_column_bytes", column_bytes) &&
            Resolve("sqlite3_column_int64", column_int64) && Resolve("sqlite3_errmsg", errmsg) &&
            Resolve("sqlite3_busy_timeout", busy_timeout) && Resolve("sqlite3_changes", changes);
    }

    ~SqliteDriver()
    {
        if (handle_) {
            ::dlclose(handle_);
        }
    }

    void *handle_{nullptr};
    bool loaded_{false};
};

SqliteStatement::SqliteStatement(const SqliteDriver *driver, void *stmt) noexcept
    : driver_(driver), stmt_(stmt)
{
}

SqliteStatement::~SqliteStatement() noexcept
{
    Finalize();
}

SqliteStatement::SqliteStatement(SqliteStatement &&other) noexcept
    : driver_(other.driver_), stmt_(other.stmt_)
{
    other.driver_ = nullptr;
    other.stmt_ = nullptr;
}

SqliteStatement &SqliteStatement::operator=(SqliteStatement &&other) noexcept
{
    if (this != &other) {
        Finalize();
        driver_ = other.driver_;
        stmt_ = other.stmt_;
        other.driver_ = nullptr;
        other.stmt_ = nullptr;
    }
    return *this;
}

void SqliteStatement::Finalize() noexcept
{
    if (driver_ && stmt_) {
        driver_->finalize(stmt_);
    }
    stmt_ = nullptr;
}

bool SqliteStatement::BindText(int index, std::string_view text) noexcept
{
    if (!driver_ || !stmt_) {
        return false;
    }
    return driver_->bind_text(stmt_, index, text.data(), static_cast<int>(text.size()),
                              TransientDestructor()) == kSqliteOk;
}

bool SqliteStatement::BindInt64(int index, std::int64_t value) noexcept
{
    if (!driver_ || !stmt_) {
        return false;
    }
    return driver_->bind_int64(stmt_, index, value) == kSqliteOk;
}

int SqliteStatement::Step() noexcept
{
    if (!driver_ || !stmt_) {
        return -1;
    }

    const int rc = driver_->step(stmt_);
    if (rc == kSqliteRow) {
        return 1;
    }

    if (rc == kSqliteDone) {
        return 0;
    }

    return -1;
}

bool SqliteStatement::Reset() noexcept
{
    if (!driver_ || !stmt_) {
        return false;
    }
    return driver_->reset(stmt_) == kSqliteOk;
}

std::string SqliteStatement::ColumnText(int col) const
{
    if (!driver_ || !stmt_) {
        return {};
    }

    const unsigned char *ptr = driver_->column_text(stmt_, col);
    const int bytes = driver_->column_bytes(stmt_, col);
    if (!ptr || bytes <= 0) {
        return {};
    }

    return std::string(reinterpret_cast<const char *>(ptr), static_cast<std::size_t>(bytes));
}

std::int64_t SqliteStatement::ColumnInt64(int col) const noexcept
{
    if (!driver_ || !stmt_) {
        return 0;
    }
    return driver_->column_int64(stmt_, col);
}

SqliteDatabase::SqliteDatabase() = default;

SqliteDatabase::~SqliteDatabase() noexcept
{
    Close();
}

bool SqliteDatabase::Open(const std::filesystem::path &path, std::string *error)
{
    Close();

    driver_ = SqliteDriver::Instance();
    if (!driver_) {
        if (error) {
            *error = "Failed to load system libsqlite3.so.0";
        }
        return false;
    }

    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }

    const int flags = kSqliteOpenReadWrite | kSqliteOpenCreate | kSqliteOpenFullMutex;
    if (driver_->open_v2(path.c_str(), &db_, flags, nullptr) != kSqliteOk) {
        if (error) {
            *error = db_ ? LastError() : "sqlite3_open_v2 failed";
        }
        Close();
        return false;
    }

    driver_->busy_timeout(db_, 3000);

    static constexpr std::array<std::string_view, 3> kPragmas = {
        "PRAGMA journal_mode=WAL;",
        "PRAGMA synchronous=NORMAL;",
        "PRAGMA foreign_keys=ON;",
    };

    for (const auto pragma : kPragmas) {
        if (!Execute(pragma, error)) {
            Close();
            return false;
        }
    }

    return true;
}

void SqliteDatabase::Close() noexcept
{
    if (driver_ && db_) {
        driver_->close_v2(db_);
    }
    db_ = nullptr;
}

bool SqliteDatabase::Execute(std::string_view sql, std::string *error)
{
    if (!driver_ || !db_) {
        return false;
    }

    const std::string sql_str(sql);
    const int rc = driver_->exec(db_, sql_str.c_str(), nullptr, nullptr, nullptr);
    if (rc != kSqliteOk) {
        if (error) {
            *error = LastError();
        }
        return false;
    }

    return true;
}

SqliteStatement SqliteDatabase::Prepare(std::string_view sql, std::string *error)
{
    if (!driver_ || !db_) {
        return {};
    }

    void *stmt = nullptr;
    const int rc =
        driver_->prepare_v2(db_, sql.data(), static_cast<int>(sql.size()), &stmt, nullptr);
    if (rc != kSqliteOk || !stmt) {
        if (error) {
            *error = LastError();
        }
        return {};
    }

    return SqliteStatement(driver_, stmt);
}

int SqliteDatabase::Changes() const noexcept
{
    if (!driver_ || !db_) {
        return 0;
    }
    return driver_->changes(db_);
}

std::string SqliteDatabase::LastError() const
{
    if (!driver_ || !db_) {
        return {};
    }
    const char *msg = driver_->errmsg(db_);
    return msg ? std::string(msg) : std::string{};
}

} // namespace prism::svc
