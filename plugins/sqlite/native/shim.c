/* shim.c: the C half of the sqlite plugin. Only hua_plugin.h, the C library and the vendored SQLite amalgamation (../vendor/sqlite3.h);
   every function a native rule needs is hp_sqlite_<rule>, the prototypes come from sqlite.gen.h (force-included by the driver).
   Everything else here is static.

   What this file adds to SQLite (the library itself is untouched):
   - a database is a Db (the connection plus the list of its live statements) and a statement is a Stmt that keeps its Db alive,
     so a Stmt can never outlive the connection it points into; close(db) finalizes every statement of it first;
   - a closed database or a finished statement is the code -100 (`Closed`), never a crash;
   - one statement per prepare (a second statement after the first is -101, so a string that was built with a `;` cannot smuggle one in);
   - ATTACH of a named file is refused (an authorizer), however the name is given (literal, parameter, expression), so SQL cannot
     reach a file the path fence did not check; VACUUM INTO 'file' is an ATTACH of a named file and is refused with it, a plain
     VACUUM works; the pragmas that move SQLite's folders (data_store_directory, temp_store_directory) are refused;
   - loading extensions is compiled out (plugin.json defines), temp files stay in memory (SQLITE_TEMP_STORE=3),
     file: URIs are off (SQLITE_USE_URI=0), double-quoted strings are names only (SQLITE_DQS=0), foreign keys are on,
     the schema is not trusted and the defensive switch is on (a writable_schema cannot corrupt the file);
   - a Text result that is not valid UTF-8 or holds a NUL is refused by the runtime (-2), a REAL that is not a finite number is -102.
   The codes of an error are SQLite's extended result codes (SQLITE_CONSTRAINT_UNIQUE is 2067); the three of this file are negative. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "hua_plugin.h"
#include "sqlite3.h"

#define E_CLOSED (-100)
#define E_MISUSE (-101)
#define E_VALUE  (-102)

typedef struct Stmt Stmt;
typedef struct Db {
    sqlite3* db;
    int closed;
    int refs;        /* the handle itself, and every Stmt made from it */
    Stmt* stmts;     /* the statements not yet finalized */
} Db;
struct Stmt {
    sqlite3_stmt* st;
    Db* db;
    Stmt* next;
    Stmt* prev;
    int dead;        /* finalized, or its database was closed */
    int nparams;
    int started;     /* step has run since the last reset */
    int64_t total0;  /* sqlite3_total_changes64 when the first step began */
    int64_t changed; /* rows this statement changed, known once it is done */
};

/* a message that is valid UTF-8 with no NUL (anything else becomes '?'): SQLite copies names from the SQL text into its messages */
static void clean_msg(const char* in, char* out, size_t cap) {
    size_t n = 0, i = 0;
    if (!in) in = "";
    while (in[i] && n + 4 < cap) {
        unsigned char b = (unsigned char)in[i];
        size_t len = b < 0x80 ? 1 : (b >= 0xC2 && b <= 0xDF) ? 2 : (b >= 0xE0 && b <= 0xEF) ? 3 : (b >= 0xF0 && b <= 0xF4) ? 4 : 0;
        int ok = len > 0;
        for (size_t k = 1; ok && k < len; k++) if (((unsigned char)in[i + k] & 0xC0) != 0x80) ok = 0;
        if (ok && len == 3 && b == 0xE0 && (unsigned char)in[i + 1] < 0xA0) ok = 0;
        if (ok && len == 3 && b == 0xED && (unsigned char)in[i + 1] > 0x9F) ok = 0;
        if (ok && len == 4 && b == 0xF0 && (unsigned char)in[i + 1] < 0x90) ok = 0;
        if (ok && len == 4 && b == 0xF4 && (unsigned char)in[i + 1] > 0x8F) ok = 0;
        if (ok) { memcpy(out + n, in + i, len); n += len; i += len; }
        else { out[n++] = '?'; i++; }
    }
    out[n] = 0;
}

static int32_t fail_msg(HpCall* c, int64_t code, const char* msg) {
    char buf[600];
    clean_msg(msg, buf, sizeof buf);
    hp_fail(c, code, buf, -1);
    return 1;
}

static int32_t fail_db(HpCall* c, Db* d, int rc) {
    int code = d && d->db ? sqlite3_extended_errcode(d->db) : rc;
    if (code == SQLITE_OK) code = rc ? rc : SQLITE_ERROR;
    return fail_msg(c, code, d && d->db ? sqlite3_errmsg(d->db) : sqlite3_errstr(rc));
}

static int32_t fail_closed(HpCall* c) { return fail_msg(c, E_CLOSED, "the database or statement is closed"); }

static void db_release(Db* d) {
    if (--d->refs == 0) free(d);
}

static void db_close_now(Db* d) {
    if (d->closed) return;
    for (Stmt* s = d->stmts; s; s = s->next) {
        if (s->st) { sqlite3_finalize(s->st); s->st = NULL; }
        s->dead = 1;
    }
    d->stmts = NULL;
    sqlite3_close_v2(d->db);
    d->db = NULL;
    d->closed = 1;
}

static void stmt_unlink(Stmt* s) {
    Db* d = s->db;
    if (s->prev) s->prev->next = s->next; else if (d->stmts == s) d->stmts = s->next;
    if (s->next) s->next->prev = s->prev;
    s->next = s->prev = NULL;
}

/* refuse what would reach files the path fence never saw */
static int authorizer(void* user, int action, const char* a, const char* b, const char* c, const char* d) {
    (void)user; (void)b; (void)c; (void)d;
    /* ATTACH names a file: only the literal empty name (a private temporary database, which VACUUM uses inside) is allowed, so
       neither ATTACH nor VACUUM INTO can touch a path that was not checked. SQLite passes NULL when the name is not a literal
       (`?`, `:name`, an expression, a subquery): the file is not known here, so that is refused too. */
    if (action == SQLITE_ATTACH && (!a || a[0])) return SQLITE_DENY;
    /* these two change, for the whole process, the folder where SQLite puts files; `a` is the pragma's name as written */
    if (action == SQLITE_PRAGMA && a && (sqlite3_stricmp(a, "data_store_directory") == 0 || sqlite3_stricmp(a, "temp_store_directory") == 0)) return SQLITE_DENY;
    return SQLITE_OK;
}

static int32_t open_db(HpCall* c, const char* path, int flags, void** out) {
    Db* d = (Db*)calloc(1, sizeof(Db));
    if (!d) return fail_msg(c, SQLITE_NOMEM, "out of memory");
    d->refs = 1;
    int rc = sqlite3_open_v2(path, &d->db, flags | SQLITE_OPEN_EXRESCODE, NULL);
    if (rc != SQLITE_OK) {
        int32_t r = fail_db(c, d->db ? d : NULL, rc);
        if (d->db) sqlite3_close_v2(d->db);
        free(d);
        return r;
    }
    sqlite3_extended_result_codes(d->db, 1);
    sqlite3_db_config(d->db, SQLITE_DBCONFIG_DEFENSIVE, 1, (int*)0);
    sqlite3_db_config(d->db, SQLITE_DBCONFIG_TRUSTED_SCHEMA, 0, (int*)0);
    sqlite3_db_config(d->db, SQLITE_DBCONFIG_ENABLE_FKEY, 1, (int*)0);
    sqlite3_db_config(d->db, SQLITE_DBCONFIG_DQS_DDL, 0, (int*)0);
    sqlite3_db_config(d->db, SQLITE_DBCONFIG_DQS_DML, 0, (int*)0);
    sqlite3_set_authorizer(d->db, authorizer, NULL);
    *out = d;
    return 0;
}

int32_t hp_sqlite_open(HpCall* c, const char* path, int32_t writable, void** out) {
    return open_db(c, path, writable ? (SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE) : SQLITE_OPEN_READONLY, out);
}

/* the fake: a real SQLite database that lives only in memory (no file, no sidecar, nothing shared) */
int32_t hp_sqlite_open_memory(HpCall* c, void** out) {
    return open_db(c, ":memory:", SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_MEMORY, out);
}

int32_t hp_sqlite_close(HpCall* c, void* h) {
    (void)c;
    db_close_now((Db*)h);   /* closing twice is fine */
    return 0;
}

void hp_sqlite_Db_close(void* h) {
    Db* d = (Db*)h;
    db_close_now(d);
    db_release(d);
}

void hp_sqlite_Stmt_close(void* h) {
    Stmt* s = (Stmt*)h;
    if (!s->dead) {
        if (s->st) sqlite3_finalize(s->st);
        stmt_unlink(s);
    }
    db_release(s->db);
    free(s);
}

int32_t hp_sqlite_set_timeout(HpCall* c, void* h, int64_t ms) {
    Db* d = (Db*)h;
    if (d->closed) return fail_closed(c);
    if (ms < 0 || ms > 3600000) return fail_msg(c, E_MISUSE, "the timeout must be between 0 and 3600000 ms");
    sqlite3_busy_timeout(d->db, (int)ms);
    return 0;
}

int32_t hp_sqlite_last_insert_id(HpCall* c, void* h, int64_t* out) {
    Db* d = (Db*)h;
    if (d->closed) return fail_closed(c);
    *out = (int64_t)sqlite3_last_insert_rowid(d->db);
    return 0;
}

int32_t hp_sqlite_in_transaction(HpCall* c, void* h, int32_t* out) {
    Db* d = (Db*)h;
    if (d->closed) return fail_closed(c);
    *out = sqlite3_get_autocommit(d->db) ? 0 : 1;
    return 0;
}

int32_t hp_sqlite_is_open(HpCall* c, void* h, int32_t* out) {
    (void)c;
    *out = ((Db*)h)->closed ? 0 : 1;
    return 0;
}

int32_t hp_sqlite_version(HpCall* c) {
    hp_text(c, sqlite3_libversion(), -1);
    return 0;
}

/* prepare exactly one statement. A statement with text after it, or no statement at all, is -101 */
int32_t hp_sqlite_prepare(HpCall* c, void* h, const char* sql, int64_t n, void** out) {
    Db* d = (Db*)h;
    (void)n;
    if (d->closed) return fail_closed(c);
    sqlite3_stmt* st = NULL;
    const char* tail = NULL;
    int rc = sqlite3_prepare_v2(d->db, sql, -1, &st, &tail);
    if (rc != SQLITE_OK) { if (st) sqlite3_finalize(st); return fail_db(c, d, rc); }
    if (!st) return fail_msg(c, E_MISUSE, "there is no SQL statement in the text");
    sqlite3_stmt* more = NULL;
    const char* tail2 = NULL;
    rc = sqlite3_prepare_v2(d->db, tail ? tail : "", -1, &more, &tail2);
    if (rc != SQLITE_OK || more) {
        if (more) sqlite3_finalize(more);
        sqlite3_finalize(st);
        if (rc != SQLITE_OK) return fail_db(c, d, rc);
        return fail_msg(c, E_MISUSE, "the text holds more than one SQL statement; run them one at a time (or use script)");
    }
    Stmt* s = (Stmt*)calloc(1, sizeof(Stmt));
    if (!s) { sqlite3_finalize(st); return fail_msg(c, SQLITE_NOMEM, "out of memory"); }
    s->st = st;
    s->db = d;
    s->nparams = sqlite3_bind_parameter_count(st);
    s->next = d->stmts;
    if (d->stmts) d->stmts->prev = s;
    d->stmts = s;
    d->refs++;
    *out = s;
    return 0;
}

/* several statements, no parameters (a schema, a migration); stops at the first error */
int32_t hp_sqlite_script(HpCall* c, void* h, const char* sql, int64_t n) {
    Db* d = (Db*)h;
    (void)n;
    if (d->closed) return fail_closed(c);
    const char* p = sql;
    while (p && *p) {
        sqlite3_stmt* st = NULL;
        const char* tail = NULL;
        int rc = sqlite3_prepare_v2(d->db, p, -1, &st, &tail);
        if (rc != SQLITE_OK) { if (st) sqlite3_finalize(st); return fail_db(c, d, rc); }
        if (st) {
            if (sqlite3_bind_parameter_count(st) > 0) { sqlite3_finalize(st); return fail_msg(c, E_MISUSE, "a script cannot have parameters; use exec"); }
            do { rc = sqlite3_step(st); } while (rc == SQLITE_ROW);
            if (rc != SQLITE_DONE) { int32_t r = fail_db(c, d, rc); sqlite3_finalize(st); return r; }
            sqlite3_finalize(st);
        }
        p = tail;
    }
    return 0;
}

static Stmt* live(HpCall* c, void* h, int32_t* rc) {
    Stmt* s = (Stmt*)h;
    if (s->dead || s->db->closed) { *rc = fail_closed(c); return NULL; }
    *rc = 0;
    return s;
}

static int32_t check_index(HpCall* c, Stmt* s, int64_t i) {
    if (i < 0 || i >= s->nparams) {
        char m[120];
        snprintf(m, sizeof m, "parameter %lld is out of range: the statement has %d", (long long)i, s->nparams);
        return fail_msg(c, E_MISUSE, m);
    }
    return 0;
}

/* the number of values the caller has must be the number of parameters the statement has */
int32_t hp_sqlite_expect_params(HpCall* c, void* h, int64_t n) {
    int32_t r; Stmt* s = live(c, h, &r); if (!s) return r;
    if (n != s->nparams) {
        char m[160];
        snprintf(m, sizeof m, "the statement has %d parameters but %lld values were given", s->nparams, (long long)n);
        return fail_msg(c, E_MISUSE, m);
    }
    return 0;
}

int32_t hp_sqlite_bind_null(HpCall* c, void* h, int64_t i) {
    int32_t r; Stmt* s = live(c, h, &r); if (!s) return r;
    if ((r = check_index(c, s, i))) return r;
    int rc = sqlite3_bind_null(s->st, (int)i + 1);
    return rc == SQLITE_OK ? 0 : fail_db(c, s->db, rc);
}

int32_t hp_sqlite_bind_int(HpCall* c, void* h, int64_t i, int64_t v) {
    int32_t r; Stmt* s = live(c, h, &r); if (!s) return r;
    if ((r = check_index(c, s, i))) return r;
    int rc = sqlite3_bind_int64(s->st, (int)i + 1, (sqlite3_int64)v);
    return rc == SQLITE_OK ? 0 : fail_db(c, s->db, rc);
}

int32_t hp_sqlite_bind_float(HpCall* c, void* h, int64_t i, double v) {
    int32_t r; Stmt* s = live(c, h, &r); if (!s) return r;
    if ((r = check_index(c, s, i))) return r;
    if (!isfinite(v)) return fail_msg(c, E_VALUE, "a REAL that is not a finite number cannot be stored");
    int rc = sqlite3_bind_double(s->st, (int)i + 1, v);
    return rc == SQLITE_OK ? 0 : fail_db(c, s->db, rc);
}

int32_t hp_sqlite_bind_text(HpCall* c, void* h, int64_t i, const char* v, int64_t n) {
    int32_t r; Stmt* s = live(c, h, &r); if (!s) return r;
    if ((r = check_index(c, s, i))) return r;
    int rc = sqlite3_bind_text64(s->st, (int)i + 1, v, (sqlite3_uint64)n, SQLITE_TRANSIENT, SQLITE_UTF8);
    return rc == SQLITE_OK ? 0 : fail_db(c, s->db, rc);
}

int32_t hp_sqlite_bind_blob(HpCall* c, void* h, int64_t i, const uint8_t* v, int64_t n) {
    int32_t r; Stmt* s = live(c, h, &r); if (!s) return r;
    if ((r = check_index(c, s, i))) return r;
    int rc = n == 0 ? sqlite3_bind_zeroblob(s->st, (int)i + 1, 0) : sqlite3_bind_blob64(s->st, (int)i + 1, v, (sqlite3_uint64)n, SQLITE_TRANSIENT);
    return rc == SQLITE_OK ? 0 : fail_db(c, s->db, rc);
}

/* 1: a row is ready, 0: the statement is done */
int32_t hp_sqlite_step(HpCall* c, void* h, int64_t* out) {
    int32_t r; Stmt* s = live(c, h, &r); if (!s) return r;
    if (!s->started) { s->started = 1; s->total0 = (int64_t)sqlite3_total_changes64(s->db->db); s->changed = 0; }
    int rc = sqlite3_step(s->st);
    if (rc == SQLITE_ROW) { *out = 1; return 0; }
    if (rc == SQLITE_DONE) {
        /* sqlite3_changes keeps the number of an earlier INSERT/UPDATE/DELETE, so it counts only when something changed now */
        s->changed = (int64_t)sqlite3_total_changes64(s->db->db) != s->total0 ? (int64_t)sqlite3_changes64(s->db->db) : 0;
        *out = 0;
        return 0;
    }
    s->started = 0;
    r = fail_db(c, s->db, rc);
    sqlite3_reset(s->st);
    return r;
}

/* start again with the same parameters */
int32_t hp_sqlite_reset(HpCall* c, void* h) {
    int32_t r; Stmt* s = live(c, h, &r); if (!s) return r;
    sqlite3_reset(s->st);
    s->started = 0;
    return 0;
}

/* rows changed by the statement that just finished (0 for a SELECT or a statement that changed nothing) */
int32_t hp_sqlite_stmt_changes(HpCall* c, void* h, int64_t* out) {
    int32_t r; Stmt* s = live(c, h, &r); if (!s) return r;
    *out = s->changed;
    return 0;
}

int32_t hp_sqlite_finalize(HpCall* c, void* h) {
    (void)c;
    Stmt* s = (Stmt*)h;
    if (!s->dead) {
        if (s->st) sqlite3_finalize(s->st);
        s->st = NULL;
        s->dead = 1;
        stmt_unlink(s);
    }
    return 0;
}

int32_t hp_sqlite_col_count(HpCall* c, void* h, int64_t* out) {
    int32_t r; Stmt* s = live(c, h, &r); if (!s) return r;
    *out = sqlite3_column_count(s->st);
    return 0;
}

static int32_t check_col(HpCall* c, Stmt* s, int64_t i) {
    if (i < 0 || i >= sqlite3_column_count(s->st)) return fail_msg(c, E_MISUSE, "column number out of range");
    if (sqlite3_data_count(s->st) == 0) return fail_msg(c, E_MISUSE, "the statement has no current row");
    return 0;
}

int32_t hp_sqlite_col_name(HpCall* c, void* h, int64_t i) {
    int32_t r; Stmt* s = live(c, h, &r); if (!s) return r;
    if (i < 0 || i >= sqlite3_column_count(s->st)) return fail_msg(c, E_MISUSE, "column number out of range");
    char buf[600];
    clean_msg(sqlite3_column_name(s->st, (int)i), buf, sizeof buf);
    hp_text(c, buf, -1);
    return 0;
}

/* 1 INTEGER, 2 REAL, 3 TEXT, 4 BLOB, 5 NULL */
int32_t hp_sqlite_col_type(HpCall* c, void* h, int64_t i, int64_t* out) {
    int32_t r; Stmt* s = live(c, h, &r); if (!s) return r;
    if ((r = check_col(c, s, i))) return r;
    *out = sqlite3_column_type(s->st, (int)i);
    return 0;
}

int32_t hp_sqlite_col_int(HpCall* c, void* h, int64_t i, int64_t* out) {
    int32_t r; Stmt* s = live(c, h, &r); if (!s) return r;
    if ((r = check_col(c, s, i))) return r;
    *out = (int64_t)sqlite3_column_int64(s->st, (int)i);
    return 0;
}

int32_t hp_sqlite_col_float(HpCall* c, void* h, int64_t i, double* out) {
    int32_t r; Stmt* s = live(c, h, &r); if (!s) return r;
    if ((r = check_col(c, s, i))) return r;
    double v = sqlite3_column_double(s->st, (int)i);
    if (!isfinite(v)) return fail_msg(c, E_VALUE, "the REAL value is not a finite number");
    *out = v;
    return 0;
}

int32_t hp_sqlite_col_text(HpCall* c, void* h, int64_t i) {
    int32_t r; Stmt* s = live(c, h, &r); if (!s) return r;
    if ((r = check_col(c, s, i))) return r;
    const unsigned char* p = sqlite3_column_text(s->st, (int)i);
    int n = sqlite3_column_bytes(s->st, (int)i);
    if (!p) {
        if (sqlite3_errcode(s->db->db) == SQLITE_NOMEM) return fail_msg(c, SQLITE_NOMEM, "out of memory");
        p = (const unsigned char*)"";
    }
    hp_text(c, (const char*)p, n);   /* the runtime refuses invalid UTF-8 and NUL (-2) */
    return 0;
}

int32_t hp_sqlite_col_blob(HpCall* c, void* h, int64_t i) {
    int32_t r; Stmt* s = live(c, h, &r); if (!s) return r;
    if ((r = check_col(c, s, i))) return r;
    const void* p = sqlite3_column_blob(s->st, (int)i);
    int n = sqlite3_column_bytes(s->st, (int)i);
    if (!p) {
        if (n > 0 || sqlite3_errcode(s->db->db) == SQLITE_NOMEM) return fail_msg(c, SQLITE_NOMEM, "out of memory");
        p = "";
    }
    hp_bytes(c, p, n);
    return 0;
}
