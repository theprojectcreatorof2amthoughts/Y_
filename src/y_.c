#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#else
#include <time.h>
#include <unistd.h>
#endif
#include "file_io.h"
#include "memory.h"
#include "embedded_libraries.h"
#include "y_.h"

#define Y_VERSION "0.4.0"

typedef enum {
    T_EOF, T_NAME, T_CUSTOM, T_NUMBER, T_STRING, T_LPAREN, T_RPAREN,
    T_COMMA, T_SEMI, T_PLUS, T_MINUS, T_STAR, T_SLASH, T_PERCENT,
    T_ASSIGN, T_EQ, T_NE, T_LT, T_LE, T_GT, T_GE, T_POWER, T_IDIV, T_CONCAT, T_OUTPUT, T_ERROR_OUTPUT,
    T_LIBINC, T_EMBEDDED_LIBRARY, T_ADEQUIT, T_ENTRYUSE, T_INPTYPE, T_INTEG, T_DECIM,
    T_LBRACE, T_RBRACE, T_COLON
} TokenKind;

typedef struct { TokenKind kind; char *text; double number; int line; int column; } Token;
typedef struct { Token *items; size_t count, capacity, at; const char *path; } Parser;
typedef struct Expr Expr;
typedef struct Stmt Stmt;
typedef struct Function Function;
typedef struct Env Env;
typedef struct Coroutine Coroutine;
typedef struct BytecodeProgram BytecodeProgram;
typedef enum {
    BC_PUSH_VALUE, BC_LOAD, BC_UNARY, BC_BINARY, BC_CALL,
    BC_SHORT_AND, BC_SHORT_OR, BC_DEFINE, BC_HALT,
    BC_EXEC_STMT, BC_JUMP, BC_JUMP_IF_FALSE, BC_RETURN, BC_YIELD
} BytecodeOpcode;
typedef struct {
    BytecodeOpcode opcode;
    Expr *expression;
    Stmt *statement;
    size_t target;
} BytecodeInstruction;
struct BytecodeProgram {
    BytecodeInstruction *instructions;
    size_t count, capacity;
};

typedef struct Collection Collection;
typedef enum { V_NIL, V_NUMBER, V_STRING, V_BOOL, V_FUNCTION, V_MEMORY, V_LIST, V_ARRAY, V_TABLE, V_COROUTINE } ValueKind;
typedef struct Value {
    ValueKind kind;
    union { double number; char *string; bool boolean; Function *function; Memory *memory; Collection *collection; Coroutine *coroutine; } as;
} Value;
struct Collection { bool table; Value *items; char **keys; size_t count, capacity; };

struct Function { char *name; char **params; size_t param_count; Stmt *body; Env *closure; BytecodeProgram *bytecode; bool auto_entry; };
struct Env {
    char **names; Value *values; unsigned char *number_types;
    size_t count, capacity; Env *parent;
    char **exports; size_t export_count, export_capacity;
    bool entry_ytdio, entry_ytderr, entry_oxy;
};
struct Coroutine {
    Function *function;
    Env *env;
    BytecodeProgram *bytecode;
    size_t pc;
    size_t instructions_executed;
    bool done;
};

typedef enum { E_VALUE, E_VARIABLE, E_UNARY, E_BINARY, E_CALL } ExprKind;
struct Expr {
    uint32_t id;
    ExprKind kind;
    int line;
    int column;
    union {
        Value value;
        char *name;
        struct { char *op; Expr *right; } unary;
        struct { char *op; Expr *left, *right; } binary;
        struct { Expr *callee; Expr **args; size_t count; } call;
    } as;
    BytecodeInstruction *bytecode;
    size_t bytecode_count, bytecode_capacity;
    bool bytecode_ready;
};

typedef enum { S_LOCAL, S_ASSIGN, S_EXPR, S_ERROR_OUTPUT, S_MEMORY, S_INCLUDE,
               S_EMBEDDED_INCLUDE, S_ENTRYUSE, S_ADEQUIT, S_IMPORT, S_EXPORT,
               S_FUNCTION, S_RETURN, S_IF, S_WHILE, S_LPDO, S_BREAK, S_TRY, S_YIELD,
    S_STAT, S_LABEL, S_GOTO } StmtKind;
struct Stmt {
    uint32_t id;
    StmtKind kind;
    int line;
    int column;
    Stmt *next;
    union {
        struct { char *name; Expr *value; unsigned char number_type; } variable;
        Expr *expression;
        struct { char *name; Expr *size; } memory;
        struct { char *path; char *alias; } import_stmt;
        char *export_name;
        char *embedded_library;
        char *entry_library;
        struct { char *name; char **params; size_t count; Stmt *body; bool auto_entry; } function;
        struct { Expr *value; } returned;
        struct { Expr *condition; Stmt *yes, *no; } conditional;
        struct { Expr *condition; Stmt *body; } loop;
        struct { Stmt *initializer; Expr *condition; Stmt *update; Stmt *body; } for_loop;
        struct { Stmt *body; char *name; Stmt *handler; Stmt *finally_body; } try_stmt;
        Expr *yielded;
        struct { char *name; Stmt *body; } label;
        char *goto_name;
    } as;
};

static uint32_t next_expr_id;
static uint32_t next_stmt_id;
static bool failed;
static bool exception_pending;
static Value pending_exception;
static bool check_only;
static bool auto_entry_enabled;
static int requested_exit_status;
static const char *active_path = "<input>";
static const char *active_source;

static int source_column(const char *source, const char *at) {
    const char *start = at;
    while (start > source && start[-1] != '\n') --start;
    return (int)(at - start) + 1;
}

static bool diagnostic_color(void) {
    if (getenv("NO_COLOR")) return false;
#ifdef _WIN32
    return _isatty(_fileno(stderr)) != 0;
#else
    return isatty(fileno(stderr)) != 0;
#endif
}

static void report_error_at(int line, int column, const char *message) {
    if (!failed || check_only) {
        bool color = diagnostic_color();
        if (color)
            fprintf(stderr, "\033[1;36m%s:%d:%d\033[0m: \033[1;31merror\033[0m: %s\n",
                    active_path, line, column, message);
        else
            fprintf(stderr, "%s:%d:%d: error: %s\n", active_path, line, column, message);

        if (active_source) {
            const char *line_start = active_source;
            int current_line = 1;
            while (*line_start && current_line < line) {
                if (*line_start++ == '\n') ++current_line;
            }
            if (current_line == line) {
                const char *line_end = strchr(line_start, '\n');
                size_t line_length = line_end ? (size_t)(line_end - line_start) : strlen(line_start);
                int width = snprintf(NULL, 0, "%d", line);
                fprintf(stderr, "%*s |\n", width, "");
                fprintf(stderr, "%*d | %.*s\n", width, line, (int)line_length, line_start);
                fprintf(stderr, "%*s | ", width, "");
                size_t caret = column > 0 ? (size_t)(column - 1) : 0;
                if (caret > line_length) caret = line_length;
                for (size_t i = 0; i < caret; ++i)
                    fputc(line_start[i] == '\t' ? '\t' : ' ', stderr);
                if (color) fputs("\033[1;31m^\033[0m\n", stderr);
                else fputs("^\n", stderr);
            }
        }
    }
    failed = true;
}

static void report_error(int line, const char *message) {
    report_error_at(line, 1, message);
}

static char *copy_range(const char *start, size_t length) {
    char *result = malloc(length + 1);
    if (!result) { fputs("out of memory\n", stderr); exit(2); }
    memcpy(result, start, length);
    result[length] = '\0';
    return result;
}

static void add_token(Parser *parser, Token token) {
    if (parser->count == parser->capacity) {
        parser->capacity = parser->capacity ? parser->capacity * 2 : 64;
        parser->items = realloc(parser->items, parser->capacity * sizeof(*parser->items));
        if (!parser->items) { fputs("out of memory\n", stderr); exit(2); }
    }
    parser->items[parser->count++] = token;
}

static bool is_name_start(char c) { return isalpha((unsigned char)c) || c == '_'; }
static bool is_name_char(char c) { return isalnum((unsigned char)c) || c == '_'; }

static void tokenize(Parser *parser, const char *source) {
    const char *cursor = source;
    int line = 1;
    while (*cursor && (!failed || check_only)) {
        if (*cursor == '\n') { ++line; ++cursor; continue; }
        if (isspace((unsigned char)*cursor)) { ++cursor; continue; }
        if (cursor[0] == '$' && cursor[1] == '#') {
            while (*cursor && *cursor != '\n') ++cursor;
            continue;
        }
        if (cursor[0] == '#' && cursor[1] == '#') {
            while (*cursor && *cursor != '\n') ++cursor;
            continue;
        }
        Token token = { .line = line, .column = source_column(source, cursor) };
        if (cursor[0] == '!' && cursor[1] == '$') {
            cursor += 2;
            if (*cursor == '{') {
                ++cursor;
                size_t capacity = strlen(cursor) + 1;
                char *name = malloc(capacity);
                if (!name) { fputs("out of memory\n", stderr); exit(2); }
                size_t length = 0;
                while (*cursor && *cursor != '}' && *cursor != '\n') {
                    if (*cursor == '\\' && (cursor[1] == '}' || cursor[1] == '\\')) ++cursor;
                    name[length++] = *cursor++;
                }
                if (*cursor != '}') {
                    free(name);
                    report_error(line, "expected '}' to close custom variable name");
                    break;
                }
                ++cursor;
                if (length == 0) {
                    free(name);
                    report_error(line, "custom variable name cannot be empty");
                    break;
                }
                name[length] = '\0';
                token.kind = T_CUSTOM;
                token.text = name;
                add_token(parser, token);
                continue;
            }
            const char *start = cursor;
            if (!is_name_start(*cursor)) { report_error(line, "expected a name after !$ or a braced name after !${"); break; }
            while (is_name_char(*cursor)) ++cursor;
            token.kind = T_CUSTOM;
            token.text = copy_range(start, (size_t)(cursor - start));
            add_token(parser, token);
            continue;
        }
        if (cursor[0] == '!' && cursor[1] == '#') {
            cursor += 2;
            const char *start = cursor;
            while (is_name_char(*cursor)) ++cursor;
            size_t directive_length = (size_t)(cursor - start);
            if (directive_length == 7 && strncmp(start, "inptype", 7) == 0) {
                token.kind = T_INPTYPE;
                token.text = copy_range(start, directive_length);
                add_token(parser, token);
                continue;
            }
            if (directive_length == 8 && strncmp(start, "entryuse", 8) == 0) {
                while (*cursor == ' ' || *cursor == '\t') ++cursor;
                if (*cursor != '<') { report_error(line, "expected '<entry.hly>' after !#entryuse"); break; }
                ++cursor;
                const char *path_start = cursor;
                while (*cursor && *cursor != '>' && *cursor != '\n') ++cursor;
                size_t path_length = (size_t)(cursor - path_start);
                if (*cursor != '>' || path_length <= 4 ||
                    strncmp(path_start + path_length - 4, ".hly", 4) != 0) {
                    report_error(line, "!#entryuse requires a non-empty .hly entry name inside '<' and '>'");
                    break;
                }
                token.kind = T_ENTRYUSE;
                token.text = copy_range(path_start, path_length);
                ++cursor;
                add_token(parser, token);
                continue;
            }
            if (directive_length == 5 && strncmp(start, "integ", 5) == 0) {
                token.kind = T_INTEG;
                token.text = copy_range(start, directive_length);
                add_token(parser, token);
                continue;
            }
            if (directive_length == 5 && strncmp(start, "decim", 5) == 0) {
                token.kind = T_DECIM;
                token.text = copy_range(start, directive_length);
                add_token(parser, token);
                continue;
            }
            if (directive_length == 6 && strncmp(start, "libinc", 6) == 0) {
                token.kind = T_LIBINC;
                token.text = copy_range(start, directive_length);
                add_token(parser, token);
                continue;
            }
            if (directive_length == 4 && strncmp(start, "adeq", 4) == 0) {
                while (*cursor == ' ' || *cursor == '\t') ++cursor;
                if (*cursor != '"') { report_error(line, "expected a quoted .yaq path after !#adeq"); break; }
                ++cursor;
                const char *path_start = cursor;
                while (*cursor && *cursor != '"' && *cursor != '\n') ++cursor;
                if (*cursor != '"' || cursor == path_start) { report_error(line, "expected a non-empty .yaq path"); break; }
                token.kind = T_ADEQUIT;
                token.text = copy_range(path_start, (size_t)(cursor - path_start));
                ++cursor;
                add_token(parser, token);
                continue;
            }
            if (directive_length != 6 || strncmp(start, "inclib", 6) != 0) {
                report_error(line, "unknown directive; expected !#integ, !#decim, !#libinc, !#adeq, !#entryuse, or !#inclib");
                break;
            }
            while (*cursor == ' ' || *cursor == '\t') ++cursor;
            if (*cursor != '%') { report_error(line, "expected '%' before embedded .hly library path"); break; }
            ++cursor;
            const char *path_start = cursor;
            while (*cursor && *cursor != '%' && *cursor != '\n') ++cursor;
            if (*cursor != '%' || cursor == path_start) {
                report_error(line, "expected a non-empty .hly path between '%' markers");
                break;
            }
            token.kind = T_EMBEDDED_LIBRARY;
            token.text = copy_range(path_start, (size_t)(cursor - path_start));
            ++cursor;
            add_token(parser, token);
            continue;
        }
        if (is_name_start(*cursor)) {
            const char *start = cursor++;
            while (is_name_char(*cursor)) ++cursor;
            token.kind = T_NAME; token.text = copy_range(start, (size_t)(cursor - start));
            add_token(parser, token); continue;
        }
        if (isdigit((unsigned char)*cursor) || (*cursor == '.' && isdigit((unsigned char)cursor[1]))) {
            char *end = NULL;
            errno = 0;
            token.number = strtod(cursor, &end);
            if (errno == ERANGE || end == cursor) { report_error(line, "invalid number"); break; }
            token.kind = T_NUMBER; token.text = copy_range(cursor, (size_t)(end - cursor));
            cursor = end; add_token(parser, token); continue;
        }
        if (*cursor == '"' || *cursor == '\'') {
            char quote = *cursor++;
            size_t capacity = 32, length = 0;
            char *value = malloc(capacity);
            if (!value) { fputs("out of memory\n", stderr); exit(2); }
            while (*cursor && *cursor != quote) {
                char ch = *cursor++;
                if (ch == '\\' && *cursor) {
                    ch = *cursor++;
                    if (ch == 'n') ch = '\n'; else if (ch == 't') ch = '\t';
                } else if (ch == '\n') ++line;
                if (length + 1 >= capacity) { capacity *= 2; value = realloc(value, capacity); }
                value[length++] = ch;
            }
            if (*cursor != quote) { free(value); report_error(line, "unterminated string"); break; }
            ++cursor; value[length] = '\0'; token.kind = T_STRING; token.text = value;
            add_token(parser, token); continue;
        }
        ++cursor;
        switch (cursor[-1]) {
            case '(': token.kind = T_LPAREN; break; case ')': token.kind = T_RPAREN; break;
            case '{': token.kind = T_LBRACE; break; case '}': token.kind = T_RBRACE; break;
            case ':': token.kind = T_COLON; break;
            case ',': token.kind = T_COMMA; break; case ';': token.kind = T_SEMI; break;
            case '+': token.kind = T_PLUS; break; case '-': token.kind = T_MINUS; break;
            case '*': if (*cursor == '*') { ++cursor; token.kind = T_POWER; } else token.kind = T_STAR; break;
            case '/': if (*cursor == '/') { ++cursor; token.kind = T_IDIV; } else token.kind = T_SLASH; break;
            case '.': if (*cursor == '.') { ++cursor; token.kind = T_CONCAT; } else { report_error(line, "a single '.' is not an operator"); continue; } break;
            case '%': token.kind = T_PERCENT; break;
            case '=': if (*cursor == '=') { ++cursor; token.kind = T_EQ; } else token.kind = T_ASSIGN; break;
                case '~': if (*cursor == '=') { ++cursor; token.kind = T_NE; } else { report_error(line, "expected ~="); continue; } break;
            case '<':
                if (*cursor == '^') { ++cursor; token.kind = T_ERROR_OUTPUT; }
                else if (*cursor == '=') { ++cursor; token.kind = T_LE; }
                else token.kind = T_LT;
                break;
            case '>':
                if (*cursor == '^') { ++cursor; token.kind = T_OUTPUT; }
                else if (*cursor == '=') { ++cursor; token.kind = T_GE; }
                else token.kind = T_GT;
                break;
            default: report_error_at(line, token.column, "unexpected character"); continue;
        }
        add_token(parser, token);
    }
    add_token(parser, (Token){ .kind = T_EOF, .line = line, .column = source_column(source, cursor) });
}

static Token *peek(Parser *p) { return &p->items[p->at]; }
static Token *previous(Parser *p) { return &p->items[p->at - 1]; }
static bool keyword(Parser *p, const char *name) { return peek(p)->kind == T_NAME && strcmp(peek(p)->text, name) == 0; }
static bool match(Parser *p, TokenKind kind) { if (peek(p)->kind != kind) return false; ++p->at; return true; }
static bool match_keyword(Parser *p, const char *name) { if (!keyword(p, name)) return false; ++p->at; return true; }

static bool expect(Parser *p, TokenKind kind, const char *message) {
    if (match(p, kind)) return true;
    report_error_at(peek(p)->line, peek(p)->column, message); return false;
}

static bool expect_keyword(Parser *p, const char *name) {
    if (match_keyword(p, name)) return true;
    report_error_at(peek(p)->line, peek(p)->column, "unexpected keyword or missing block delimiter"); return false;
}

static Expr *new_expr(ExprKind kind, int line, int column) {
    Expr *expr = calloc(1, sizeof(*expr));
    if (!expr) { fputs("out of memory\n", stderr); exit(2); }
    expr->id = ++next_expr_id; expr->kind = kind; expr->line = line; expr->column = column; return expr;
}

static Stmt *new_stmt(StmtKind kind, int line, int column) {
    Stmt *stmt = calloc(1, sizeof(*stmt));
    if (!stmt) { fputs("out of memory\n", stderr); exit(2); }
    stmt->id = ++next_stmt_id; stmt->kind = kind; stmt->line = line; stmt->column = column; return stmt;
}

static Expr *parse_expression(Parser *p, int minimum);

static Stmt *parse_typed_declaration(Parser *p) {
    Token type = *peek(p);
    unsigned char number_type = 0;
    if (match(p, T_INTEG)) number_type = 1;
    else if (match(p, T_DECIM)) number_type = 2;
    else {
        report_error_at(type.line, type.column, "expected !#integ or !#decim");
        return NULL;
    }
    Token name = *peek(p);
    if (!match(p, T_NAME) && !match(p, T_CUSTOM)) {
        report_error_at(peek(p)->line, peek(p)->column, "expected a variable name after numeric type");
        return NULL;
    }
    if (!expect(p, T_EQ, "expected '==' after typed variable name")) return NULL;
    Stmt *stmt = new_stmt(S_LOCAL, type.line, type.column);
    stmt->as.variable.name = name.text;
    stmt->as.variable.number_type = number_type;
    stmt->as.variable.value = parse_expression(p, 1);
    return stmt;
}

static Expr *parse_primary(Parser *p) {
    Token token = *peek(p);
    if (match(p, T_INPTYPE)) {
        Expr *call = new_expr(E_CALL, token.line, token.column);
        Expr *callee = new_expr(E_VARIABLE, token.line, token.column);
        callee->as.name = copy_range("input", 5);
        call->as.call.callee = callee;
        if (match(p, T_LPAREN)) {
            if (peek(p)->kind != T_RPAREN)
                call->as.call.args = realloc(call->as.call.args, sizeof(*call->as.call.args));
            if (peek(p)->kind != T_RPAREN) {
                call->as.call.args[0] = parse_expression(p, 1);
                call->as.call.count = 1;
            }
            expect(p, T_RPAREN, "expected ')' after !#inptype prompt");
        } else {
            call->as.call.args = malloc(sizeof(*call->as.call.args));
            if (!call->as.call.args) { fputs("out of memory\n", stderr); exit(2); }
            call->as.call.args[0] = parse_expression(p, 1);
            call->as.call.count = 1;
        }
        if (call->as.call.count != 1)
            report_error_at(token.line, token.column, "!#inptype requires one prompt string");
        return call;
    }
    if (match(p, T_NUMBER)) { Expr *e = new_expr(E_VALUE, token.line, token.column); e->as.value.kind = V_NUMBER; e->as.value.as.number = token.number; return e; }
    if (match(p, T_STRING)) { Expr *e = new_expr(E_VALUE, token.line, token.column); e->as.value.kind = V_STRING; e->as.value.as.string = token.text; return e; }
    if (match(p, T_CUSTOM) || match(p, T_NAME)) {
        bool custom = previous(p)->kind == T_CUSTOM;
        char *name = previous(p)->text;
        if (!custom && strcmp(name, "yes") == 0) { Expr *e = new_expr(E_VALUE, token.line, token.column); e->as.value.kind = V_BOOL; e->as.value.as.boolean = true; return e; }
        if (!custom && strcmp(name, "no") == 0) { Expr *e = new_expr(E_VALUE, token.line, token.column); e->as.value.kind = V_BOOL; e->as.value.as.boolean = false; return e; }
        if (!custom && strcmp(name, "void") == 0) { Expr *e = new_expr(E_VALUE, token.line, token.column); e->as.value.kind = V_NIL; return e; }
        Expr *e = new_expr(E_VARIABLE, token.line, token.column); e->as.name = name; return e;
    }
    if (match(p, T_LPAREN)) {
        Expr *e = parse_expression(p, 1);
        expect(p, T_RPAREN, "expected ')' after expression");
        return e;
    }
    report_error_at(token.line, token.column, "expected an expression");
    return new_expr(E_VALUE, token.line, token.column);
}

static Expr *parse_prefix(Parser *p) {
    if (match(p, T_MINUS) || match_keyword(p, "invert")) {
        Token *op = previous(p);
        Expr *e = new_expr(E_UNARY, op->line, op->column);
        e->as.unary.op = op->kind == T_MINUS ? "-" : "invert";
        e->as.unary.right = parse_expression(p, 7);
        return e;
    }
    Expr *expr = parse_primary(p);
    while (match(p, T_LPAREN)) {
        Expr *call = new_expr(E_CALL, expr->line, expr->column);
        call->as.call.callee = expr;
        if (!match(p, T_RPAREN)) {
            do {
                Expr *arg = parse_expression(p, 1);
                call->as.call.args = realloc(call->as.call.args, (call->as.call.count + 1) * sizeof(*call->as.call.args));
                call->as.call.args[call->as.call.count++] = arg;
            } while (match(p, T_COMMA));
            expect(p, T_RPAREN, "expected ')' after arguments");
        }
        expr = call;
    }
    return expr;
}

static int precedence(Parser *p, const char **op) {
    TokenKind kind = peek(p)->kind;
    if (kind == T_NAME && strcmp(peek(p)->text, "define") == 0 &&
        p->at + 1 < p->count && p->items[p->at + 1].kind == T_ASSIGN) {
        *op = "define=";
        return 3;
    }
    if (kind == T_NAME && (strcmp(peek(p)->text, "either") == 0 || strcmp(peek(p)->text, "both") == 0)) {
        *op = peek(p)->text; return strcmp(*op, "either") == 0 ? 1 : 2;
    }
    switch (kind) {
        case T_EQ: *op = "=="; return 3; case T_NE: *op = "~="; return 3;
        case T_LT: *op = "<"; return 3; case T_LE: *op = "<="; return 3;
        case T_GT: *op = ">"; return 3; case T_GE: *op = ">="; return 3;
        case T_PLUS: *op = "+"; return 4; case T_MINUS: *op = "-"; return 4;
        case T_CONCAT: *op = ".."; return 4;
        case T_STAR: *op = "*"; return 5; case T_SLASH: *op = "/"; return 5;
        case T_IDIV: *op = "//"; return 5; case T_PERCENT: *op = "%"; return 5;
        case T_POWER: *op = "**"; return 6; default: return 0;
    }
}

static Expr *parse_expression(Parser *p, int minimum) {
    Expr *left = parse_prefix(p);
    while (!failed || check_only) {
        const char *op = NULL;
        int level = precedence(p, &op);
        if (level < minimum || level == 0) break;
        if (strcmp(op, "define=") == 0) p->at += 2;
        else ++p->at;
        Expr *right = parse_expression(p, strcmp(op, "**") == 0 ? level : level + 1);
        Expr *binary = new_expr(E_BINARY, left->line, left->column);
        binary->as.binary.op = (char *)op;
        binary->as.binary.left = left;
        binary->as.binary.right = right;
        left = binary;
    }
    return left;
}

static void synchronize_parser(Parser *p) {
    while (peek(p)->kind != T_EOF) {
        if (match(p, T_SEMI)) return;
        if (peek(p)->kind == T_RBRACE || keyword(p, "done") || keyword(p, "else")) return;
        if (keyword(p, "stash") || keyword(p, "define") || keyword(p, "voidfunc") || keyword(p, "when") ||
            keyword(p, "repeatwhile") || keyword(p, "give") || keyword(p, "escape") ||
            keyword(p, "writescrn") || keyword(p, "errstate") || keyword(p, "memdesig"))
            return;
        ++p->at;
    }
}

static Stmt *parse_block(Parser *p, bool stop_at_else);

static Stmt *parse_block_mode(Parser *p, bool stop_at_else, bool stop_at_try) {
    Stmt *head = NULL, **tail = &head;
    while (peek(p)->kind != T_EOF && peek(p)->kind != T_RBRACE &&
           !(stop_at_else && keyword(p, "else")) &&
           !(stop_at_try && (keyword(p, "rescue") || keyword(p, "ensure"))) &&
           (!failed || check_only)) {
        if (match(p, T_SEMI)) continue;
        size_t before = p->at;
        Stmt *stmt = NULL;
        Token start = *peek(p);
        if (peek(p)->kind == T_INTEG || peek(p)->kind == T_DECIM) {
            stmt = parse_typed_declaration(p);
        } else if (match_keyword(p, "stash")) {
            if (!match(p, T_NAME) && !match(p, T_CUSTOM)) {
                report_error_at(peek(p)->line, peek(p)->column, "expected a variable name after stash");
                if (check_only) { synchronize_parser(p); continue; }
                break;
            }
            Token name = *previous(p);
            stmt = new_stmt(S_LOCAL, start.line, start.column); stmt->as.variable.name = name.text;
            if (match(p, T_ASSIGN)) stmt->as.variable.value = parse_expression(p, 1);
        } else if (match_keyword(p, "define") || match_keyword(p, "dodef") || match_keyword(p, "voidfunc")) {
            Token declaration = *previous(p);
            Token name = *peek(p);
            if (!expect(p, T_NAME, "expected a procedure name")) {
                if (check_only) { synchronize_parser(p); continue; }
                break;
            }
            stmt = new_stmt(S_FUNCTION, start.line, start.column); stmt->as.function.name = name.text;
            stmt->as.function.auto_entry = strcmp(declaration.text, "define") != 0;
            expect(p, T_LPAREN, "expected '(' after procedure name");
            if (!match(p, T_RPAREN)) {
                do {
                    Token param = *peek(p);
                    if (!expect(p, T_NAME, "expected a parameter name")) break;
                    stmt->as.function.params = realloc(stmt->as.function.params, (stmt->as.function.count + 1) * sizeof(char *));
                    stmt->as.function.params[stmt->as.function.count++] = param.text;
                } while (match(p, T_COMMA));
                expect(p, T_RPAREN, "expected ')' after parameters");
            }
            expect(p, T_LBRACE, "expected '{' before procedure body");
            stmt->as.function.body = parse_block(p, false);
            expect(p, T_RBRACE, "expected '}' to close procedure body");
        } else if (match_keyword(p, "attempt")) {
            stmt = new_stmt(S_TRY, start.line, start.column);
            expect(p, T_LBRACE, "expected '{' after attempt");
            stmt->as.try_stmt.body = parse_block_mode(p, false, true);
            expect(p, T_RBRACE, "expected '}' after attempt body");
            if (match_keyword(p, "rescue")) {
                Token error_name = *peek(p);
                if (!expect(p, T_NAME, "expected an exception variable after rescue")) {
                    if (check_only) { synchronize_parser(p); continue; }
                    break;
                }
                stmt->as.try_stmt.name = error_name.text;
                expect(p, T_LBRACE, "expected '{' after rescue variable");
                stmt->as.try_stmt.handler = parse_block_mode(p, false, true);
                expect(p, T_RBRACE, "expected '}' after rescue body");
            }
            if (match_keyword(p, "ensure")) {
                expect(p, T_LBRACE, "expected '{' after ensure");
                stmt->as.try_stmt.finally_body = parse_block(p, false);
                expect(p, T_RBRACE, "expected '}' after ensure body");
            } else if (!stmt->as.try_stmt.handler) {
                report_error_at(start.line, start.column, "attempt requires a rescue or ensure block");
            }
        } else if (match_keyword(p, "when")) {
            stmt = new_stmt(S_IF, start.line, start.column);
            stmt->as.conditional.condition = parse_expression(p, 1);
            expect(p, T_LBRACE, "expected '{' after when condition");
            stmt->as.conditional.yes = parse_block(p, false);
            expect(p, T_RBRACE, "expected '}' after when body");
            if (match_keyword(p, "else")) {
                expect(p, T_LBRACE, "expected '{' after else");
                stmt->as.conditional.no = parse_block(p, false);
                expect(p, T_RBRACE, "expected '}' after else body");
            }
        } else if (match_keyword(p, "repeatwhile")) {
            stmt = new_stmt(S_WHILE, start.line, start.column);
            stmt->as.loop.condition = parse_expression(p, 1);
            expect(p, T_LBRACE, "expected '{' after repeatwhile condition");
            stmt->as.loop.body = parse_block(p, false);
            expect(p, T_RBRACE, "expected '}' after repeatwhile body");
        } else if (match_keyword(p, "lpdo")) {
            stmt = new_stmt(S_LPDO, start.line, start.column);
            expect(p, T_LPAREN, "expected '(' after lpdo");
            if (peek(p)->kind == T_INTEG || peek(p)->kind == T_DECIM) {
                stmt->as.for_loop.initializer = parse_typed_declaration(p);
                expect(p, T_SEMI, "expected ';' after lpdo initializer");
            }
            stmt->as.for_loop.condition = parse_expression(p, 1);
            expect(p, T_SEMI, "expected ';' after lpdo condition");
            Token update_name = *peek(p);
            if (!match(p, T_NAME) && !match(p, T_CUSTOM)) {
                report_error_at(peek(p)->line, peek(p)->column, "expected a loop variable before '+' or '-'");
            } else if (match(p, T_PLUS) || match(p, T_MINUS)) {
                Token operation = *previous(p);
                Stmt *update = new_stmt(S_ASSIGN, update_name.line, update_name.column);
                update->as.variable.name = update_name.text;
                Expr *left = new_expr(E_VARIABLE, update_name.line, update_name.column);
                left->as.name = update_name.text;
                Expr *right = new_expr(E_VALUE, operation.line, operation.column);
                right->as.value.kind = V_NUMBER;
                right->as.value.as.number = 1.0;
                Expr *value = new_expr(E_BINARY, update_name.line, update_name.column);
                value->as.binary.op = operation.kind == T_PLUS ? "+" : "-";
                value->as.binary.left = left;
                value->as.binary.right = right;
                update->as.variable.value = value;
                stmt->as.for_loop.update = update;
            } else {
                report_error_at(peek(p)->line, peek(p)->column, "expected '+' or '-' after the lpdo loop variable");
            }
            expect(p, T_RPAREN, "expected ')' after lpdo header");
            expect(p, T_LBRACE, "expected '{' after lpdo header");
            stmt->as.for_loop.body = parse_block(p, false);
            expect(p, T_RBRACE, "expected '}' after lpdo body");
        } else if (match_keyword(p, "yield")) {
            stmt = new_stmt(S_YIELD, start.line, start.column);
            if (peek(p)->kind != T_SEMI && peek(p)->kind != T_RBRACE && peek(p)->kind != T_EOF)
                stmt->as.yielded = parse_expression(p, 1);
            else
                report_error_at(start.line, start.column, "yield requires a value (use 'void' to yield no value)");
        } else if (match_keyword(p, "give")) {
            stmt = new_stmt(S_RETURN, start.line, start.column);
            if (peek(p)->kind != T_SEMI && peek(p)->kind != T_RBRACE && peek(p)->kind != T_EOF)
                stmt->as.returned.value = parse_expression(p, 1);
        } else if (match_keyword(p, "stat")) {
            stmt = new_stmt(S_STAT, start.line, start.column);
            stmt->as.expression = parse_expression(p, 1);
        } else if (match_keyword(p, "oxy")) {
            Token target = *peek(p);
            if (!expect(p, T_NAME, "expected a label name after oxy")) break;
            stmt = new_stmt(S_GOTO, start.line, start.column);
            stmt->as.goto_name = target.text;
        } else if (peek(p)->kind == T_NAME && p->at + 3 < p->count &&
                   p->items[p->at + 1].kind == T_COLON &&
                   p->items[p->at + 2].kind == T_MINUS &&
                   p->items[p->at + 3].kind == T_LBRACE) {
            Token label = *peek(p); p->at += 4;
            stmt = new_stmt(S_LABEL, start.line, start.column);
            stmt->as.label.name = label.text;
            stmt->as.label.body = parse_block(p, false);
            expect(p, T_RBRACE, "expected '}' after label body");
        } else if (match_keyword(p, "escape")) {
            stmt = new_stmt(S_BREAK, start.line, start.column);
        } else if (match_keyword(p, "writescrn")) {
            stmt = new_stmt(S_EXPR, start.line, start.column);
            Expr *call = new_expr(E_CALL, start.line, start.column);
            Expr *callee = new_expr(E_VARIABLE, start.line, start.column);
            callee->as.name = copy_range("writescrn", 9);
            call->as.call.callee = callee;
            expect(p, T_OUTPUT, "expected >^ after writescrn");
            call->as.call.args = malloc(sizeof(*call->as.call.args));
            if (!call->as.call.args) { fputs("out of memory\n", stderr); exit(2); }
            call->as.call.args[0] = parse_expression(p, 1);
            call->as.call.count = 1;
            stmt->as.expression = call;
        } else if (match_keyword(p, "errstate")) {
            stmt = new_stmt(S_ERROR_OUTPUT, start.line, start.column);
            expect(p, T_ERROR_OUTPUT, "expected <^ after errstate");
            stmt->as.expression = parse_expression(p, 1);
        } else if (match_keyword(p, "memdesig")) {
            Token name = *peek(p);
            if (!match(p, T_CUSTOM) && !match(p, T_NAME)) report_error(peek(p)->line, "expected a variable name after memdesig");
            else name = *previous(p);
            stmt = new_stmt(S_MEMORY, start.line, start.column); stmt->as.memory.name = name.text;
            if (!match(p, T_COMMA) && !match(p, T_ASSIGN)) report_error(peek(p)->line, "expected ',' before memory size");
            stmt->as.memory.size = parse_expression(p, 1);
        } else if (match_keyword(p, "import")) {
            stmt = new_stmt(S_IMPORT, start.line, start.column);
            Token path = *peek(p);
            if (!expect(p, T_STRING, "expected a quoted .ysrc module path after import")) {
                if (check_only) { synchronize_parser(p); continue; }
                break;
            }
            stmt->as.import_stmt.path = path.text;
            expect_keyword(p, "as");
            Token alias = *peek(p);
            if (!match(p, T_NAME) && !match(p, T_CUSTOM)) {
                report_error_at(peek(p)->line, peek(p)->column, "expected a module alias after as");
                if (check_only) { synchronize_parser(p); continue; }
                break;
            }
            stmt->as.import_stmt.alias = alias.text;
        } else if (match_keyword(p, "export")) {
            Token name = *peek(p);
            if (!match(p, T_NAME) && !match(p, T_CUSTOM)) {
                report_error_at(peek(p)->line, peek(p)->column, "expected a name after export");
                if (check_only) { synchronize_parser(p); continue; }
                break;
            }
            stmt = new_stmt(S_EXPORT, start.line, start.column);
            stmt->as.export_name = name.text;
        } else if (match(p, T_LIBINC)) {
            stmt = new_stmt(S_INCLUDE, start.line, start.column);
            stmt->as.expression = parse_expression(p, 1);
        } else if (match(p, T_EMBEDDED_LIBRARY)) {
            stmt = new_stmt(S_EMBEDDED_INCLUDE, start.line, start.column);
            stmt->as.embedded_library = previous(p)->text;
        } else if (match(p, T_ENTRYUSE)) {
            stmt = new_stmt(S_ENTRYUSE, start.line, start.column);
            stmt->as.entry_library = previous(p)->text;
        } else if (match(p, T_ADEQUIT)) {
            stmt = new_stmt(S_ADEQUIT, start.line, start.column);
            stmt->as.expression = new_expr(E_VALUE, start.line, start.column);
            stmt->as.expression->as.value.kind = V_STRING;
            stmt->as.expression->as.value.as.string = previous(p)->text;
        } else if (peek(p)->kind == T_CUSTOM || peek(p)->kind == T_NAME) {
            Token name = *peek(p); ++p->at;
            if (match(p, T_ASSIGN)) {
                stmt = new_stmt(S_ASSIGN, start.line, start.column); stmt->as.variable.name = name.text;
                stmt->as.variable.value = parse_expression(p, 1);
            } else {
                --p->at;
                stmt = new_stmt(S_EXPR, start.line, start.column); stmt->as.expression = parse_expression(p, 1);
            }
        } else {
            report_error(peek(p)->line, "unexpected token at start of statement");
            if (check_only) { synchronize_parser(p); continue; }
            break;
        }
        if (stmt) { *tail = stmt; tail = &stmt->next; }
        expect(p, T_SEMI, "expected ';' after statement");
        if (p->at == before) {
            report_error(peek(p)->line, "parser made no progress");
            if (check_only) {
                if (peek(p)->kind != T_EOF) ++p->at;
                synchronize_parser(p);
                continue;
            }
            break;
        }
    }
    return head;
}

static Stmt *parse_block(Parser *p, bool stop_at_else) {
    return parse_block_mode(p, stop_at_else, false);
}

static Env *new_env(Env *parent) { Env *env = calloc(1, sizeof(*env)); if (!env) exit(2); env->parent = parent; return env; }

static bool run_source(const char *source, const char *path, Env *env);

static bool env_has_entry(Env *env, const char *name) {
    for (Env *scope = env; scope; scope = scope->parent) {
        if (strcmp(name, "ytdio") == 0 && scope->entry_ytdio) return true;
        if (strcmp(name, "ytderr") == 0 && scope->entry_ytderr) return true;
        if (strcmp(name, "oxy") == 0 && scope->entry_oxy) return true;
    }
    return false;
}

static char *entry_basename(const char *path) {
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
#ifdef _WIN32
    const char *windows_base = strrchr(base, '\\');
    if (windows_base) base = windows_base + 1;
#endif
    size_t length = strlen(base);
    if (length <= 4 || strcmp(base + length - 4, ".hly") != 0) return NULL;
    return copy_range(base, length - 4);
}

static Value nil_value(void) { return (Value){ .kind = V_NIL }; }

static Value *find_value(Env *env, const char *name) {
    for (Env *scope = env; scope; scope = scope->parent)
        for (size_t i = 0; i < scope->count; ++i)
            if (strcmp(scope->names[i], name) == 0) return &scope->values[i];
    return NULL;
}

static unsigned char *find_number_type(Env *env, const char *name) {
    for (Env *scope = env; scope; scope = scope->parent)
        for (size_t i = 0; i < scope->count; ++i)
            if (strcmp(scope->names[i], name) == 0) return &scope->number_types[i];
    return NULL;
}

static bool valid_number_type(Value value, unsigned char number_type) {
    if (number_type == 0) return true;
    if (value.kind != V_NUMBER || !isfinite(value.as.number)) return false;
    return number_type != 1 || floor(value.as.number) == value.as.number;
}

static void define_value_typed(Env *env, const char *name, Value value, unsigned char number_type) {
    for (size_t i = 0; i < env->count; ++i) if (strcmp(env->names[i], name) == 0) {
        env->values[i] = value;
        if (number_type) env->number_types[i] = number_type;
        return;
    }
    if (env->count == env->capacity) {
        env->capacity = env->capacity ? env->capacity * 2 : 8;
        env->names = realloc(env->names, env->capacity * sizeof(char *));
        env->values = realloc(env->values, env->capacity * sizeof(Value));
        env->number_types = realloc(env->number_types, env->capacity * sizeof(unsigned char));
    }
    env->names[env->count] = (char *)name;
    env->values[env->count] = value;
    env->number_types[env->count] = number_type;
    ++env->count;
}

static void define_value(Env *env, const char *name, Value value) {
    define_value_typed(env, name, value, 0);
}


static bool is_builtin_name(const char *name) {
    static const char *const names[] = {
        "list","listget","listset","listpush","listpop","array","arrayget","arrayset","isarray","table","tableget","tableset","tablehas","tablekeys","islist","istable",
        "memread","memwrite","tostring","input","y_console_write","type","tonumber","length",
        "abs","sqrt","floor","ceil","round","pow","min","max","sin","cos",
        "tan","log","exp","sign","isnumber","isstring","isboolean","isvoid",
        "upper","lower","contains","startswith","endswith","substring","replace",
        "repeat","reverse","charat","isfinite","isnan","hypot","atan2","radians",
        "degrees","sum","average","clamp","lerp","timeo",
        "readfile","writefile","appendfile","fileexists","raise",
        "coroutine","resume","iscoroutine","coroutinedone"
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        if (strcmp(name, names[i]) == 0) return true;
    return false;
}

/* Labels are function-scoped, including labels nested in branch and loop bodies. */
static size_t count_labels_named(Stmt *stmt, const char *name) {
    size_t count = 0;
    for (Stmt *s = stmt; s; s = s->next) {
        switch (s->kind) {
            case S_LABEL:
                if (strcmp(s->as.label.name, name) == 0) ++count;
                count += count_labels_named(s->as.label.body, name);
                break;
            case S_IF:
                count += count_labels_named(s->as.conditional.yes, name);
                count += count_labels_named(s->as.conditional.no, name);
                break;
            case S_WHILE:
                count += count_labels_named(s->as.loop.body, name);
                break;
            case S_LPDO:
                count += count_labels_named(s->as.for_loop.body, name);
                break;
            case S_TRY:
                count += count_labels_named(s->as.try_stmt.body, name);
                count += count_labels_named(s->as.try_stmt.handler, name);
                count += count_labels_named(s->as.try_stmt.finally_body, name);
                break;
            default:
                break;
        }
    }
    return count;
}

static void validate_label_references(Stmt *stmt, Stmt *function_body) {
    for (Stmt *s = stmt; s; s = s->next) {
        if (s->kind == S_GOTO &&
            count_labels_named(function_body, s->as.goto_name) == 0) {
            char message[256];
            snprintf(message, sizeof(message), "undefined label '%s' in function", s->as.goto_name);
            report_error_at(s->line, s->column, message);
        } else if (s->kind == S_LABEL &&
                   count_labels_named(function_body, s->as.label.name) > 1) {
            char message[256];
            snprintf(message, sizeof(message), "duplicate label '%s' in function", s->as.label.name);
            report_error_at(s->line, s->column, message);
        }

        switch (s->kind) {
            case S_LABEL:
                validate_label_references(s->as.label.body, function_body);
                break;
            case S_IF:
                validate_label_references(s->as.conditional.yes, function_body);
                validate_label_references(s->as.conditional.no, function_body);
                break;
            case S_WHILE:
                validate_label_references(s->as.loop.body, function_body);
                break;
            case S_LPDO:
                validate_label_references(s->as.for_loop.body, function_body);
                break;
            case S_TRY:
                validate_label_references(s->as.try_stmt.body, function_body);
                validate_label_references(s->as.try_stmt.handler, function_body);
                validate_label_references(s->as.try_stmt.finally_body, function_body);
                break;
            default:
                break;
        }
    }
}

/* Static name analysis: it deliberately does not evaluate expressions or run code. */
static void analyze_expression(Expr *expr, Env *scope);

static void analyze_statements(Stmt *stmt, Env *scope) {
    /* Register procedure names first, so mutually-referencing procedures work. */
    for (Stmt *s = stmt; s; s = s->next) {
        if (s->kind == S_FUNCTION) {
            Value function = { .kind = V_FUNCTION };
            define_value(scope, s->as.function.name, function);
        }
    }
    for (Stmt *s = stmt; s; s = s->next) {
        switch (s->kind) {
            case S_LOCAL:
                if (s->as.variable.value) analyze_expression(s->as.variable.value, scope);
                define_value(scope, s->as.variable.name, nil_value());
                break;
            case S_ASSIGN:
                analyze_expression(s->as.variable.value, scope);
                if (!find_value(scope, s->as.variable.name))
                    define_value(scope, s->as.variable.name, nil_value());
                break;
            case S_EXPR:
                analyze_expression(s->as.expression, scope);
                break;
            case S_ERROR_OUTPUT:
                if (!env_has_entry(scope, "ytderr"))
                    report_error_at(s->line, s->column, "errstate requires !#entryuse <ytderr.hly>");
                analyze_expression(s->as.expression, scope);
                break;
            case S_MEMORY:
                analyze_expression(s->as.memory.size, scope);
                if (!find_value(scope, s->as.memory.name))
                    define_value(scope, s->as.memory.name, nil_value());
                break;
            case S_STAT:
                analyze_expression(s->as.expression, scope);
                break;
            case S_LABEL:
                if (!env_has_entry(scope, "oxy")) report_error_at(s->line, s->column, "labels require !#entryuse <oxy.hly>");
                analyze_statements(s->as.label.body, scope);
                break;
            case S_GOTO:
                if (!env_has_entry(scope, "oxy")) report_error_at(s->line, s->column, "oxy jumps require !#entryuse <oxy.hly>");
                break;
            case S_FUNCTION: {
                validate_label_references(s->as.function.body, s->as.function.body);
                Env *function_scope = new_env(scope);
                for (size_t i = 0; i < s->as.function.count; ++i)
                    define_value(function_scope, s->as.function.params[i], nil_value());
                analyze_statements(s->as.function.body, function_scope);
                break;
            }
            case S_RETURN:
                if (s->as.returned.value) analyze_expression(s->as.returned.value, scope);
                break;
            case S_YIELD:
                if (s->as.yielded) analyze_expression(s->as.yielded, scope);
                break;
            case S_IF:
                analyze_expression(s->as.conditional.condition, scope);
                /* Branches execute in the current runtime environment. */
                analyze_statements(s->as.conditional.yes, scope);
                analyze_statements(s->as.conditional.no, scope);
                break;
            case S_WHILE:
                analyze_expression(s->as.loop.condition, scope);
                /* Loop bodies also execute in the current environment. */
                analyze_statements(s->as.loop.body, scope);
                break;
            case S_LPDO:
                if (s->as.for_loop.initializer)
                    analyze_statements(s->as.for_loop.initializer, scope);
                analyze_expression(s->as.for_loop.condition, scope);
                analyze_statements(s->as.for_loop.body, scope);
                analyze_statements(s->as.for_loop.update, scope);
                break;
            case S_INCLUDE: case S_ADEQUIT:
                /* Their paths are expressions; imports are not executed by analysis. */
                analyze_expression(s->as.expression, scope);
                break;
            case S_IMPORT:
                define_value(scope, s->as.import_stmt.alias, nil_value());
                break;
            case S_EXPORT:
                if (scope->parent)
                    report_error_at(s->line, s->column, "export declarations are only allowed at module scope");
                else if (!find_value(scope, s->as.export_name)) {
                    char message[256];
                    snprintf(message, sizeof(message), "cannot export undefined name '%s'", s->as.export_name);
                    report_error_at(s->line, s->column, message);
                }
                break;
            case S_TRY: {
                analyze_statements(s->as.try_stmt.body, scope);
                if (s->as.try_stmt.handler) {
                    Env *handler_scope = new_env(scope);
                    define_value(handler_scope, s->as.try_stmt.name, nil_value());
                    analyze_statements(s->as.try_stmt.handler, handler_scope);
                }
                analyze_statements(s->as.try_stmt.finally_body, scope);
                break;
            }
            case S_ENTRYUSE: {
                char *name = entry_basename(s->as.entry_library);
                const char *entry_source = name ? y_embedded_library(name) : NULL;
                if (!entry_source) {
                    char message[256];
                    snprintf(message, sizeof(message), "unknown embedded entry '%s'", s->as.entry_library);
                    report_error_at(s->line, s->column, message);
                } else {
                    bool already_enabled = env_has_entry(scope, name);
                    if (strcmp(name, "ytdio") == 0) scope->entry_ytdio = true;
                    if (strcmp(name, "ytderr") == 0) scope->entry_ytderr = true;
                    if (strcmp(name, "oxy") == 0) scope->entry_oxy = true;
                    if (!already_enabled)
                        run_source(entry_source, name, scope);
                }
                free(name);
                break;
            }
            case S_EMBEDDED_INCLUDE: case S_BREAK:
                break;
        }
    }
}

static void analyze_expression(Expr *expr, Env *scope) {
    if (!expr) return;
    switch (expr->kind) {
        case E_VALUE:
            break;
        case E_VARIABLE:
            if (!find_value(scope, expr->as.name)) {
                char message[256];
                snprintf(message, sizeof(message), "use of undefined name '%s'", expr->as.name);
                report_error_at(expr->line, expr->column, message);
            }
            break;
        case E_UNARY:
            analyze_expression(expr->as.unary.right, scope);
            break;
        case E_BINARY:
            if (strcmp(expr->as.binary.op, "define=") != 0)
                analyze_expression(expr->as.binary.left, scope);
            analyze_expression(expr->as.binary.right, scope);
            break;
        case E_CALL:
            if (expr->as.call.callee && expr->as.call.callee->kind == E_VARIABLE) {
                const char *name = expr->as.call.callee->as.name;
                if (strcmp(name, "input") == 0 && !env_has_entry(scope, "ytdio"))
                    report_error_at(expr->line, expr->column, "!#inptype requires !#entryuse <ytdio.hly>");
                if (strcmp(name, "writescrn") == 0 && !env_has_entry(scope, "ytdio"))
                    report_error_at(expr->line, expr->column, "writescrn requires !#entryuse <ytdio.hly>");
                if (strcmp(name, "y_console_write") == 0 && !env_has_entry(scope, "ytdio"))
                    report_error_at(expr->line, expr->column, "y_console_write requires !#entryuse <ytdio.hly>");
                if (strcmp(name, "writescrn") != 0 && !is_builtin_name(name) && !find_value(scope, name)) {
                    char message[256];
                    snprintf(message, sizeof(message), "call to undefined function '%s'", name);
                    report_error_at(expr->line, expr->column, message);
                }
            } else {
                analyze_expression(expr->as.call.callee, scope);
            }
            for (size_t i = 0; i < expr->as.call.count; ++i)
                analyze_expression(expr->as.call.args[i], scope);
            break;
    }
}

static bool truthy(Value value) { return value.kind != V_NIL && !(value.kind == V_BOOL && !value.as.boolean); }

static void write_value(FILE *out, Value value) {
    switch (value.kind) {
        case V_NIL: fputs("void", out); break;
        case V_NUMBER: if (value.as.number == floor(value.as.number)) fprintf(out, "%.0f", value.as.number); else fprintf(out, "%.15g", value.as.number); break;
        case V_STRING: fputs(value.as.string, out); break;
        case V_BOOL: fputs(value.as.boolean ? "yes" : "no", out); break;
        case V_FUNCTION: fputs("<function>", out); break;
        case V_MEMORY: fprintf(out, "<memory:%zu>", value.as.memory->size); break;
        case V_LIST: fprintf(out, "<list:%zu>", value.as.collection->count); break;
        case V_ARRAY: fprintf(out, "<array:%zu>", value.as.collection->count); break;
        case V_TABLE: fprintf(out, "<table:%zu>", value.as.collection->count); break;
        case V_COROUTINE: fputs("<coroutine>", out); break;
    }
}

typedef struct { bool returned, broke; Value value; char *jump; } Result;
static Value evaluate(Expr *expr, Env *env);
static BytecodeProgram *compile_statement_bytecode(Stmt *statements);
static Result execute_bytecode(BytecodeProgram *program, Env *env);
static Value resume_coroutine(Coroutine *coroutine, int line);
static Result execute(Stmt *stmt, Env *env);
static Result execute_list(Stmt *stmt, Env *env);
static bool run_source(const char *source, const char *path, Env *env);

static bool number_value(Value value, double *out, int line) {
    if (value.kind != V_NUMBER) { report_error(line, "expected a number"); return false; }
    *out = value.as.number; return true;
}

/* Numeric input remains a string, but numeric operators may consume it naturally. */
static bool numeric_operand(Value value, double *out, int line) {
    if (value.kind == V_NUMBER) { *out = value.as.number; return true; }
    if (value.kind == V_STRING) {
        errno = 0;
        char *end = NULL;
        double number = strtod(value.as.string, &end);
        while (end && isspace((unsigned char)*end)) ++end;
        if (end != value.as.string && end && *end == '\0' && errno != ERANGE && isfinite(number)) {
            *out = number;
            return true;
        }
    }
    report_error(line, "expected a number or a numeric string");
    return false;
}

static Value read_input_line(int line) {
    size_t capacity = 64, length = 0;
    char *buffer = malloc(capacity);
    if (!buffer) { fputs("out of memory\n", stderr); exit(2); }
    int character;
    while ((character = getchar()) != EOF && character != '\n') {
        if (length + 1 >= capacity) {
            capacity *= 2;
            char *grown = realloc(buffer, capacity);
            if (!grown) { free(buffer); fputs("out of memory\n", stderr); exit(2); }
            buffer = grown;
        }
        buffer[length++] = (char)character;
    }
    if (character == EOF && ferror(stdin)) {
        free(buffer);
        report_error(line, "failed to read input");
        return nil_value();
    }
    if (character == EOF && length == 0) { free(buffer); return nil_value(); }
    if (length > 0 && buffer[length - 1] == '\r') --length;
    buffer[length] = '\0';
    return (Value){ .kind = V_STRING, .as.string = buffer };
}

static Value call_function(Expr *expr, Env *env) {
    bool builtin = false;
    if (expr->as.call.callee->kind == E_VARIABLE) {
        const char *name = expr->as.call.callee->as.name;
        builtin = strcmp(name, "list") == 0 || strcmp(name, "listget") == 0 ||
                  strcmp(name, "listset") == 0 || strcmp(name, "listpush") == 0 ||
                  strcmp(name, "listpop") == 0 || strcmp(name, "array") == 0 ||
                  strcmp(name, "arrayget") == 0 || strcmp(name, "arrayset") == 0 ||
                  strcmp(name, "isarray") == 0 || strcmp(name, "table") == 0 ||
                  strcmp(name, "tableget") == 0 || strcmp(name, "tableset") == 0 ||
                  strcmp(name, "tablehas") == 0 || strcmp(name, "tablekeys") == 0 ||
                  strcmp(name, "islist") == 0 || strcmp(name, "istable") == 0 ||
                  strcmp(name, "memread") == 0 || strcmp(name, "memwrite") == 0 || strcmp(name, "tostring") == 0 || strcmp(name, "input") == 0 || strcmp(name, "y_console_write") == 0 || strcmp(name, "type") == 0 || strcmp(name, "tonumber") == 0 || strcmp(name, "length") == 0 || strcmp(name, "abs") == 0 || strcmp(name, "sqrt") == 0 || strcmp(name, "floor") == 0 || strcmp(name, "ceil") == 0 || strcmp(name, "round") == 0 || strcmp(name, "pow") == 0 || strcmp(name, "min") == 0 || strcmp(name, "max") == 0 || strcmp(name, "sin") == 0 || strcmp(name, "cos") == 0 || strcmp(name, "tan") == 0 || strcmp(name, "log") == 0 || strcmp(name, "exp") == 0 || strcmp(name, "sign") == 0 || strcmp(name, "isnumber") == 0 || strcmp(name, "isstring") == 0 || strcmp(name, "isboolean") == 0 || strcmp(name, "isvoid") == 0 || strcmp(name, "upper") == 0 || strcmp(name, "lower") == 0 || strcmp(name, "contains") == 0 || strcmp(name, "startswith") == 0 || strcmp(name, "endswith") == 0 || strcmp(name, "substring") == 0 || strcmp(name, "replace") == 0 || strcmp(name, "repeat") == 0 || strcmp(name, "reverse") == 0 || strcmp(name, "charat") == 0 || strcmp(name, "isfinite") == 0 || strcmp(name, "isnan") == 0 || strcmp(name, "hypot") == 0 || strcmp(name, "atan2") == 0 || strcmp(name, "radians") == 0 || strcmp(name, "degrees") == 0 || strcmp(name, "sum") == 0 || strcmp(name, "average") == 0 || strcmp(name, "clamp") == 0 || strcmp(name, "lerp") == 0 || strcmp(name, "timeo") == 0 || strcmp(name, "readfile") == 0 || strcmp(name, "writefile") == 0 || strcmp(name, "appendfile") == 0 || strcmp(name, "fileexists") == 0 || strcmp(name, "raise") == 0 || strcmp(name, "coroutine") == 0 ||
                  strcmp(name, "resume") == 0 || strcmp(name, "iscoroutine") == 0 ||
                  strcmp(name, "coroutinedone") == 0;
    }
    Value callee = builtin ? nil_value() : evaluate(expr->as.call.callee, env);
    Value *args = expr->as.call.count ? calloc(expr->as.call.count, sizeof(Value)) : NULL;
    for (size_t i = 0; i < expr->as.call.count; ++i) args[i] = evaluate(expr->as.call.args[i], env);
    if (callee.kind == V_FUNCTION) {
        Function *function = callee.as.function;
        Env *call_env = new_env(function->closure);
        for (size_t i = 0; i < function->param_count; ++i)
            define_value(call_env, function->params[i], i < expr->as.call.count ? args[i] : nil_value());
        if (!function->bytecode) function->bytecode = compile_statement_bytecode(function->body);
        Result result = execute_bytecode(function->bytecode, call_env);
        free(args);
        return result.returned ? result.value : nil_value();
    }
    if (expr->as.call.callee->kind == E_VARIABLE) {
        const char *name = expr->as.call.callee->as.name;
        if (strcmp(name, "coroutine") == 0 && expr->as.call.count >= 1) {
            if (args[0].kind != V_FUNCTION) {
                report_error_at(expr->line, expr->column, "coroutine expects a procedure as its first argument");
            } else {
                Function *function = args[0].as.function;
                if (expr->as.call.count - 1 > function->param_count) {
                    report_error_at(expr->line, expr->column, "too many arguments for coroutine procedure");
                } else {
                    Coroutine *coroutine = calloc(1, sizeof(*coroutine));
                    if (!coroutine) { fputs("out of memory\\n", stderr); exit(2); }
                    coroutine->function = function;
                    coroutine->env = new_env(function->closure);
                    for (size_t i = 0; i < function->param_count; ++i)
                        define_value(coroutine->env, function->params[i],
                            i + 1 < expr->as.call.count ? args[i + 1] : nil_value());
                    coroutine->bytecode = function->bytecode
                        ? function->bytecode : compile_statement_bytecode(function->body);
                    Value result = { .kind = V_COROUTINE, .as.coroutine = coroutine };
                    free(args); return result;
                }
            }
        } else if (strcmp(name, "resume") == 0 && expr->as.call.count == 1) {
            if (args[0].kind != V_COROUTINE)
                report_error_at(expr->line, expr->column, "resume expects a coroutine");
            else {
                Value result = resume_coroutine(args[0].as.coroutine, expr->line);
                free(args); return result;
            }
        } else if ((strcmp(name, "iscoroutine") == 0 || strcmp(name, "coroutinedone") == 0) &&
                   expr->as.call.count == 1) {
            if (strcmp(name, "iscoroutine") == 0) {
                Value result = { .kind = V_BOOL, .as.boolean = args[0].kind == V_COROUTINE };
                free(args); return result;
            }
            if (args[0].kind != V_COROUTINE)
                report_error_at(expr->line, expr->column, "coroutinedone expects a coroutine");
            else {
                Value result = { .kind = V_BOOL, .as.boolean = args[0].as.coroutine->done };
                free(args); return result;
            }
        } else if (strcmp(name, "raise") == 0 && expr->as.call.count == 1) {
            pending_exception = args[0];
            exception_pending = true;
            free(args); return nil_value();
        } else if (strcmp(name, "list") == 0) {
            Collection *c = calloc(1, sizeof(*c));
            if (!c) { fputs("out of memory\\n", stderr); exit(2); }
            c->count = c->capacity = expr->as.call.count;
            if (c->count) {
                c->items = calloc(c->count, sizeof(Value));
                if (!c->items) { free(c); fputs("out of memory\\n", stderr); exit(2); }
                for (size_t i = 0; i < c->count; ++i) c->items[i] = args[i];
            }
            Value result = { .kind = V_LIST, .as.collection = c };
            free(args); return result;
        } else if (strcmp(name, "array") == 0 && (expr->as.call.count == 1 || expr->as.call.count == 2)) {
            double size;
            if (!number_value(args[0], &size, expr->line)) { free(args); return nil_value(); }
            if (floor(size) != size || size < 0 || size > 1000000)
                report_error_at(expr->line, expr->column, "array size must be a whole number from 0 to 1000000");
            else {
                Collection *c = calloc(1, sizeof(*c));
                if (!c) { fputs("out of memory\\n", stderr); exit(2); }
                c->count = c->capacity = (size_t)size;
                c->items = calloc(c->count ? c->count : 1, sizeof(Value));
                if (!c->items) { free(c); fputs("out of memory\\n", stderr); exit(2); }
                for (size_t i = 0; i < c->count; ++i) c->items[i] = expr->as.call.count == 2 ? args[1] : nil_value();
                Value result = { .kind = V_ARRAY, .as.collection = c };
                free(args); return result;
            }
        } else if ((strcmp(name, "isarray") == 0) && expr->as.call.count == 1) {
            Value result = { .kind = V_BOOL, .as.boolean = args[0].kind == V_ARRAY };
            free(args); return result;
        } else if ((strcmp(name, "arrayget") == 0) && expr->as.call.count == 2) {
            double index;
            if (args[0].kind != V_ARRAY || !number_value(args[1], &index, expr->line))
                report_error_at(expr->line, expr->column, "arrayget expects (array, integer index)");
            else if (floor(index) != index || index < 0 || index >= (double)args[0].as.collection->count)
                report_error_at(expr->line, expr->column, "array index out of bounds");
            else { Value result = args[0].as.collection->items[(size_t)index]; free(args); return result; }
        } else if ((strcmp(name, "arrayset") == 0) && expr->as.call.count == 3) {
            double index;
            if (args[0].kind != V_ARRAY || !number_value(args[1], &index, expr->line))
                report_error_at(expr->line, expr->column, "arrayset expects (array, integer index, value)");
            else if (floor(index) != index || index < 0 || index >= (double)args[0].as.collection->count)
                report_error_at(expr->line, expr->column, "array index out of bounds");
            else { args[0].as.collection->items[(size_t)index] = args[2]; free(args); return nil_value(); }
        } else if (strcmp(name, "table") == 0 && expr->as.call.count == 0) {
            Collection *c = calloc(1, sizeof(*c));
            if (!c) { fputs("out of memory\\n", stderr); exit(2); }
            c->table = true;
            Value result = { .kind = V_TABLE, .as.collection = c };
            free(args); return result;
        } else if ((strcmp(name, "islist") == 0 || strcmp(name, "istable") == 0) && expr->as.call.count == 1) {
            Value result = { .kind = V_BOOL, .as.boolean =
                strcmp(name, "islist") == 0 ? args[0].kind == V_LIST : args[0].kind == V_TABLE };
            free(args); return result;
        } else if (strcmp(name, "listget") == 0 && expr->as.call.count == 2) {
            double index;
            if (args[0].kind != V_LIST || !number_value(args[1], &index, expr->line))
                report_error_at(expr->line, expr->column, "listget expects (list, integer index)");
            else if (floor(index) != index || index < 0 || index >= (double)args[0].as.collection->count)
                report_error_at(expr->line, expr->column, "list index out of bounds");
            else { Value result = args[0].as.collection->items[(size_t)index]; free(args); return result; }
        } else if (strcmp(name, "listset") == 0 && expr->as.call.count == 3) {
            double index;
            if (args[0].kind != V_LIST || !number_value(args[1], &index, expr->line))
                report_error_at(expr->line, expr->column, "listset expects (list, integer index, value)");
            else if (floor(index) != index || index < 0 || index >= (double)args[0].as.collection->count)
                report_error_at(expr->line, expr->column, "list index out of bounds");
            else { args[0].as.collection->items[(size_t)index] = args[2]; free(args); return nil_value(); }
        } else if (strcmp(name, "listpush") == 0 && expr->as.call.count == 2) {
            if (args[0].kind != V_LIST) report_error_at(expr->line, expr->column, "listpush expects (list, value)");
            else {
                Collection *c = args[0].as.collection;
                if (c->count == c->capacity) {
                    size_t cap = c->capacity ? c->capacity * 2 : 8;
                    Value *grown = realloc(c->items, cap * sizeof(Value));
                    if (!grown) { fputs("out of memory\\n", stderr); exit(2); }
                    c->items = grown; c->capacity = cap;
                }
                c->items[c->count++] = args[1];
                Value result = { .kind = V_NUMBER, .as.number = (double)c->count };
                free(args); return result;
            }
        } else if (strcmp(name, "listpop") == 0 && expr->as.call.count == 1) {
            if (args[0].kind != V_LIST) report_error_at(expr->line, expr->column, "listpop expects a list");
            else {
                Collection *c = args[0].as.collection;
                if (!c->count) report_error_at(expr->line, expr->column, "cannot pop an empty list");
                else { Value result = c->items[--c->count]; free(args); return result; }
            }
        } else if ((strcmp(name, "tableget") == 0 || strcmp(name, "tablehas") == 0) && expr->as.call.count == 2) {
            if (args[0].kind != V_TABLE || args[1].kind != V_STRING)
                report_error_at(expr->line, expr->column, "tableget/tablehas expect (table, string key)");
            else {
                Collection *c = args[0].as.collection;
                size_t i = 0;
                while (i < c->count && strcmp(c->keys[i], args[1].as.string) != 0) ++i;
                if (strcmp(name, "tablehas") == 0) {
                    Value result = { .kind = V_BOOL, .as.boolean = i < c->count };
                    free(args); return result;
                }
                Value result = i < c->count ? c->items[i] : nil_value();
                free(args); return result;
            }
        } else if (strcmp(name, "tableset") == 0 && expr->as.call.count == 3) {
            if (args[0].kind != V_TABLE || args[1].kind != V_STRING)
                report_error_at(expr->line, expr->column, "tableset expects (table, string key, value)");
            else {
                Collection *c = args[0].as.collection;
                size_t i = 0;
                while (i < c->count && strcmp(c->keys[i], args[1].as.string) != 0) ++i;
                if (i == c->count) {
                    if (c->count == c->capacity) {
                        size_t cap = c->capacity ? c->capacity * 2 : 8;
                        char **keys = realloc(c->keys, cap * sizeof(char *));
                        if (!keys) { fputs("out of memory\\n", stderr); exit(2); }
                        c->keys = keys;
                        Value *items = realloc(c->items, cap * sizeof(Value));
                        if (!items) { fputs("out of memory\\n", stderr); exit(2); }
                        c->items = items; c->capacity = cap;
                    }
                    c->keys[i] = copy_range(args[1].as.string, strlen(args[1].as.string));
                    ++c->count;
                }
                c->items[i] = args[2];
                free(args); return nil_value();
            }
        } else if (strcmp(name, "tablekeys") == 0 && expr->as.call.count == 1) {
            if (args[0].kind != V_TABLE) report_error_at(expr->line, expr->column, "tablekeys expects a table");
            else {
                Collection *source = args[0].as.collection;
                Collection *keys = calloc(1, sizeof(*keys));
                if (!keys) { fputs("out of memory\\n", stderr); exit(2); }
                keys->count = keys->capacity = source->count;
                keys->items = calloc(keys->count ? keys->count : 1, sizeof(Value));
                if (!keys->items) { free(keys); fputs("out of memory\\n", stderr); exit(2); }
                for (size_t i = 0; i < keys->count; ++i)
                    keys->items[i] = (Value){ .kind = V_STRING, .as.string = copy_range(source->keys[i], strlen(source->keys[i])) };
                Value result = { .kind = V_LIST, .as.collection = keys };
                free(args); return result;
            }
        } else if (strcmp(name, "timeo") == 0) {
            double seconds = 0.0;
            if (expr->as.call.count != 1) {
                report_error_at(expr->line, expr->column, "timeo expects exactly one duration in seconds");
            } else if (number_value(args[0], &seconds, expr->line)) {
                if (!isfinite(seconds) || seconds < 0.0) {
                    report_error_at(expr->line, expr->column, "timeo duration must be a finite, non-negative number");
                } else if (seconds > (double)INT_MAX) {
                    report_error_at(expr->line, expr->column, "timeo duration exceeds the supported maximum");
                } else {
#ifdef _WIN32
                    double remaining_ms = ceil(seconds * 1000.0);
                    while (remaining_ms > 0.0) {
                        DWORD chunk = remaining_ms > 4294967295.0 ? 0xFFFFFFFFu : (DWORD)remaining_ms;
                        Sleep(chunk);
                        remaining_ms -= (double)chunk;
                    }
#else
                    struct timespec request;
                    double whole = floor(seconds);
                    request.tv_sec = (time_t)whole;
                    request.tv_nsec = (long)((seconds - whole) * 1000000000.0);
                    while (nanosleep(&request, &request) == -1) {
                        if (errno != EINTR) {
                            report_error_at(expr->line, expr->column, "timeo could not complete the requested pause");
                            break;
                        }
                    }
#endif
                    if (!failed) { free(args); return nil_value(); }
                }
            }
        } else if (strcmp(name, "y_console_write") == 0) {
            if (!env_has_entry(env, "ytdio")) {
                report_error_at(expr->line, expr->column, "y_console_write requires !#entryuse <ytdio.hly>");
            } else if (expr->as.call.count != 1) {
                report_error_at(expr->line, expr->column, "y_console_write expects exactly one value");
            } else {
                write_value(stdout, args[0]);
                fputc('\n', stdout);
                fflush(stdout);
                free(args);
                return nil_value();
            }
        } else if (strcmp(name, "input") == 0) {
            if (!env_has_entry(env, "ytdio"))
                report_error_at(expr->line, expr->column, "!#inptype requires !#entryuse <ytdio.hly>");
            else if (expr->as.call.count > 1) report_error_at(expr->line, expr->column, "input expects zero arguments or one prompt string");
            else if (expr->as.call.count == 1 && args[0].kind != V_STRING) report_error_at(expr->line, expr->column, "input prompt must be a string");
            else {
                if (expr->as.call.count == 1) {
                    fputs(args[0].as.string, stdout);
                    fflush(stdout);
                }
                Value result = read_input_line(expr->line);
                free(args);
                return result;
            }
        } else if ((strcmp(name, "isnumber") == 0 || strcmp(name, "isstring") == 0 ||
                    strcmp(name, "isboolean") == 0 || strcmp(name, "isvoid") == 0) && expr->as.call.count == 1) {
            bool matches = strcmp(name, "isnumber") == 0 ? args[0].kind == V_NUMBER :
                           strcmp(name, "isstring") == 0 ? args[0].kind == V_STRING :
                           strcmp(name, "isboolean") == 0 ? args[0].kind == V_BOOL : args[0].kind == V_NIL;
            Value result = { .kind = V_BOOL, .as.boolean = matches };
            free(args); return result;
        } else if ((strcmp(name, "upper") == 0 || strcmp(name, "lower") == 0) && expr->as.call.count == 1) {
            if (args[0].kind != V_STRING) report_error_at(expr->line, expr->column, "upper/lower expects a string");
            else {
                size_t n = strlen(args[0].as.string);
                char *converted = copy_range(args[0].as.string, n);
                for (size_t i = 0; i < n; ++i)
                    converted[i] = (char)(strcmp(name, "upper") == 0 ?
                        toupper((unsigned char)converted[i]) : tolower((unsigned char)converted[i]));
                Value result = { .kind = V_STRING, .as.string = converted };
                free(args); return result;
            }
        } else if ((strcmp(name, "contains") == 0 || strcmp(name, "startswith") == 0 || strcmp(name, "endswith") == 0) && expr->as.call.count == 2) {
            if (args[0].kind != V_STRING || args[1].kind != V_STRING) report_error_at(expr->line, expr->column, "string predicates expect two strings");
            else {
                const char *source = args[0].as.string, *part = args[1].as.string;
                size_t source_length = strlen(source), part_length = strlen(part);
                bool matches = strcmp(name, "contains") == 0 ? strstr(source, part) != NULL :
                               strcmp(name, "startswith") == 0 ? part_length <= source_length && strncmp(source, part, part_length) == 0 :
                               part_length <= source_length && strcmp(source + source_length - part_length, part) == 0;
                Value result = { .kind = V_BOOL, .as.boolean = matches };
                free(args); return result;
            }
        } else if (strcmp(name, "substring") == 0 && (expr->as.call.count == 2 || expr->as.call.count == 3)) {
            double start_number, count_number = -1;
            if (args[0].kind != V_STRING || !number_value(args[1], &start_number, expr->line) ||
                (expr->as.call.count == 3 && !number_value(args[2], &count_number, expr->line))) {
                if (args[0].kind != V_STRING) report_error_at(expr->line, expr->column, "substring expects a string and numeric indexes");
            } else {
                size_t source_length = strlen(args[0].as.string);
                if (floor(start_number) != start_number || start_number < -(double)source_length || start_number > (double)source_length ||
                    (expr->as.call.count == 3 && (floor(count_number) != count_number || count_number < 0))) {
                    report_error_at(expr->line, expr->column, "substring indexes must be whole numbers within the string");
                } else {
                    long start = (long)start_number;
                    if (start < 0) start += (long)source_length;
                    size_t available = source_length - (size_t)start;
                    size_t count = expr->as.call.count == 3 && count_number < (double)available ? (size_t)count_number : available;
                    Value result = { .kind = V_STRING, .as.string = copy_range(args[0].as.string + start, count) };
                    free(args); return result;
                }
            }
        } else if (strcmp(name, "charat") == 0 && expr->as.call.count == 2) {
            double index_number;
            if (args[0].kind != V_STRING || !number_value(args[1], &index_number, expr->line)) {
                if (args[0].kind != V_STRING) report_error_at(expr->line, expr->column, "charat expects a string and an index");
            } else {
                size_t source_length = strlen(args[0].as.string);
                if (floor(index_number) != index_number || index_number < -(double)source_length || index_number >= (double)source_length) report_error_at(expr->line, expr->column, "charat index is outside the string");
                else {
                    long index = (long)index_number;
                    if (index < 0) index += (long)source_length;
                    Value result = { .kind = V_STRING, .as.string = copy_range(args[0].as.string + index, 1) };
                    free(args); return result;
                }
            }
        } else if (strcmp(name, "replace") == 0 && expr->as.call.count == 3) {
            if (args[0].kind != V_STRING || args[1].kind != V_STRING || args[2].kind != V_STRING) report_error_at(expr->line, expr->column, "replace expects three strings");
            else {
                const char *source = args[0].as.string, *needle = args[1].as.string, *replacement = args[2].as.string;
                size_t source_length = strlen(source), needle_length = strlen(needle), replacement_length = strlen(replacement), occurrences = 0;
                if (needle_length == 0) report_error_at(expr->line, expr->column, "replace search text cannot be empty");
                else if (source_length > 16777216u) report_error_at(expr->line, expr->column, "replace source exceeds 16 MiB");
                else {
                    for (const char *scan = source; (scan = strstr(scan, needle)) != NULL; scan += needle_length) ++occurrences;
                    size_t output_length = source_length;
                    if (replacement_length >= needle_length) {
                        size_t growth = replacement_length - needle_length;
                        if (growth && occurrences > (16777216u - source_length) / growth) output_length = 16777217u;
                        else output_length += occurrences * growth;
                    } else output_length -= occurrences * (needle_length - replacement_length);
                    if (output_length > 16777216u) report_error_at(expr->line, expr->column, "replace result exceeds 16 MiB");
                    else {
                        char *output = malloc(output_length + 1);
                        if (!output) { fputs("out of memory\n", stderr); exit(2); }
                        const char *scan = source;
                        char *write = output;
                        const char *match;
                        while ((match = strstr(scan, needle)) != NULL) {
                            size_t prefix = (size_t)(match - scan);
                            memcpy(write, scan, prefix); write += prefix;
                            memcpy(write, replacement, replacement_length); write += replacement_length;
                            scan = match + needle_length;
                        }
                        size_t tail = strlen(scan); memcpy(write, scan, tail); write += tail; *write = '\0';
                        Value result = { .kind = V_STRING, .as.string = output };
                        free(args); return result;
                    }
                }
            }
        } else if (strcmp(name, "repeat") == 0 && expr->as.call.count == 2) {
            double count_number;
            if (args[0].kind != V_STRING || !number_value(args[1], &count_number, expr->line)) {
                if (args[0].kind != V_STRING) report_error_at(expr->line, expr->column, "repeat expects a string and a count");
            } else {
                size_t source_length = strlen(args[0].as.string);
                if (floor(count_number) != count_number || count_number < 0 || count_number > 1000000 ||
                    (source_length && count_number > 16777216.0 / (double)source_length)) report_error_at(expr->line, expr->column, "repeat count or result size is out of range");
                else {
                    size_t count = (size_t)count_number, output_length = source_length * count;
                    char *output = malloc(output_length + 1);
                    if (!output) { fputs("out of memory\n", stderr); exit(2); }
                    for (size_t i = 0; i < count; ++i) memcpy(output + i * source_length, args[0].as.string, source_length);
                    output[output_length] = '\0';
                    Value result = { .kind = V_STRING, .as.string = output };
                    free(args); return result;
                }
            }
        } else if (strcmp(name, "reverse") == 0 && expr->as.call.count == 1) {
            if (args[0].kind != V_STRING) report_error_at(expr->line, expr->column, "reverse expects a string");
            else {
                size_t n = strlen(args[0].as.string);
                char *output = copy_range(args[0].as.string, n);
                for (size_t i = 0; i < n / 2; ++i) { char swap = output[i]; output[i] = output[n - i - 1]; output[n - i - 1] = swap; }
                Value result = { .kind = V_STRING, .as.string = output };
                free(args); return result;
            }
        } else if ((strcmp(name, "isfinite") == 0 || strcmp(name, "isnan") == 0) && expr->as.call.count == 1) {
            if (args[0].kind != V_NUMBER) report_error_at(expr->line, expr->column, "isfinite/isnan expects a number");
            else {
                Value result = { .kind = V_BOOL, .as.boolean = strcmp(name, "isfinite") == 0 ? isfinite(args[0].as.number) : isnan(args[0].as.number) };
                free(args); return result;
            }
        } else if ((strcmp(name, "sum") == 0 || strcmp(name, "average") == 0) && expr->as.call.count > 0) {
            double total = 0;
            for (size_t i = 0; i < expr->as.call.count; ++i) {
                double number;
                if (!number_value(args[i], &number, expr->line)) { free(args); return nil_value(); }
                total += number;
            }
            if (!isfinite(total)) report_error_at(expr->line, expr->column, "sum/average produced a non-finite result");
            else {
                Value result = { .kind = V_NUMBER, .as.number = strcmp(name, "average") == 0 ? total / (double)expr->as.call.count : total };
                free(args); return result;
            }
        } else if (strcmp(name, "clamp") == 0 && expr->as.call.count == 3) {
            double value, low, high;
            if (!number_value(args[0], &value, expr->line) || !number_value(args[1], &low, expr->line) ||
                !number_value(args[2], &high, expr->line)) { free(args); return nil_value(); }
            if (low > high) report_error_at(expr->line, expr->column, "clamp lower bound exceeds upper bound");
            else {
                Value result = { .kind = V_NUMBER, .as.number = fmin(fmax(value, low), high) };
                free(args); return result;
            }
        } else if (strcmp(name, "lerp") == 0 && expr->as.call.count == 3) {
            double from, to, amount;
            if (!number_value(args[0], &from, expr->line) || !number_value(args[1], &to, expr->line) ||
                !number_value(args[2], &amount, expr->line)) { free(args); return nil_value(); }
            Value result = { .kind = V_NUMBER, .as.number = from + (to - from) * amount };
            free(args); return result;
        } else if (strcmp(name, "type") == 0 && expr->as.call.count == 1) {
            const char *type_name = "void";
            switch (args[0].kind) {
                case V_NIL: type_name = "void"; break;
                case V_NUMBER: type_name = "number"; break;
                case V_STRING: type_name = "string"; break;
                case V_BOOL: type_name = "boolean"; break;
                case V_FUNCTION: type_name = "function"; break;
                case V_MEMORY: type_name = "memory"; break;
                case V_LIST: type_name = "list"; break;
                case V_ARRAY: type_name = "array"; break;
                case V_TABLE: type_name = "table"; break;
                case V_COROUTINE: type_name = "coroutine"; break;
            }
            Value result = { .kind = V_STRING, .as.string = copy_range(type_name, strlen(type_name)) };
            free(args); return result;
        } else if (strcmp(name, "length") == 0 && expr->as.call.count == 1) {
            if (args[0].kind != V_STRING && args[0].kind != V_LIST && args[0].kind != V_ARRAY && args[0].kind != V_TABLE)
                report_error_at(expr->line, expr->column, "length expects a string, list, or table");
            else {
                double count = args[0].kind == V_STRING ? (double)strlen(args[0].as.string) :
                               (double)args[0].as.collection->count;
                Value result = { .kind = V_NUMBER, .as.number = count };
                free(args); return result;
            }
        } else if (strcmp(name, "tonumber") == 0 && expr->as.call.count == 1) {
            if (args[0].kind == V_NUMBER) { Value result = args[0]; free(args); return result; }
            if (args[0].kind != V_STRING) report_error_at(expr->line, expr->column, "tonumber expects a string or number");
            else {
                char *end = NULL;
                errno = 0;
                double parsed = strtod(args[0].as.string, &end);
                while (end && isspace((unsigned char)*end)) ++end;
                if (errno == ERANGE || end == args[0].as.string || !end || *end) report_error_at(expr->line, expr->column, "tonumber could not parse the string");
                else { Value result = { .kind = V_NUMBER, .as.number = parsed }; free(args); return result; }
            }
        } else if ((strcmp(name, "abs") == 0 || strcmp(name, "sqrt") == 0 ||
                    strcmp(name, "floor") == 0 || strcmp(name, "ceil") == 0 ||
                    strcmp(name, "round") == 0 || strcmp(name, "sin") == 0 ||
                    strcmp(name, "cos") == 0 || strcmp(name, "tan") == 0 ||
                    strcmp(name, "log") == 0 || strcmp(name, "exp") == 0 || strcmp(name, "sign") == 0) && expr->as.call.count == 1) {
            double x;
            if (!number_value(args[0], &x, expr->line)) { free(args); return nil_value(); }
            double result_number = x;
            if (strcmp(name, "abs") == 0) result_number = fabs(x);
            else if (strcmp(name, "sqrt") == 0) result_number = sqrt(x);
            else if (strcmp(name, "floor") == 0) result_number = floor(x);
            else if (strcmp(name, "ceil") == 0) result_number = ceil(x);
            else if (strcmp(name, "round") == 0) result_number = round(x);
            else if (strcmp(name, "sin") == 0) result_number = sin(x);
            else if (strcmp(name, "cos") == 0) result_number = cos(x);
            else if (strcmp(name, "tan") == 0) result_number = tan(x);
            else if (strcmp(name, "log") == 0) result_number = log(x);
            else if (strcmp(name, "exp") == 0) result_number = exp(x);
            else if (strcmp(name, "sign") == 0) result_number = (x > 0) - (x < 0);
            if (!isfinite(result_number)) report_error_at(expr->line, expr->column, "math function produced a non-finite result");
            else { Value result = { .kind = V_NUMBER, .as.number = result_number }; free(args); return result; }
        } else if ((strcmp(name, "hypot") == 0 || strcmp(name, "atan2") == 0) && expr->as.call.count == 2) {
            double x, y;
            if (!number_value(args[0], &x, expr->line) || !number_value(args[1], &y, expr->line)) { free(args); return nil_value(); }
            double result_number = strcmp(name, "hypot") == 0 ? hypot(x, y) : atan2(x, y);
            if (!isfinite(result_number)) report_error_at(expr->line, expr->column, "math function produced a non-finite result");
            else { Value result = { .kind = V_NUMBER, .as.number = result_number }; free(args); return result; }
        } else if ((strcmp(name, "radians") == 0 || strcmp(name, "degrees") == 0) && expr->as.call.count == 1) {
            double angle;
            if (!number_value(args[0], &angle, expr->line)) { free(args); return nil_value(); }
            double result_number = strcmp(name, "radians") == 0 ? angle * (3.14159265358979323846 / 180.0) : angle * (180.0 / 3.14159265358979323846);
            if (!isfinite(result_number)) report_error_at(expr->line, expr->column, "angle conversion produced a non-finite result");
            else {
            Value result = { .kind = V_NUMBER, .as.number = result_number };
            free(args); return result;
            }
        } else if ((strcmp(name, "pow") == 0 || strcmp(name, "min") == 0 || strcmp(name, "max") == 0) && expr->as.call.count == 2) {
            double x, y;
            if (!number_value(args[0], &x, expr->line) || !number_value(args[1], &y, expr->line)) { free(args); return nil_value(); }
            double result_number = strcmp(name, "pow") == 0 ? pow(x, y) :
                                   (strcmp(name, "min") == 0 ? fmin(x, y) : fmax(x, y));
            if (!isfinite(result_number)) report_error_at(expr->line, expr->column, "math function produced a non-finite result");
            else { Value result = { .kind = V_NUMBER, .as.number = result_number }; free(args); return result; }
        } else if (strcmp(name, "memread") == 0 && expr->as.call.count == 2) {
            double index;
            if (args[0].kind != V_MEMORY || !number_value(args[1], &index, expr->line)) report_error_at(expr->line, expr->column, "memread expects (memory, index)");
            else if (index < 0 || index >= (double)args[0].as.memory->size || floor(index) != index) report_error_at(expr->line, expr->column, "memory index out of bounds");
            else {
                unsigned char byte;
                memory_read(args[0].as.memory, (size_t)index, &byte);
                Value result = { .kind = V_NUMBER, .as.number = byte };
                free(args); return result;
            }
        } else if (strcmp(name, "memwrite") == 0 && expr->as.call.count == 3) {
            double index, byte;
            if (args[0].kind != V_MEMORY || !number_value(args[1], &index, expr->line) || !number_value(args[2], &byte, expr->line)) report_error_at(expr->line, expr->column, "memwrite expects (memory, index, byte)");
            else if (index < 0 || index >= (double)args[0].as.memory->size || floor(index) != index || byte < 0 || byte > 255 || floor(byte) != byte) report_error_at(expr->line, expr->column, "memwrite index or byte is out of range");
            else {
                memory_write(args[0].as.memory, (size_t)index, (unsigned char)byte);
                free(args); return nil_value();
            }
        } else if (strcmp(name, "fileexists") == 0 && expr->as.call.count == 1) {
            if (args[0].kind != V_STRING) report_error_at(expr->line, expr->column, "fileexists expects one path string");
            else {
                FILE *file = fopen(args[0].as.string, "rb");
                bool exists = file != NULL;
                if (file) fclose(file);
                Value result = { .kind = V_BOOL, .as.boolean = exists };
                free(args); return result;
            }
        } else if ((strcmp(name, "writefile") == 0 || strcmp(name, "appendfile") == 0) && expr->as.call.count == 2) {
            if (args[0].kind != V_STRING || args[1].kind != V_STRING) {
                report_error_at(expr->line, expr->column, "writefile/appendfile expect a path string and a content string");
            } else {
                FILE *file = fopen(args[0].as.string, strcmp(name, "writefile") == 0 ? "wb" : "ab");
                if (!file) report_error_at(expr->line, expr->column, "could not open file for writing");
                else {
                    size_t length = strlen(args[1].as.string);
                    bool ok = fwrite(args[1].as.string, 1, length, file) == length;
                    if (fclose(file) != 0) ok = false;
                    if (!ok) report_error_at(expr->line, expr->column, "failed while writing file");
                    else { free(args); return nil_value(); }
                }
            }
        } else if (strcmp(name, "readfile") == 0 && expr->as.call.count == 1) {
            if (args[0].kind != V_STRING) report_error_at(expr->line, expr->column, "readfile expects one path string");
            else {
                FILE *file = fopen(args[0].as.string, "rb");
                if (!file) report_error_at(expr->line, expr->column, "could not open file for reading");
                else if (fseek(file, 0, SEEK_END) != 0) {
                    fclose(file); report_error_at(expr->line, expr->column, "could not determine file size");
                } else {
                    long size = ftell(file);
                    if (size < 0 || size > 16777216 || fseek(file, 0, SEEK_SET) != 0) {
                        fclose(file); report_error_at(expr->line, expr->column, "file is too large or could not be read");
                    } else {
                        char *contents = malloc((size_t)size + 1);
                        if (!contents) { fclose(file); fputs("out of memory\n", stderr); exit(2); }
                        size_t got = fread(contents, 1, (size_t)size, file);
                        bool ok = got == (size_t)size && !ferror(file);
                        fclose(file);
                        if (!ok) { free(contents); report_error_at(expr->line, expr->column, "failed while reading file"); }
                        else {
                            contents[size] = '\0';
                            Value result = { .kind = V_STRING, .as.string = contents };
                            free(args); return result;
                        }
                    }
                }
            }
        } else if (strcmp(name, "tostring") == 0 && expr->as.call.count == 1) {
            char buffer[128];
            if (args[0].kind == V_STRING) { Value result = args[0]; free(args); return result; }
            if (args[0].kind == V_NUMBER) snprintf(buffer, sizeof(buffer), "%.15g", args[0].as.number);
            else if (args[0].kind == V_BOOL) snprintf(buffer, sizeof(buffer), "%s", args[0].as.boolean ? "yes" : "no");
            else snprintf(buffer, sizeof(buffer), "void");
            Value result = { .kind = V_STRING, .as.string = copy_range(buffer, strlen(buffer)) }; free(args); return result;
        }
    }
    if (!failed) report_error_at(expr->line, expr->column, "attempt to call a non-function value");
    free(args); return nil_value();
}

static Value interpolate_string(const char *source, Env *env, int line) {
    const char *scan = source;
    const char *marker = strstr(scan, "/:");
    if (!marker) return (Value){ .kind = V_STRING, .as.string = (char *)source };

    size_t capacity = strlen(source) + 32;
    size_t length = 0;
    char *result = malloc(capacity);
    if (!result) { fputs("out of memory\n", stderr); exit(2); }

    while (*scan) {
        if (scan[0] == '/' && scan[1] == ':') {
            const char *name_start = scan + 2;
            const char *end = strstr(name_start, ":/");
            if (end) {
                char *name = copy_range(name_start, (size_t)(end - name_start));
                Value *value = find_value(env, name);
                if (!value) {
                    char message[256];
                    snprintf(message, sizeof(message), "cannot interpolate undefined variable '%s'", name);
                    report_error_at(line, 1, message);
                    free(name);
                    free(result);
                    return nil_value();
                }
                char number[128];
                const char *insert = number;
                switch (value->kind) {
                    case V_STRING: insert = value->as.string; break;
                    case V_NUMBER:
                        if (value->as.number == floor(value->as.number))
                            snprintf(number, sizeof(number), "%.0f", value->as.number);
                        else snprintf(number, sizeof(number), "%.15g", value->as.number);
                        break;
                    case V_BOOL: insert = value->as.boolean ? "yes" : "no"; break;
                    case V_NIL: insert = "void"; break;
                    case V_FUNCTION: insert = "<function>"; break;
                    case V_MEMORY: snprintf(number, sizeof(number), "<memory:%zu>", value->as.memory->size); break;
                    case V_LIST: snprintf(number, sizeof(number), "<list:%zu>", value->as.collection->count); break;
                    case V_ARRAY: snprintf(number, sizeof(number), "<array:%zu>", value->as.collection->count); break;
                    case V_TABLE: snprintf(number, sizeof(number), "<table:%zu>", value->as.collection->count); break;
                    case V_COROUTINE: insert = "<coroutine>"; break;
                }
                size_t part = strlen(insert);
                while (length + part + 1 > capacity) {
                    capacity *= 2;
                    char *grown = realloc(result, capacity);
                    if (!grown) { free(name); free(result); fputs("out of memory\n", stderr); exit(2); }
                    result = grown;
                }
                memcpy(result + length, insert, part);
                length += part;
                scan = end + 2;
                free(name);
                continue;
            }
        }
        if (length + 2 > capacity) {
            capacity *= 2;
            char *grown = realloc(result, capacity);
            if (!grown) { free(result); fputs("out of memory\n", stderr); exit(2); }
            result = grown;
        }
        result[length++] = *scan++;
    }
    result[length] = '\0';
    return (Value){ .kind = V_STRING, .as.string = result };
}

static Value apply_binary(Expr *expr, Value left, Value right, Env *env) {
    const char *op = expr->as.binary.op;
    if (strcmp(op, "define=") == 0) {
        if (expr->as.binary.left->kind != E_VARIABLE) {
            report_error_at(expr->line, expr->column, "define = expects a variable name on its left");
            return nil_value();
        }
        if (right.kind != V_BOOL) {
            report_error_at(expr->line, expr->column, "define = expects yes or no on its right");
            return nil_value();
        }
        bool is_declared = find_value(env, expr->as.binary.left->as.name) != NULL;
        return (Value){ .kind = V_BOOL, .as.boolean = is_declared == right.as.boolean };
    }
    if (strcmp(op, "==") == 0 || strcmp(op, "~=") == 0) {
        bool equal = left.kind == right.kind;
        if (equal && left.kind == V_NUMBER) equal = left.as.number == right.as.number;
        else if (equal && left.kind == V_STRING) equal = strcmp(left.as.string, right.as.string) == 0;
        else if (equal && left.kind == V_BOOL) equal = left.as.boolean == right.as.boolean;
        else if (equal && left.kind == V_MEMORY) equal = left.as.memory == right.as.memory;
        else if (equal && (left.kind == V_LIST || left.kind == V_ARRAY || left.kind == V_TABLE))
            equal = left.as.collection == right.as.collection;
        else if (equal && left.kind == V_COROUTINE) equal = left.as.coroutine == right.as.coroutine;
        return (Value){ .kind = V_BOOL, .as.boolean = strcmp(op, "==") == 0 ? equal : !equal };
    }
    if (strcmp(op, "..") == 0 && left.kind == V_STRING && right.kind == V_STRING) {
        size_t a_len = strlen(left.as.string), b_len = strlen(right.as.string);
        char *joined = malloc(a_len + b_len + 1);
        if (!joined) { fputs("out of memory\\n", stderr); exit(2); }
        memcpy(joined, left.as.string, a_len);
        memcpy(joined + a_len, right.as.string, b_len + 1);
        return (Value){ .kind = V_STRING, .as.string = joined };
    }
    if (strcmp(op, "+") == 0 && left.kind == V_STRING && right.kind == V_STRING) {
        size_t a = strlen(left.as.string), b = strlen(right.as.string);
        char *joined = malloc(a + b + 1);
        if (!joined) { fputs("out of memory\\n", stderr); exit(2); }
        memcpy(joined, left.as.string, a);
        memcpy(joined + a, right.as.string, b + 1);
        return (Value){ .kind = V_STRING, .as.string = joined };
    }
    double a, b;
    if (!numeric_operand(left, &a, expr->line) || !numeric_operand(right, &b, expr->line))
        return nil_value();
    if (strcmp(op, "<") == 0) return (Value){ .kind = V_BOOL, .as.boolean = a < b };
    if (strcmp(op, "<=") == 0) return (Value){ .kind = V_BOOL, .as.boolean = a <= b };
    if (strcmp(op, ">") == 0) return (Value){ .kind = V_BOOL, .as.boolean = a > b };
    if (strcmp(op, ">=") == 0) return (Value){ .kind = V_BOOL, .as.boolean = a >= b };
    if (strcmp(op, "+") == 0) return (Value){ .kind = V_NUMBER, .as.number = a + b };
    if (strcmp(op, "-") == 0) return (Value){ .kind = V_NUMBER, .as.number = a - b };
    if (strcmp(op, "*") == 0) return (Value){ .kind = V_NUMBER, .as.number = a * b };
    if (strcmp(op, "**") == 0) {
        double result = pow(a, b);
        if (!isfinite(result)) { report_error_at(expr->line, expr->column, "exponentiation produced a non-finite result"); return nil_value(); }
        return (Value){ .kind = V_NUMBER, .as.number = result };
    }
    if (strcmp(op, "/") == 0 || strcmp(op, "//") == 0 || strcmp(op, "%") == 0) {
        if (b == 0) { report_error_at(expr->line, expr->column, "division by zero"); return nil_value(); }
        if (strcmp(op, "/") == 0) return (Value){ .kind = V_NUMBER, .as.number = a / b };
        if (strcmp(op, "//") == 0) return (Value){ .kind = V_NUMBER, .as.number = floor(a / b) };
        return (Value){ .kind = V_NUMBER, .as.number = fmod(a, b) };
    }
    report_error_at(expr->line, expr->column, "unknown bytecode binary operator");
    return nil_value();
}

static void emit_bytecode(Expr *program, Expr *node, BytecodeOpcode opcode, size_t target) {
    if (program->bytecode_count == program->bytecode_capacity) {
        size_t capacity = program->bytecode_capacity ? program->bytecode_capacity * 2 : 8;
        BytecodeInstruction *grown = realloc(program->bytecode, capacity * sizeof(*grown));
        if (!grown) { fputs("out of memory\\n", stderr); exit(2); }
        program->bytecode = grown;
        program->bytecode_capacity = capacity;
    }
    program->bytecode[program->bytecode_count++] = (BytecodeInstruction){ opcode, node, NULL, target };
}

static void compile_expression_into(Expr *program, Expr *node) {
    if (!node) return;
    switch (node->kind) {
        case E_VALUE:
            emit_bytecode(program, node, BC_PUSH_VALUE, 0);
            break;
        case E_VARIABLE:
            emit_bytecode(program, node, BC_LOAD, 0);
            break;
        case E_CALL:
            emit_bytecode(program, node, BC_CALL, 0);
            break;
        case E_UNARY:
            compile_expression_into(program, node->as.unary.right);
            emit_bytecode(program, node, BC_UNARY, 0);
            break;
        case E_BINARY:
            if (strcmp(node->as.binary.op, "define=") == 0) {
                compile_expression_into(program, node->as.binary.right);
                emit_bytecode(program, node, BC_DEFINE, 0);
            } else if (strcmp(node->as.binary.op, "both") == 0 ||
                       strcmp(node->as.binary.op, "either") == 0) {
                compile_expression_into(program, node->as.binary.left);
                size_t jump = program->bytecode_count;
                emit_bytecode(program, node,
                    strcmp(node->as.binary.op, "both") == 0 ? BC_SHORT_AND : BC_SHORT_OR, 0);
                compile_expression_into(program, node->as.binary.right);
                program->bytecode[jump].target = program->bytecode_count;
            } else {
                compile_expression_into(program, node->as.binary.left);
                compile_expression_into(program, node->as.binary.right);
                emit_bytecode(program, node, BC_BINARY, 0);
            }
            break;
    }
}

static void compile_expression_bytecode(Expr *expr) {
    if (!expr || expr->bytecode_ready) return;
    compile_expression_into(expr, expr);
    emit_bytecode(expr, expr, BC_HALT, 0);
    expr->bytecode_ready = true;
}

static Value evaluate(Expr *expr, Env *env) {
    if (!expr || failed) return nil_value();
    compile_expression_bytecode(expr);
    Value *stack = calloc(expr->bytecode_count + 1, sizeof(Value));
    if (!stack) { fputs("out of memory\\n", stderr); exit(2); }
    size_t top = 0, pc = 0;
    while (pc < expr->bytecode_count && !failed && !exception_pending) {
        BytecodeInstruction instruction = expr->bytecode[pc++];
        Expr *node = instruction.expression;
        switch (instruction.opcode) {
            case BC_PUSH_VALUE:
                stack[top++] = node->as.value.kind == V_STRING
                    ? interpolate_string(node->as.value.as.string, env, node->line)
                    : node->as.value;
                break;
            case BC_LOAD: {
                Value *value = find_value(env, node->as.name);
                if (!value) report_error_at(node->line, node->column, "use of an undefined variable");
                else stack[top++] = *value;
                break;
            }
            case BC_CALL:
                stack[top++] = call_function(node, env);
                break;
            case BC_UNARY: {
                Value right = top ? stack[--top] : nil_value();
                if (strcmp(node->as.unary.op, "invert") == 0)
                    stack[top++] = (Value){ .kind = V_BOOL, .as.boolean = !truthy(right) };
                else {
                    double number;
                    if (number_value(right, &number, node->line))
                        stack[top++] = (Value){ .kind = V_NUMBER, .as.number = -number };
                    else stack[top++] = nil_value();
                }
                break;
            }
            case BC_BINARY: {
                Value right = top ? stack[--top] : nil_value();
                Value left = top ? stack[--top] : nil_value();
                stack[top++] = apply_binary(node, left, right, env);
                break;
            }
            case BC_DEFINE: {
                Value expected = top ? stack[--top] : nil_value();
                stack[top++] = apply_binary(node, nil_value(), expected, env);
                break;
            }
            case BC_SHORT_AND:
                if (!top) stack[top++] = nil_value();
                if (!truthy(stack[top - 1])) pc = instruction.target;
                else --top;
                break;
            case BC_SHORT_OR:
                if (!top) stack[top++] = nil_value();
                if (truthy(stack[top - 1])) pc = instruction.target;
                else --top;
                break;
            case BC_HALT: {
                Value result = top ? stack[top - 1] : nil_value();
                free(stack);
                return result;
            }
        }
    }
    Value result = top ? stack[top - 1] : nil_value();
    free(stack);
    return result;
}
static Result execute(Stmt *stmt, Env *env) {
    if (failed) return (Result){0};
    switch (stmt->kind) {
        case S_LOCAL: {
            Value value = stmt->as.variable.value ? evaluate(stmt->as.variable.value, env) : nil_value();
            if (!valid_number_type(value, stmt->as.variable.number_type)) {
                report_error_at(stmt->line, stmt->column,
                    stmt->as.variable.number_type == 1 ? "!#integ requires a finite whole number" :
                    "!#decim requires a finite number");
                break;
            }
            define_value_typed(env, stmt->as.variable.name, value, stmt->as.variable.number_type);
            break;
        }
        case S_ASSIGN: {
            Value value = evaluate(stmt->as.variable.value, env);
            Value *slot = find_value(env, stmt->as.variable.name);
            unsigned char *number_type = find_number_type(env, stmt->as.variable.name);
            if (number_type && !valid_number_type(value, *number_type)) {
                report_error_at(stmt->line, stmt->column,
                    *number_type == 1 ? "!#integ variables only accept finite whole numbers" :
                    "!#decim variables only accept finite numbers");
            } else if (slot) *slot = value;
            else define_value(env, stmt->as.variable.name, value);
            break;
        }
        case S_EXPR: (void)evaluate(stmt->as.expression, env); break;
        case S_ERROR_OUTPUT:
            if (!env_has_entry(env, "ytderr"))
                report_error_at(stmt->line, stmt->column, "errstate requires !#entryuse <ytderr.hly>");
            else { write_value(stderr, evaluate(stmt->as.expression, env)); fputc('\n', stderr); }
            break;
        case S_MEMORY: {
            Value size_value = evaluate(stmt->as.memory.size, env); double size;
            if (!number_value(size_value, &size, stmt->line)) break;
            if (size < 0 || size > 16777216 || floor(size) != size) { report_error_at(stmt->line, stmt->column, "memory size must be an integer from 0 to 16777216"); break; }
            Memory *memory = memory_create((size_t)size);
            if (!memory) { report_error_at(stmt->line, stmt->column, "unable to allocate memory buffer"); break; }
            Value value = { .kind = V_MEMORY, .as.memory = memory };
            Value *slot = find_value(env, stmt->as.memory.name);
            if (slot) *slot = value; else define_value(env, stmt->as.memory.name, value);
            break;
        }
        case S_IMPORT: {
            size_t path_length = strlen(stmt->as.import_stmt.path);
            if (path_length <= 5 || strcmp(stmt->as.import_stmt.path + path_length - 5, ".ysrc") != 0) {
                report_error_at(stmt->line, stmt->column, "import expects a .ysrc module path");
                break;
            }
            char *module_source = read_entire_file(stmt->as.import_stmt.path, NULL);
            if (!module_source) { failed = true; break; }
            Env *module_env = new_env(NULL);
            bool loaded = run_source(module_source, stmt->as.import_stmt.path, module_env);
            free(module_source);
            if (!loaded || failed || exception_pending) break;
            Collection *exports = calloc(1, sizeof(*exports));
            if (!exports) { fputs("out of memory\\n", stderr); exit(2); }
            exports->table = true;
            exports->count = exports->capacity = module_env->export_count;
            if (exports->count) {
                exports->keys = calloc(exports->count, sizeof(char *));
                exports->items = calloc(exports->count, sizeof(Value));
                if (!exports->keys || !exports->items) { fputs("out of memory\\n", stderr); exit(2); }
            }
            for (size_t i = 0; i < exports->count; ++i) {
                exports->keys[i] = copy_range(module_env->exports[i], strlen(module_env->exports[i]));
                Value *exported = find_value(module_env, module_env->exports[i]);
                if (!exported) {
                    report_error_at(stmt->line, stmt->column, "module export disappeared during loading");
                    break;
                }
                exports->items[i] = *exported;
            }
            if (!failed) {
                Value module = { .kind = V_TABLE, .as.collection = exports };
                define_value(env, stmt->as.import_stmt.alias, module);
            }
            break;
        }
        case S_EXPORT: {
            if (env->parent) {
                report_error_at(stmt->line, stmt->column, "export declarations are only allowed at module scope");
                break;
            }
            if (!find_value(env, stmt->as.export_name)) {
                char message[256];
                snprintf(message, sizeof(message), "cannot export undefined name '%s'", stmt->as.export_name);
                report_error_at(stmt->line, stmt->column, message);
                break;
            }
            bool already_exported = false;
            for (size_t i = 0; i < env->export_count; ++i)
                if (strcmp(env->exports[i], stmt->as.export_name) == 0) already_exported = true;
            if (!already_exported) {
                if (env->export_count == env->export_capacity) {
                    size_t cap = env->export_capacity ? env->export_capacity * 2 : 8;
                    char **grown = realloc(env->exports, cap * sizeof(char *));
                    if (!grown) { fputs("out of memory\\n", stderr); exit(2); }
                    env->exports = grown; env->export_capacity = cap;
                }
                env->exports[env->export_count++] = stmt->as.export_name;
            }
            break;
        }
        case S_INCLUDE: {
            Value path = evaluate(stmt->as.expression, env);
            if (path.kind != V_STRING) { report_error_at(stmt->line, stmt->column, "!#libinc expects a quoted .hly path"); break; }
            size_t path_length = strlen(path.as.string);
            if (path_length <= 4 || strcmp(path.as.string + path_length - 4, ".hly") != 0) {
                report_error_at(stmt->line, stmt->column, "!#libinc imports must name a .hly Header Library Y file");
                break;
            }
            char *source = read_entire_file(path.as.string, NULL);
            if (source) { run_source(source, path.as.string, env); free(source); }
            else failed = true;
            break;
        }
        case S_ENTRYUSE: {
            char *name = entry_basename(stmt->as.entry_library);
            const char *source = name ? y_embedded_library(name) : NULL;
            if (!source) {
                char message[256];
                snprintf(message, sizeof(message), "unknown embedded entry '%s'", stmt->as.entry_library);
                report_error_at(stmt->line, stmt->column, message);
            } else if (run_source(source, name, env)) {
                if (strcmp(name, "ytdio") == 0) env->entry_ytdio = true;
                if (strcmp(name, "ytderr") == 0) env->entry_ytderr = true;
                if (strcmp(name, "oxy") == 0) env->entry_oxy = true;
            }
            free(name);
            break;
        }
        case S_EMBEDDED_INCLUDE: {
            const char *path = stmt->as.embedded_library;
            const char *filename = strrchr(path, '/');
            filename = filename ? filename + 1 : path;
            size_t filename_length = strlen(filename);
            if (filename_length <= 4 || strcmp(filename + filename_length - 4, ".hly") != 0) {
                report_error_at(stmt->line, stmt->column, "embedded imports must name a .hly file");
                break;
            }
            char *library_name = copy_range(filename, filename_length - 4);
            const char *source = y_embedded_library(library_name);
            if (!source) {
                char message[256];
                snprintf(message, sizeof(message), "unknown embedded library '%%%s%%'", path);
                report_error_at(stmt->line, stmt->column, message);
                free(library_name);
                break;
            }
            run_source(source, library_name, env);
            free(library_name);
            break;
        }
        case S_ADEQUIT: {
            Value path = evaluate(stmt->as.expression, env);
            if (path.kind != V_STRING) { report_error_at(stmt->line, stmt->column, "!#adeq expects a quoted .yaq path"); break; }
            size_t path_length = strlen(path.as.string);
            if (path_length <= 4 || strcmp(path.as.string + path_length - 4, ".yaq") != 0) {
                report_error_at(stmt->line, stmt->column, "Adequit imports must name a .yaq file");
                break;
            }
            char *source = read_entire_file(path.as.string, NULL);
            if (source) { run_source(source, path.as.string, env); free(source); }
            else failed = true;
            break;
        }
        case S_STAT: {
            double code = 0;
            if (!number_value(evaluate(stmt->as.expression, env), &code, stmt->line)) break;
            if (!isfinite(code) || floor(code) != code || code < 0 || code > 255) {
                report_error_at(stmt->line, stmt->column, "stat requires an integer exit code from 0 to 255");
                break;
            }
            requested_exit_status = (int)code;
            break;
        }
        case S_LABEL:
            if (!env_has_entry(env, "oxy")) report_error_at(stmt->line, stmt->column, "labels require !#entryuse <oxy.hly>");
            else return execute_list(stmt->as.label.body, env);
            break;
        case S_GOTO:
            if (!env_has_entry(env, "oxy")) report_error_at(stmt->line, stmt->column, "oxy jumps require !#entryuse <oxy.hly>");
            else return (Result){ .jump = stmt->as.goto_name };
            break;
        case S_FUNCTION: {
            Function *function = calloc(1, sizeof(*function));
            function->name = stmt->as.function.name; function->params = stmt->as.function.params;
            function->param_count = stmt->as.function.count; function->body = stmt->as.function.body; function->closure = env;
            function->auto_entry = stmt->as.function.auto_entry;
            function->bytecode = compile_statement_bytecode(function->body);
            Value value = { .kind = V_FUNCTION, .as.function = function };
            define_value(env, function->name, value); break;
        }
        case S_RETURN: return (Result){ .returned = true, .value = stmt->as.returned.value ? evaluate(stmt->as.returned.value, env) : nil_value() };
        case S_BREAK: return (Result){ .broke = true };
        case S_YIELD:
            report_error_at(stmt->line, stmt->column, "yield may only be executed inside a coroutine");
            break;
        case S_TRY: {
            Result prior = execute_list(stmt->as.try_stmt.body, env);
            if (exception_pending && stmt->as.try_stmt.handler) {
                Value caught = pending_exception;
                exception_pending = false;
                Env *handler_env = new_env(env);
                define_value(handler_env, stmt->as.try_stmt.name, caught);
                prior = execute_list(stmt->as.try_stmt.handler, handler_env);
            }
            if (stmt->as.try_stmt.finally_body) {
                bool had_exception = exception_pending;
                Value saved_exception = pending_exception;
                exception_pending = false;
                Result final_result = execute_list(stmt->as.try_stmt.finally_body, env);
                if (exception_pending) {
                    /* An exception raised by ensure supersedes the pending one. */
                } else if (had_exception) {
                    exception_pending = true;
                    pending_exception = saved_exception;
                }
                if (final_result.returned || final_result.broke || final_result.jump) prior = final_result;
            }
            return prior;
        }
        case S_IF: return execute_list(truthy(evaluate(stmt->as.conditional.condition, env)) ? stmt->as.conditional.yes : stmt->as.conditional.no, env);
        case S_WHILE: {
            size_t iterations = 0;
            while (truthy(evaluate(stmt->as.loop.condition, env)) && !failed && !exception_pending) {
                if (++iterations > 1000000) { report_error_at(stmt->line, stmt->column, "loop iteration limit exceeded"); break; }
                Result result = execute_list(stmt->as.loop.body, env);
                if (result.returned || result.jump) return result;
                if (result.broke) break;
            }
            break;
        }
        case S_LPDO: {
            if (stmt->as.for_loop.initializer) {
                Result initialized = execute(stmt->as.for_loop.initializer, env);
                if (initialized.returned) return initialized;
            }
            size_t iterations = 0;
            while (truthy(evaluate(stmt->as.for_loop.condition, env)) && !failed && !exception_pending) {
                if (++iterations > 1000000) {
                    report_error_at(stmt->line, stmt->column, "lpdo iteration limit exceeded");
                    break;
                }
                Result result = execute_list(stmt->as.for_loop.body, env);
                if (result.returned) return result;
                if (result.broke) break;
                execute(stmt->as.for_loop.update, env);
            }
            break;
        }
    }
    return (Result){0};
}

static Result execute_list(Stmt *stmt, Env *env) {
    Stmt *head = stmt;
    for (Stmt *current = stmt; current && !failed && !exception_pending;) {
        Result result = execute(current, env);
        if (result.returned || result.broke) return result;
        if (result.jump) {
            Stmt *target = NULL;
            for (Stmt *candidate = head; candidate; candidate = candidate->next) {
                if (candidate->kind == S_LABEL && strcmp(candidate->as.label.name, result.jump) == 0) {
                    if (target) { report_error_at(candidate->line, candidate->column, "duplicate label in function"); return (Result){0}; }
                    target = candidate;
                }
            }
            if (!target) return result;
            current = target;
        } else {
            current = current->next;
        }
    }
    return (Result){0};
}

typedef struct { size_t *breaks; size_t count, capacity; } BytecodeLoop;

static void bytecode_emit(BytecodeProgram *program, BytecodeOpcode opcode,
                          Expr *expression, Stmt *statement, size_t target) {
    if (program->count == program->capacity) {
        size_t capacity = program->capacity ? program->capacity * 2 : 32;
        BytecodeInstruction *grown = realloc(program->instructions, capacity * sizeof(*grown));
        if (!grown) { fputs("out of memory\\n", stderr); exit(2); }
        program->instructions = grown;
        program->capacity = capacity;
    }
    program->instructions[program->count++] =
        (BytecodeInstruction){ opcode, expression, statement, target };
}

static void bytecode_add_break(BytecodeLoop *loop, size_t pc) {
    if (loop->count == loop->capacity) {
        size_t capacity = loop->capacity ? loop->capacity * 2 : 4;
        size_t *grown = realloc(loop->breaks, capacity * sizeof(*grown));
        if (!grown) { fputs("out of memory\\n", stderr); exit(2); }
        loop->breaks = grown;
        loop->capacity = capacity;
    }
    loop->breaks[loop->count++] = pc;
}

static void bytecode_patch_breaks(BytecodeProgram *program, BytecodeLoop *loop) {
    for (size_t i = 0; i < loop->count; ++i)
        program->instructions[loop->breaks[i]].target = program->count;
    free(loop->breaks);
}

static void compile_statement_list(BytecodeProgram *program, Stmt *stmt, BytecodeLoop *loop);

static void compile_statement(BytecodeProgram *program, Stmt *stmt, BytecodeLoop *loop) {
    switch (stmt->kind) {
        case S_IF: {
            size_t branch = program->count;
            bytecode_emit(program, BC_JUMP_IF_FALSE, stmt->as.conditional.condition, NULL, 0);
            compile_statement_list(program, stmt->as.conditional.yes, loop);
            if (stmt->as.conditional.no) {
                size_t skip = program->count;
                bytecode_emit(program, BC_JUMP, NULL, NULL, 0);
                program->instructions[branch].target = program->count;
                compile_statement_list(program, stmt->as.conditional.no, loop);
                program->instructions[skip].target = program->count;
            } else {
                program->instructions[branch].target = program->count;
            }
            break;
        }
        case S_WHILE: {
            size_t start = program->count;
            size_t branch = program->count;
            bytecode_emit(program, BC_JUMP_IF_FALSE, stmt->as.loop.condition, NULL, 0);
            BytecodeLoop nested = {0};
            compile_statement_list(program, stmt->as.loop.body, &nested);
            bytecode_emit(program, BC_JUMP, NULL, NULL, start);
            program->instructions[branch].target = program->count;
            bytecode_patch_breaks(program, &nested);
            break;
        }
        case S_LPDO: {
            if (stmt->as.for_loop.initializer)
                bytecode_emit(program, BC_EXEC_STMT, NULL, stmt->as.for_loop.initializer, 0);
            size_t start = program->count;
            size_t branch = program->count;
            bytecode_emit(program, BC_JUMP_IF_FALSE, stmt->as.for_loop.condition, NULL, 0);
            BytecodeLoop nested = {0};
            compile_statement_list(program, stmt->as.for_loop.body, &nested);
            if (stmt->as.for_loop.update)
                bytecode_emit(program, BC_EXEC_STMT, NULL, stmt->as.for_loop.update, 0);
            bytecode_emit(program, BC_JUMP, NULL, NULL, start);
            program->instructions[branch].target = program->count;
            bytecode_patch_breaks(program, &nested);
            break;
        }
        case S_BREAK:
            if (loop) {
                bytecode_add_break(loop, program->count);
                bytecode_emit(program, BC_JUMP, NULL, NULL, 0);
            } else {
                bytecode_emit(program, BC_EXEC_STMT, NULL, stmt, 0);
            }
            break;
        case S_RETURN:
            bytecode_emit(program, BC_RETURN, stmt->as.returned.value, stmt, 0);
            break;
        case S_YIELD:
            bytecode_emit(program, BC_YIELD, stmt->as.yielded, stmt, 0);
            break;
        default:
            bytecode_emit(program, BC_EXEC_STMT, NULL, stmt, 0);
            break;
    }
}

static void compile_statement_list(BytecodeProgram *program, Stmt *stmt, BytecodeLoop *loop) {
    for (; stmt; stmt = stmt->next) compile_statement(program, stmt, loop);
}

static BytecodeProgram *compile_statement_bytecode(Stmt *statements) {
    BytecodeProgram *program = calloc(1, sizeof(*program));
    if (!program) { fputs("out of memory\\n", stderr); exit(2); }
    compile_statement_list(program, statements, NULL);
    return program;
}

static Result execute_bytecode(BytecodeProgram *program, Env *env) {
    if (!program) return (Result){0};
    size_t pc = 0, iterations = 0;
    while (pc < program->count && !failed && !exception_pending) {
        if (++iterations > 10000000) {
            report_error(1, "bytecode instruction limit exceeded");
            break;
        }
        BytecodeInstruction *instruction = &program->instructions[pc++];
        switch (instruction->opcode) {
            case BC_EXEC_STMT: {
                Result result = execute(instruction->statement, env);
                if (result.returned || result.broke) return result;
                if (result.jump) {
                    size_t target = program->count;
                    for (size_t i = 0; i < program->count; ++i) {
                        Stmt *candidate = program->instructions[i].statement;
                        if (candidate && candidate->kind == S_LABEL &&
                            strcmp(candidate->as.label.name, result.jump) == 0) {
                            if (target != program->count) { report_error_at(candidate->line, candidate->column, "duplicate label in function"); return (Result){0}; }
                            target = i;
                        }
                    }
                    if (target == program->count) { report_error_at(instruction->statement->line, instruction->statement->column, "undefined label in function"); return (Result){0}; }
                    pc = target;
                }
                break;
            }
            case BC_JUMP:
                pc = instruction->target;
                break;
            case BC_JUMP_IF_FALSE:
                if (!truthy(evaluate(instruction->expression, env)))
                    pc = instruction->target;
                break;
            case BC_RETURN:
                return (Result){ .returned = true,
                    .value = instruction->expression ? evaluate(instruction->expression, env) : nil_value() };
            case BC_YIELD:
                report_error_at(instruction->statement->line, instruction->statement->column,
                    "yield may only be executed inside a coroutine");
                return (Result){0};
            default:
                report_error(1, "invalid opcode in statement bytecode");
                return (Result){0};
        }
    }
    return (Result){0};
}

static void collect_expression_ids(Expr *expr, Expr **map, size_t capacity) {
    if (!expr || expr->id >= capacity || map[expr->id]) return;
    map[expr->id] = expr;
    switch (expr->kind) {
        case E_UNARY: collect_expression_ids(expr->as.unary.right, map, capacity); break;
        case E_BINARY:
            collect_expression_ids(expr->as.binary.left, map, capacity);
            collect_expression_ids(expr->as.binary.right, map, capacity);
            break;
        case E_CALL:
            collect_expression_ids(expr->as.call.callee, map, capacity);
            for (size_t i = 0; i < expr->as.call.count; ++i)
                collect_expression_ids(expr->as.call.args[i], map, capacity);
            break;
        default: break;
    }
}

static void collect_statement_ids(Stmt *stmt, Stmt **statements, size_t statement_capacity,
                                 Expr **expressions, size_t expression_capacity) {
    for (; stmt; stmt = stmt->next) {
        if (stmt->id < statement_capacity) statements[stmt->id] = stmt;
        switch (stmt->kind) {
            case S_LOCAL: case S_ASSIGN:
                collect_expression_ids(stmt->as.variable.value, expressions, expression_capacity);
                break;
            case S_EXPR: case S_ERROR_OUTPUT:
            case S_INCLUDE: case S_ADEQUIT:
                collect_expression_ids(stmt->as.expression, expressions, expression_capacity);
                break;
            case S_MEMORY:
                collect_expression_ids(stmt->as.memory.size, expressions, expression_capacity);
                break;
            case S_LABEL:
                collect_statement_ids(stmt->as.label.body, statements, statement_capacity,
                                      expressions, expression_capacity);
                break;
            case S_STAT:
                collect_expression_ids(stmt->as.expression, expressions, expression_capacity);
                break;
            case S_FUNCTION:
                collect_statement_ids(stmt->as.function.body, statements, statement_capacity,
                                      expressions, expression_capacity);
                break;
            case S_RETURN:
                collect_expression_ids(stmt->as.returned.value, expressions, expression_capacity);
                break;
            case S_IF:
                collect_expression_ids(stmt->as.conditional.condition, expressions, expression_capacity);
                collect_statement_ids(stmt->as.conditional.yes, statements, statement_capacity,
                                      expressions, expression_capacity);
                collect_statement_ids(stmt->as.conditional.no, statements, statement_capacity,
                                      expressions, expression_capacity);
                break;
            case S_WHILE:
                collect_expression_ids(stmt->as.loop.condition, expressions, expression_capacity);
                collect_statement_ids(stmt->as.loop.body, statements, statement_capacity,
                                      expressions, expression_capacity);
                break;
            case S_LPDO:
                collect_statement_ids(stmt->as.for_loop.initializer, statements, statement_capacity,
                                      expressions, expression_capacity);
                collect_expression_ids(stmt->as.for_loop.condition, expressions, expression_capacity);
                collect_statement_ids(stmt->as.for_loop.update, statements, statement_capacity,
                                      expressions, expression_capacity);
                collect_statement_ids(stmt->as.for_loop.body, statements, statement_capacity,
                                      expressions, expression_capacity);
                break;
            case S_TRY:
                collect_statement_ids(stmt->as.try_stmt.body, statements, statement_capacity,
                                      expressions, expression_capacity);
                collect_statement_ids(stmt->as.try_stmt.handler, statements, statement_capacity,
                                      expressions, expression_capacity);
                collect_statement_ids(stmt->as.try_stmt.finally_body, statements, statement_capacity,
                                      expressions, expression_capacity);
                break;
            case S_YIELD:
                collect_expression_ids(stmt->as.yielded, expressions, expression_capacity);
                break;
            default: break;
        }
    }
}

static bool write_u32_le(FILE *file, uint32_t value) {
    unsigned char bytes[4] = {
        (unsigned char)value, (unsigned char)(value >> 8),
        (unsigned char)(value >> 16), (unsigned char)(value >> 24)
    };
    return fwrite(bytes, 1, sizeof(bytes), file) == sizeof(bytes);
}

static bool write_u64_le(FILE *file, uint64_t value) {
    unsigned char bytes[8];
    for (unsigned i = 0; i < 8; ++i) bytes[i] = (unsigned char)(value >> (i * 8));
    return fwrite(bytes, 1, sizeof(bytes), file) == sizeof(bytes);
}

static bool read_u32_le(FILE *file, uint32_t *value) {
    unsigned char b[4];
    if (fread(b, 1, sizeof(b), file) != sizeof(b)) return false;
    *value = (uint32_t)b[0] | ((uint32_t)b[1] << 8) |
             ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
    return true;
}

static bool read_u64_le(FILE *file, uint64_t *value) {
    unsigned char b[8];
    if (fread(b, 1, sizeof(b), file) != sizeof(b)) return false;
    *value = 0;
    for (unsigned i = 0; i < 8; ++i) *value |= (uint64_t)b[i] << (i * 8);
    return true;
}

static bool write_bytecode_file(const char *path, const char *source, BytecodeProgram *program) {
    FILE *file = fopen(path, "wb");
    if (!file) { fprintf(stderr, "%s: error: %s\\n", path, strerror(errno)); return false; }
    size_t source_length = strlen(source);
    bool ok = fwrite("YBC1", 1, 4, file) == 4 &&
              write_u64_le(file, (uint64_t)source_length) &&
              write_u64_le(file, (uint64_t)program->count) &&
              fwrite(source, 1, source_length, file) == source_length;
    for (size_t i = 0; i < program->count && ok; ++i) {
        BytecodeInstruction *instruction = &program->instructions[i];
        uint32_t expr_id = instruction->expression ? instruction->expression->id : 0;
        uint32_t stmt_id = instruction->statement ? instruction->statement->id : 0;
        unsigned char opcode = (unsigned char)instruction->opcode;
        ok = fwrite(&opcode, 1, 1, file) == 1 &&
             write_u32_le(file, expr_id) && write_u32_le(file, stmt_id) &&
             write_u64_le(file, (uint64_t)instruction->target);
    }
    if (fclose(file)) ok = false;
    if (!ok) fprintf(stderr, "%s: error: failed to write bytecode file\\n", path);
    return ok;
}

static Value resume_coroutine(Coroutine *coroutine, int line) {
    if (!coroutine || coroutine->done) return nil_value();
    while (coroutine->bytecode && coroutine->pc < coroutine->bytecode->count &&
           !failed && !exception_pending) {
        if (++coroutine->instructions_executed > 10000000) {
            report_error(line, "coroutine instruction limit exceeded");
            break;
        }
        BytecodeInstruction *instruction = &coroutine->bytecode->instructions[coroutine->pc++];
        switch (instruction->opcode) {
            case BC_EXEC_STMT: {
                Result result = execute(instruction->statement, coroutine->env);
                if (result.returned) {
                    coroutine->done = true;
                    return result.value;
                }
                if (result.broke) {
                    report_error_at(instruction->statement->line, instruction->statement->column,
                        "escape could not be resolved by the coroutine bytecode compiler");
                    break;
                }
                break;
            }
            case BC_JUMP:
                coroutine->pc = instruction->target;
                break;
            case BC_JUMP_IF_FALSE:
                if (!truthy(evaluate(instruction->expression, coroutine->env)))
                    coroutine->pc = instruction->target;
                break;
            case BC_RETURN: {
                Value result = instruction->expression
                    ? evaluate(instruction->expression, coroutine->env) : nil_value();
                coroutine->done = true;
                return result;
            }
            case BC_YIELD:
                return instruction->expression
                    ? evaluate(instruction->expression, coroutine->env) : nil_value();
            default:
                report_error(line, "invalid opcode in coroutine bytecode");
                coroutine->done = true;
                return nil_value();
        }
    }
    if (failed || exception_pending || !coroutine->bytecode ||
        coroutine->pc >= coroutine->bytecode->count)
        coroutine->done = true;
    return nil_value();
}

static unsigned source_depth;static unsigned source_depth;
static void run_auto_entry(Env *env) {
    Value *entry = find_value(env, "main");
    if (!entry || entry->kind != V_FUNCTION || !entry->as.function->auto_entry || failed || exception_pending)
        return;
    Expr callee = { .kind = E_VARIABLE, .as.name = "main" };
    Expr invocation = { .kind = E_CALL, .line = 1, .column = 1 };
    invocation.as.call.callee = &callee;
    (void)call_function(&invocation, env);
}

static bool run_source(const char *source, const char *path, Env *env) {
    if (source_depth >= 64) {
        report_error(1, "source import depth limit exceeded");
        return false;
    }
    ++source_depth;
    next_expr_id = 0;
    next_stmt_id = 0;
    const char *old_path = active_path;
    const char *old_source = active_source;
    active_path = path;
    active_source = source;
    Parser parser = { .path = path };
    tokenize(&parser, source);
    Stmt *program = (!failed || check_only) ? parse_block(&parser, false) : NULL;
    if ((!failed || check_only) && peek(&parser)->kind != T_EOF) report_error_at(peek(&parser)->line, peek(&parser)->column, "unexpected trailing input");
    if ((!failed || check_only) && program) {
        for (Stmt *top = program; top; top = top->next) {
            if (top->kind != S_FUNCTION && top->kind != S_ENTRYUSE && top->kind != S_IMPORT &&
                top->kind != S_EXPORT && top->kind != S_INCLUDE && top->kind != S_EMBEDDED_INCLUDE &&
                top->kind != S_ADEQUIT && top->kind != S_STAT) {
                report_error_at(top->line, top->column, "executable statements must be inside a dodef or voidfunc function");
                break;
            }
        }
    }
    if (check_only && program) analyze_statements(program, env);
    if (!check_only && !failed) {
        BytecodeProgram *bytecode = compile_statement_bytecode(program);
        (void)execute_bytecode(bytecode, env);
        if (auto_entry_enabled && source_depth == 1 && !failed && !exception_pending)
            run_auto_entry(env);
    }
    if (!check_only && source_depth == 1 && exception_pending) {
        fputs("uncaught exception: ", stderr);
        write_value(stderr, pending_exception);
        fputc('\n', stderr);
        report_error_at(1, 1, "uncaught exception");
        exception_pending = false;
    }
    active_path = old_path;
    active_source = old_source;
    --source_depth;
    return !failed;
}

int y_program_run_sources(const char *const *sources, const char *const *paths,
                          size_t count, size_t entry_index) {
    Env *globals = new_env(NULL);
    failed = false;
    requested_exit_status = 0;
    exception_pending = false;
    pending_exception = nil_value();
    check_only = false;
    source_depth = 0;
    if (!sources || !paths || count == 0 || entry_index >= count) {
        fprintf(stderr, "gyy: error: invalid compiled source list\n");
        return 2;
    }
    for (size_t i = 0; i < count && !failed; ++i) {
        if (i != entry_index)
            run_source(sources[i], paths[i] ? paths[i] : "<module>", globals);
    }
    if (!failed) {
        auto_entry_enabled = true;
        run_source(sources[entry_index],
                   paths[entry_index] ? paths[entry_index] : "<compiled>", globals);
        auto_entry_enabled = false;
    }
    return failed ? 1 : requested_exit_status;
}

int y_program_check_sources(const char *const *sources, const char *const *paths,
                           size_t count, size_t entry_index) {
    if (!sources || !paths || count == 0 || entry_index >= count) {
        fprintf(stderr, "gyy: error: invalid source list for --check\n");
        return 2;
    }
    Env *globals = new_env(NULL);
    failed = false;
    requested_exit_status = 0;
    exception_pending = false;
    pending_exception = nil_value();
    check_only = true;
    source_depth = 0;
    for (size_t i = 0; i < count; ++i) {
        if (i != entry_index)
            run_source(sources[i], paths[i] ? paths[i] : "<module>", globals);
    }
    run_source(sources[entry_index],
               paths[entry_index] ? paths[entry_index] : "<entry>", globals);
    check_only = false;
    return failed ? 1 : 0;
}

int y_program_run_source(const char *source, const char *path) {
    const char *sources[] = { source };
    const char *paths[] = { path ? path : "<compiled>" };
    return y_program_run_sources(sources, paths, 1, 0);
}

static bool read_bytecode_record(FILE *file, BytecodeInstruction *instruction,
                                    Expr **expressions, size_t expression_capacity,
                                    Stmt **statements, size_t statement_capacity,
                                    size_t instruction_count) {
    unsigned char opcode;
    uint32_t expr_id, stmt_id;
    uint64_t target;
    if (fread(&opcode, 1, 1, file) != 1 ||
        !read_u32_le(file, &expr_id) || !read_u32_le(file, &stmt_id) ||
        !read_u64_le(file, &target)) return false;
    if (opcode > BC_YIELD || target > instruction_count) return false;
    Expr *expr = NULL;
    Stmt *stmt = NULL;
    if (expr_id) {
        if (expr_id >= expression_capacity || !(expr = expressions[expr_id])) return false;
    }
    if (stmt_id) {
        if (stmt_id >= statement_capacity || !(stmt = statements[stmt_id])) return false;
    }
    BytecodeOpcode op = (BytecodeOpcode)opcode;
    if (op != BC_EXEC_STMT && op != BC_JUMP && op != BC_JUMP_IF_FALSE &&
        op != BC_RETURN && op != BC_YIELD)
        return false;
    if ((op == BC_JUMP_IF_FALSE && (!expr || stmt)) ||
        (op == BC_JUMP && (expr || stmt)) ||
        (op == BC_EXEC_STMT && (!stmt || expr ||
            stmt->kind == S_IF || stmt->kind == S_WHILE || stmt->kind == S_LPDO ||
            stmt->kind == S_BREAK || stmt->kind == S_RETURN || stmt->kind == S_YIELD)) ||
        (op == BC_RETURN && (!stmt || stmt->kind != S_RETURN)) ||
        (op == BC_YIELD && (!stmt || stmt->kind != S_YIELD)))
        return false;
    instruction->opcode = op;
    instruction->expression = expr;
    instruction->statement = stmt;
    instruction->target = (size_t)target;
    return true;
}

static int load_bytecode_file(const char *path) {
    FILE *file = fopen(path, "rb");
    if (!file) { fprintf(stderr, "%s: error: %s\n", path, strerror(errno)); return 1; }
    unsigned char magic[4];
    uint64_t source_length, instruction_count;
    if (fread(magic, 1, 4, file) != 4 || memcmp(magic, "YBC1", 4) != 0 ||
        !read_u64_le(file, &source_length) || !read_u64_le(file, &instruction_count) ||
        source_length > 64u * 1024u * 1024u || instruction_count > 10000000u) {
        fclose(file);
        fprintf(stderr, "%s: error: invalid or unsupported YBC bytecode header\n", path);
        return 2;
    }
    char *source = malloc((size_t)source_length + 1);
    if (!source) { fclose(file); fputs("out of memory\n", stderr); exit(2); }
    if (fread(source, 1, (size_t)source_length, file) != source_length) {
        free(source); fclose(file);
        fprintf(stderr, "%s: error: truncated YBC source section\n", path);
        return 2;
    }
    if (memchr(source, '\0', (size_t)source_length)) {
        free(source); fclose(file);
        fprintf(stderr, "%s: error: YBC source section contains an embedded NUL byte\n", path);
        return 2;
    }
    source[source_length] = '\0';
    const char *old_path = active_path, *old_source = active_source;
    active_path = path; active_source = source;
    failed = false; exception_pending = false; pending_exception = nil_value();
    check_only = false; next_expr_id = 0; next_stmt_id = 0;
    Parser parser = { .path = path };
    tokenize(&parser, source);
    Stmt *statements = (!failed) ? parse_block(&parser, false) : NULL;
    if (!failed && peek(&parser)->kind != T_EOF)
        report_error_at(peek(&parser)->line, peek(&parser)->column, "unexpected trailing input in YBC source section");
    if (!failed) analyze_statements(statements, new_env(NULL));
    Expr **expressions = calloc((size_t)next_expr_id + 1, sizeof(*expressions));
    Stmt **statement_map = calloc((size_t)next_stmt_id + 1, sizeof(*statement_map));
    if (!expressions || !statement_map) { fputs("out of memory\n", stderr); exit(2); }
    collect_statement_ids(statements, statement_map, (size_t)next_stmt_id + 1,
                          expressions, (size_t)next_expr_id + 1);
    BytecodeProgram *program = calloc(1, sizeof(*program));
    if (!program) { fputs("out of memory\n", stderr); exit(2); }
    program->count = program->capacity = (size_t)instruction_count;
    program->instructions = calloc(program->count ? program->count : 1, sizeof(*program->instructions));
    if (!program->instructions) { fputs("out of memory\n", stderr); exit(2); }
    bool valid = !failed;
    for (size_t i = 0; i < program->count && valid; ++i)
        valid = read_bytecode_record(file, &program->instructions[i], expressions,
                    (size_t)next_expr_id + 1, statement_map,
                    (size_t)next_stmt_id + 1, program->count);
    if (valid && fgetc(file) != EOF) valid = false;
    if (ferror(file)) valid = false;
    fclose(file);
    if (!valid && !failed) {
        fprintf(stderr, "%s: error: malformed YBC instruction stream\n", path);
        failed = true;
    }
    if (!failed) {
        Env *globals = new_env(NULL);
        (void)execute_bytecode(program, globals);
        if (!failed && !exception_pending) run_auto_entry(globals);
    }
    if (exception_pending && !failed) {
        fputs("uncaught exception: ", stderr);
        write_value(stderr, pending_exception);
        fputc('\n', stderr);
        report_error_at(1, 1, "uncaught exception");
        exception_pending = false;
    }
    int result = failed ? 1 : 0;
    free(program->instructions); free(program);
    free(expressions); free(statement_map); free(source);
    active_path = old_path; active_source = old_source;
    return result;
}

static int compile_bytecode_file(const char *source_path, const char *output_path) {
    char *source = read_entire_file(source_path, NULL);
    if (!source) return 1;
    const char *old_path = active_path, *old_source = active_source;
    active_path = source_path; active_source = source;
    failed = false; exception_pending = false; pending_exception = nil_value();
    check_only = true; next_expr_id = 0; next_stmt_id = 0;
    Parser parser = { .path = source_path };
    tokenize(&parser, source);
    Stmt *statements = (!failed) ? parse_block(&parser, false) : NULL;
    if (!failed && peek(&parser)->kind != T_EOF)
        report_error_at(peek(&parser)->line, peek(&parser)->column, "unexpected trailing input");
    if (!failed) analyze_statements(statements, new_env(NULL));
    check_only = false;
    int result = 1;
    if (!failed) {
        BytecodeProgram *program = compile_statement_bytecode(statements);
        result = write_bytecode_file(output_path, source, program) ? 0 : 1;
        free(program->instructions); free(program);
    }
    free(source);
    active_path = old_path; active_source = old_source;
    return result;
}

int y_program_main(int argc, char **argv) {
    Env *globals = new_env(NULL);
    if (argc == 2 && strcmp(argv[1], "--version") == 0) {
        printf("Y_ %s\\n", Y_VERSION);
        return 0;
    }
    if (argc == 5 && strcmp(argv[1], "--compile-bytecode") == 0 &&
        strcmp(argv[3], "-o") == 0)
        return compile_bytecode_file(argv[2], argv[4]);
    if (argc > 2) {
        fprintf(stderr, "usage: %s [--version | script.ysrc | program.ybc | --compile-bytecode source.ysrc -o output.ybc]\\n", argv[0]);
        return 2;
    }
    if (argc == 2) {
        size_t path_length = strlen(argv[1]);
        if (path_length >= 4 && strcmp(argv[1] + path_length - 4, ".ybc") == 0)
            return load_bytecode_file(argv[1]);
        char *source = read_entire_file(argv[1], NULL);
        if (!source) return 1;
        int result = y_program_run_source(source, argv[1]);
        free(source);
        return result;
    }
    char line[4096];
    fputs("Y_ interactive mode (Ctrl-D to exit)\\n", stdout);
    while (fputs("y_> ", stdout), fflush(stdout), fgets(line, sizeof(line), stdin)) {
        failed = false;
        exception_pending = false;
        pending_exception = nil_value();
        if (!run_source(line, "<repl>", globals)) failed = false;
    }
    return 0;
}
