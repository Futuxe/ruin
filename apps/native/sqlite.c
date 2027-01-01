// One connection and one active statement. All buffers are borrowed for a call.
#include <sqlite3.h>
#include <limits.h>
#include <string.h>

static sqlite3 *db;
static sqlite3_stmt *stmt;

void rj_native_finish(void) {
    sqlite3_finalize(stmt);
    stmt = NULL;
}

void rj_native_db_close(void) {
    rj_native_finish();
    if (db) sqlite3_close(db);
    db = NULL;
}

bool rj_native_db_open(const char *path) {
    if (db || !*path) return false;
    if (sqlite3_open(path, &db) != SQLITE_OK) {
        rj_native_db_close();
        return false;
    }
    sqlite3_limit(db, SQLITE_LIMIT_LENGTH, 1024 * 1024);
    return true;
}

bool rj_native_prepare(const char *sql) {
    if (!db || stmt) return false;
    return sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK && stmt;
}

bool rj_native_bind_int(uint64_t slot, uint64_t value) {
    return stmt && slot <= INT_MAX && value <= INT64_MAX &&
           sqlite3_bind_int64(stmt, (int)slot, (sqlite3_int64)value) == SQLITE_OK;
}

bool rj_native_bind_text(uint64_t slot, uint8_t *data, uint64_t capacity, uint64_t n) {
    return stmt && slot <= INT_MAX && n <= capacity && n <= INT_MAX &&
           sqlite3_bind_text(stmt, (int)slot, (const char *)data, (int)n, SQLITE_TRANSIENT) == SQLITE_OK;
}

int64_t rj_native_advance(void) {
    if (!stmt) return -1;
    int rc = sqlite3_step(stmt);
    return rc == SQLITE_ROW ? 1 : rc == SQLITE_DONE ? 0 : -1;
}

int64_t rj_native_column(uint64_t index, uint8_t *dest, uint64_t cap) {
    if (!stmt || index >= (uint64_t)sqlite3_data_count(stmt)) return -1;
    const unsigned char *text = sqlite3_column_text(stmt, (int)index);
    int n = sqlite3_column_bytes(stmt, (int)index);
    if (!text || n < 0 || (uint64_t)n > cap) return -1;
    memcpy(dest, text, (size_t)n);
    return n;
}
