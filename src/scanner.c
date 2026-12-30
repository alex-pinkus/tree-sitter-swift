#include "tree_sitter/parser.h"
#include <stdlib.h>
#include <string.h>
#include <wctype.h>

#define TOKEN_COUNT 41

enum TokenType {
    BLOCK_COMMENT,
    RAW_STR_PART,
    RAW_STR_CONTINUING_INDICATOR,
    RAW_STR_END_PART,
    IMPLICIT_SEMI,
    EXPLICIT_SEMI,
    ARROW_OPERATOR,
    DOT_OPERATOR,
    CONJUNCTION_OPERATOR,
    DISJUNCTION_OPERATOR,
    NIL_COALESCING_OPERATOR,
    DOUBLE_OPTIONAL,
    EQUAL_SIGN,
    EQ_EQ,
    PLUS_THEN_WS,
    MINUS_THEN_WS,
    BANG,
    THROWS_KEYWORD,
    RETHROWS_KEYWORD,
    DEFAULT_KEYWORD,
    WHERE_KEYWORD,
    ELSE_KEYWORD,
    CATCH_KEYWORD,
    AS_KEYWORD,
    AS_QUEST,
    AS_BANG,
    ASYNC_KEYWORD,
    CUSTOM_OPERATOR,
    HASH_SYMBOL,
    DIRECTIVE_IF,
    DIRECTIVE_ELSEIF,
    DIRECTIVE_ELSE,
    DIRECTIVE_ENDIF,
    FAKE_TRY_BANG,
    IN_STRING_LITERAL,
    MODIFIER_MARKER,
    POSTFIX_IF_MARKER,
    UNSAFE_OPERATOR,
    UNSAFE_BEFORE_BRACE,
    IMPLICIT_MEMBER_MARKER,
    MULTI_HASH_REGEX_LITERAL
};

#define OPERATOR_COUNT 20

/// Identifies fixed operators by their position in the shared lookup tables.
enum OperatorIndex {
    /// Identifies the arrow operator.
    OPERATOR_INDEX_ARROW,
    /// Identifies the dot operator.
    OPERATOR_INDEX_DOT,
    /// Identifies the conjunction operator.
    OPERATOR_INDEX_CONJUNCTION,
    /// Identifies the disjunction operator.
    OPERATOR_INDEX_DISJUNCTION,
    /// Identifies the nil-coalescing operator.
    OPERATOR_INDEX_NIL_COALESCING,
    /// Identifies the assignment operator.
    OPERATOR_INDEX_EQUAL_SIGN,
    /// Identifies the equality operator.
    OPERATOR_INDEX_EQUALITY,
    /// Identifies the whitespace-sensitive plus operator.
    OPERATOR_INDEX_PLUS_THEN_WHITESPACE,
    /// Identifies the whitespace-sensitive minus operator.
    OPERATOR_INDEX_MINUS_THEN_WHITESPACE,
    /// Identifies the bang operator.
    OPERATOR_INDEX_BANG,
    /// Identifies the throws keyword.
    OPERATOR_INDEX_THROWS,
    /// Identifies the rethrows keyword.
    OPERATOR_INDEX_RETHROWS,
    /// Identifies the default keyword.
    OPERATOR_INDEX_DEFAULT,
    /// Identifies the where keyword.
    OPERATOR_INDEX_WHERE,
    /// Identifies the else keyword.
    OPERATOR_INDEX_ELSE,
    /// Identifies the catch keyword.
    OPERATOR_INDEX_CATCH,
    /// Identifies the as keyword.
    OPERATOR_INDEX_AS,
    /// Identifies the conditional cast operator.
    OPERATOR_INDEX_AS_QUESTION,
    /// Identifies the forced cast operator.
    OPERATOR_INDEX_AS_BANG,
    /// Identifies the async keyword.
    OPERATOR_INDEX_ASYNC
};

const char* OPERATORS[OPERATOR_COUNT] = {
    "->",
    ".",
    "&&",
    "||",
    "??",
    "=",
    "==",
    "+",
    "-",
    "!",
    "throws",
    "rethrows",
    "default",
    "where",
    "else",
    "catch",
    "as",
    "as?",
    "as!",
    "async"
};

enum IllegalTerminatorGroup {
    ALPHANUMERIC,
    OPERATOR_SYMBOLS,
    OPERATOR_OR_DOT,
    NON_WHITESPACE
};

const enum IllegalTerminatorGroup OP_ILLEGAL_TERMINATORS[OPERATOR_COUNT] = {
    OPERATOR_SYMBOLS, // ->
    OPERATOR_OR_DOT,  // .
    OPERATOR_SYMBOLS, // &&
    OPERATOR_SYMBOLS, // ||
    OPERATOR_SYMBOLS, // ??
    OPERATOR_SYMBOLS, // =
    OPERATOR_SYMBOLS, // ==
    NON_WHITESPACE,   // +
    NON_WHITESPACE,   // -
    OPERATOR_SYMBOLS, // !
    ALPHANUMERIC,     // throws
    ALPHANUMERIC,     // rethrows
    ALPHANUMERIC,     // default
    ALPHANUMERIC,     // where
    ALPHANUMERIC,     // else
    ALPHANUMERIC,     // catch
    ALPHANUMERIC,     // as
    OPERATOR_SYMBOLS, // as?
    OPERATOR_SYMBOLS, // as!
    ALPHANUMERIC      // async
};

const enum TokenType OP_SYMBOLS[OPERATOR_COUNT] = {
    ARROW_OPERATOR,
    DOT_OPERATOR,
    CONJUNCTION_OPERATOR,
    DISJUNCTION_OPERATOR,
    NIL_COALESCING_OPERATOR,
    EQUAL_SIGN,
    EQ_EQ,
    PLUS_THEN_WS,
    MINUS_THEN_WS,
    BANG,
    THROWS_KEYWORD,
    RETHROWS_KEYWORD,
    DEFAULT_KEYWORD,
    WHERE_KEYWORD,
    ELSE_KEYWORD,
    CATCH_KEYWORD,
    AS_KEYWORD,
    AS_QUEST,
    AS_BANG,
    ASYNC_KEYWORD
};

const uint64_t OP_SYMBOL_SUPPRESSOR[OPERATOR_COUNT] = {
    0, // ARROW_OPERATOR,
    0, // DOT_OPERATOR,
    0, // CONJUNCTION_OPERATOR,
    0, // DISJUNCTION_OPERATOR,
    0, // NIL_COALESCING_OPERATOR,
    0, // EQUAL_SIGN,
    0, // EQ_EQ,
    0, // PLUS_THEN_WS,
    0, // MINUS_THEN_WS,
    1ULL << FAKE_TRY_BANG, // BANG,
        0, // THROWS_KEYWORD,
        0, // RETHROWS_KEYWORD,
        0, // DEFAULT_KEYWORD,
        0, // WHERE_KEYWORD,
        0, // ELSE_KEYWORD,
        0, // CATCH_KEYWORD,
        0, // AS_KEYWORD,
        0, // AS_QUEST,
        0, // AS_BANG,
        0, // ASYNC_KEYWORD
};

#define RESERVED_OP_COUNT 31

const char* RESERVED_OPS[RESERVED_OP_COUNT] = {
    "/",
    "=",
    "-",
    "+",
    "!",
    "*",
    "%",
    "<",
    ">",
    "&",
    "|",
    "^",
    "?",
    "~",
    ".",
    "..",
    "->",
    "/*",
    "*/",
    "+=",
    "-=",
    "*=",
    "/=",
    "%=",
    ">>",
    "<<",
    "++",
    "--",
    "===",
    "...",
    "..<"
};

static bool is_cross_semi_token(enum TokenType op) {
    switch(op) {
    case ARROW_OPERATOR:
    case DOT_OPERATOR:
    case EQUAL_SIGN:
    case EQ_EQ:
    case PLUS_THEN_WS:
    case MINUS_THEN_WS:
    case THROWS_KEYWORD:
    case RETHROWS_KEYWORD:
    case DEFAULT_KEYWORD:
    case WHERE_KEYWORD:
    case ELSE_KEYWORD:
    case CATCH_KEYWORD:
    case AS_KEYWORD:
    case AS_QUEST:
    case AS_BANG:
    case ASYNC_KEYWORD:
    case CUSTOM_OPERATOR:
    case CONJUNCTION_OPERATOR:
    case DISJUNCTION_OPERATOR:
        return true;
    case BANG:
    default:
        return false;
    }
}

#define NON_CONSUMING_CROSS_SEMI_CHAR_COUNT 3
const uint32_t NON_CONSUMING_CROSS_SEMI_CHARS[NON_CONSUMING_CROSS_SEMI_CHAR_COUNT] = {
    '?', ':', '{'
};

/**
 * All possible results of having performed some sort of parsing.
 *
 * A parser can return a result along two dimensions:
 * 1. Should the scanner continue trying to find another result?
 * 2. Was some result produced by this parsing attempt?
 *
 * These are flattened into a single enum together. When the function returns one of the `TOKEN_FOUND` cases, it
 * will always populate its `symbol_result` field. When it returns one of the `STOP_PARSING` cases, callers should
 * immediately return (with the value, if there is one).
 */
enum ParseDirective {
    CONTINUE_PARSING_NOTHING_FOUND,
    CONTINUE_PARSING_TOKEN_FOUND,
    CONTINUE_PARSING_SLASH_CONSUMED,
    STOP_PARSING_NOTHING_FOUND,
    STOP_PARSING_TOKEN_FOUND,
    STOP_PARSING_END_OF_FILE
};

struct ScannerState {
    uint32_t ongoing_raw_str_hash_count;
    // Whether the ongoing raw string is delimited by `"""`, and so may contain line breaks.
    bool ongoing_raw_str_is_multiline;
};

// How far to look for the rest of a raw string during error recovery.
#define MAX_RAW_STR_RECOVERY_DISTANCE 1000

void *tree_sitter_swift_external_scanner_create() {
    void *payload = calloc(1, sizeof(struct ScannerState));
    if (!payload) {
#ifdef __wasm__
        __builtin_trap();
#else
        abort();
#endif
    }
    return payload;
}

void tree_sitter_swift_external_scanner_destroy(void *payload) {
    free(payload);
}

void tree_sitter_swift_external_scanner_reset(void *payload) {
    struct ScannerState *state = (struct ScannerState *)payload;
    state->ongoing_raw_str_hash_count = 0;
    state->ongoing_raw_str_is_multiline = false;
}

unsigned tree_sitter_swift_external_scanner_serialize(void *payload, char *buffer) {
    struct ScannerState *state = (struct ScannerState *)payload;
    uint32_t hash_count = state->ongoing_raw_str_hash_count;
    buffer[0] = (hash_count >> 24) & 0xff;
    buffer[1] = (hash_count >> 16) & 0xff;
    buffer[2] = (hash_count >> 8) & 0xff;
    buffer[3] = (hash_count) & 0xff;
    buffer[4] = state->ongoing_raw_str_is_multiline;
    return 5;
}

void tree_sitter_swift_external_scanner_deserialize(
    void *payload,
    const char *buffer,
    unsigned length
) {
    if (length < 5) {
        return;
    }

    uint32_t hash_count = (
                              (((uint32_t) (uint8_t) buffer[0]) << 24) |
                              (((uint32_t) (uint8_t) buffer[1]) << 16) |
                              (((uint32_t) (uint8_t) buffer[2]) << 8) |
                              (((uint32_t) (uint8_t) buffer[3]))
                          );
    struct ScannerState *state = (struct ScannerState *)payload;
    state->ongoing_raw_str_hash_count = hash_count;
    state->ongoing_raw_str_is_multiline = buffer[4];
}

static void advance(TSLexer *lexer) {
    lexer->advance(lexer, false);
}

static bool should_treat_as_wspace(int32_t character) {
    return iswspace(character) || (((int32_t) ';') == character);
}

static bool any_reserved_ops(uint8_t *encountered_reserved_ops) {
    for (int op_idx = 0; op_idx < RESERVED_OP_COUNT; op_idx++) {
        if (encountered_reserved_ops[op_idx] == 2) {
            return true;
        }
    }

    return false;
}

static bool is_legal_custom_operator(
    int32_t char_idx,
    int32_t first_char,
    int32_t cur_char
) {
    bool is_first_char = !char_idx;
    switch (cur_char) {
    case '=':
    case '-':
    case '+':
    case '!':
    case '%':
    case '<':
    case '>':
    case '&':
    case '|':
    case '^':
    case '?':
    case '~':
        return true;
    case '.':
        // Grammar allows `.` for any operator that starts with `.`
        return is_first_char || first_char == '.';
    case '*':
    case '/':
        // Not listed in the grammar, but `/*` and `//` can't be the start of an operator since they start comments
        return char_idx != 1 || first_char != '/';
    default:
        if (
            (cur_char >= 0x00A1 && cur_char <= 0x00A7) ||
            (cur_char == 0x00A9) ||
            (cur_char == 0x00AB) ||
            (cur_char == 0x00AC) ||
            (cur_char == 0x00AE) ||
            (cur_char >= 0x00B0 && cur_char <= 0x00B1) ||
            (cur_char == 0x00B6) ||
            (cur_char == 0x00BB) ||
            (cur_char == 0x00BF) ||
            (cur_char == 0x00D7) ||
            (cur_char == 0x00F7) ||
            (cur_char >= 0x2016 && cur_char <= 0x2017) ||
            (cur_char >= 0x2020 && cur_char <= 0x2027) ||
            (cur_char >= 0x2030 && cur_char <= 0x203E) ||
            (cur_char >= 0x2041 && cur_char <= 0x2053) ||
            (cur_char >= 0x2055 && cur_char <= 0x205E) ||
            (cur_char >= 0x2190 && cur_char <= 0x23FF) ||
            (cur_char >= 0x2500 && cur_char <= 0x2775) ||
            (cur_char >= 0x2794 && cur_char <= 0x2BFF) ||
            (cur_char >= 0x2E00 && cur_char <= 0x2E7F) ||
            (cur_char >= 0x3001 && cur_char <= 0x3003) ||
            (cur_char >= 0x3008 && cur_char <= 0x3020) ||
            (cur_char == 0x3030)
        ) {
            return true;
        } else if (
            (cur_char >= 0x0300 && cur_char <= 0x036f) ||
            (cur_char >= 0x1DC0 && cur_char <= 0x1DFF) ||
            (cur_char >= 0x20D0 && cur_char <= 0x20FF) ||
            (cur_char >= 0xFE00 && cur_char <= 0xFE0F) ||
            (cur_char >= 0xFE20 && cur_char <= 0xFE2F) ||
            (cur_char >= 0xE0100 && cur_char <= 0xE01EF)
        ) {
            return !is_first_char;
        } else {
            return false;
        }
    }
}

/// Collects valid fixed operators that can begin with the character.
static uint32_t collect_fixed_operator_candidates(
    int32_t character,
    const bool *valid_symbols,
    uint8_t *candidates
) {
    uint32_t count = 0;
    switch (character) {
    case '-':
        if (valid_symbols[ARROW_OPERATOR]) {
            candidates[count++] = OPERATOR_INDEX_ARROW;
        }
        if (valid_symbols[MINUS_THEN_WS]) {
            candidates[count++] = OPERATOR_INDEX_MINUS_THEN_WHITESPACE;
        }
        break;
    case '.':
        if (valid_symbols[DOT_OPERATOR]) {
            candidates[count++] = OPERATOR_INDEX_DOT;
        }
        break;
    case '&':
        if (valid_symbols[CONJUNCTION_OPERATOR]) {
            candidates[count++] = OPERATOR_INDEX_CONJUNCTION;
        }
        break;
    case '|':
        if (valid_symbols[DISJUNCTION_OPERATOR]) {
            candidates[count++] = OPERATOR_INDEX_DISJUNCTION;
        }
        break;
    case '?':
        if (
            valid_symbols[NIL_COALESCING_OPERATOR] ||
            valid_symbols[DOUBLE_OPTIONAL]
        ) {
            candidates[count++] = OPERATOR_INDEX_NIL_COALESCING;
        }
        break;
    case '=':
        if (valid_symbols[EQUAL_SIGN]) {
            candidates[count++] = OPERATOR_INDEX_EQUAL_SIGN;
        }
        if (valid_symbols[EQ_EQ]) {
            candidates[count++] = OPERATOR_INDEX_EQUALITY;
        }
        break;
    case '+':
        if (valid_symbols[PLUS_THEN_WS]) {
            candidates[count++] = OPERATOR_INDEX_PLUS_THEN_WHITESPACE;
        }
        break;
    case '!':
        if (valid_symbols[BANG]) {
            candidates[count++] = OPERATOR_INDEX_BANG;
        }
        break;
    case 't':
        if (valid_symbols[THROWS_KEYWORD]) {
            candidates[count++] = OPERATOR_INDEX_THROWS;
        }
        break;
    case 'r':
        if (valid_symbols[RETHROWS_KEYWORD]) {
            candidates[count++] = OPERATOR_INDEX_RETHROWS;
        }
        break;
    case 'd':
        if (valid_symbols[DEFAULT_KEYWORD]) {
            candidates[count++] = OPERATOR_INDEX_DEFAULT;
        }
        break;
    case 'w':
        if (valid_symbols[WHERE_KEYWORD]) {
            candidates[count++] = OPERATOR_INDEX_WHERE;
        }
        break;
    case 'e':
        if (valid_symbols[ELSE_KEYWORD]) {
            candidates[count++] = OPERATOR_INDEX_ELSE;
        }
        break;
    case 'c':
        if (valid_symbols[CATCH_KEYWORD]) {
            candidates[count++] = OPERATOR_INDEX_CATCH;
        }
        break;
    case 'a':
        if (valid_symbols[AS_KEYWORD]) {
            candidates[count++] = OPERATOR_INDEX_AS;
        }
        if (valid_symbols[AS_QUEST]) {
            candidates[count++] = OPERATOR_INDEX_AS_QUESTION;
        }
        if (valid_symbols[AS_BANG]) {
            candidates[count++] = OPERATOR_INDEX_AS_BANG;
        }
        if (valid_symbols[ASYNC_KEYWORD]) {
            candidates[count++] = OPERATOR_INDEX_ASYNC;
        }
        break;
    default:
        break;
    }
    return count;
}

/// Progress through the rest of a line that follows a `/` which may open a regex literal.
struct RegexScan {
    bool escaped;
    bool in_class;
    bool after_blank;
    bool saw_closing_slash;
    uint32_t group_depth;
    enum { REGEX_UNDECIDED, REGEX_CLOSED, REGEX_IMPOSSIBLE } outcome;
};

/// Reads the next character after the opening `/`. A literal closes at the first unescaped `/` on the
/// line, which may not follow a space or tab, or begin a comment. As in Swift, a `)` that closes no group means that the
/// `/` was an operator, as in `reduce(1, /^) / 2`.
static void scan_regex_char(struct RegexScan *scan, int32_t c) {
    if (scan->outcome != REGEX_UNDECIDED) {
        return;
    }

    if (scan->saw_closing_slash) {
        scan->outcome = c == '/' || c == '*' ? REGEX_IMPOSSIBLE : REGEX_CLOSED;
        return;
    }

    bool after_blank = scan->after_blank;
    scan->after_blank = false;
    if (c == '\n' || c == '\r' || c == '\0') {
        scan->outcome = REGEX_IMPOSSIBLE;
    } else if (scan->escaped) {
        scan->escaped = false;
    } else if (c == '\\') {
        scan->escaped = true;
    } else if (c == '/') {
        if (after_blank) {
            scan->outcome = REGEX_IMPOSSIBLE;
        } else {
            scan->saw_closing_slash = true;
        }
    } else if (c == ' ' || c == '\t') {
        scan->after_blank = true;
    } else if (scan->in_class) {
        scan->in_class = c != ']';
    } else if (c == '[') {
        scan->in_class = true;
    } else if (c == '(') {
        scan->group_depth += 1;
    } else if (c == ')') {
        if (scan->group_depth == 0) {
            scan->outcome = REGEX_IMPOSSIBLE;
        } else {
            scan->group_depth -= 1;
        }
    }
}

static bool eat_operators(
    TSLexer *lexer,
    const bool *valid_symbols,
    bool mark_end,
    bool token_is_immediate,
    const int32_t prior_char,
    enum TokenType *symbol_result
) {
    int32_t first_char = prior_char ? prior_char : lexer->lookahead;
    bool possible_custom_operator = valid_symbols[CUSTOM_OPERATOR] &&
                                    is_legal_custom_operator(0, first_char, first_char);
    uint8_t possible_operators[4];
    uint32_t possible_operator_count = collect_fixed_operator_candidates(
                                           first_char,
                                           valid_symbols,
                                           possible_operators
                                       );
    if (possible_operator_count == 0 && !possible_custom_operator) {
        return false;
    }

    uint8_t reserved_operators[RESERVED_OP_COUNT];
    if (possible_custom_operator) {
        for (int op_idx = 0; op_idx < RESERVED_OP_COUNT; op_idx++) {
            reserved_operators[op_idx] = RESERVED_OPS[op_idx][0] == first_char;
        }
    }

    int32_t last_examined_char = first_char;

    // Where an operand is expected (a `.foo` may start here, and no infix operator may), a `/` with a
    // closing `/` opens a regex literal, even when an operator character follows it (`/^a/`).
    bool may_be_regex = first_char == '/' && valid_symbols[DOT_OPERATOR] &&
                        !valid_symbols[CONJUNCTION_OPERATOR];
    struct RegexScan regex_scan = {0};

    int32_t str_idx = prior_char ? 1 : 0;
    int32_t full_match = -1;
    while(true) {
        uint32_t candidate_idx = 0;
        while (candidate_idx < possible_operator_count) {
            int op_idx = possible_operators[candidate_idx];

            if (OPERATORS[op_idx][str_idx] == '\0') {
                // Make sure that the operator is allowed to have the next character as its lookahead.
                enum IllegalTerminatorGroup illegal_terminators = OP_ILLEGAL_TERMINATORS[op_idx];
                switch (lexer->lookahead) {
                // See "Operators":
                // https://docs.swift.org/swift-book/ReferenceManual/LexicalStructure.html#ID418
                case '/':
                case '=':
                case '-':
                case '+':
                case '!':
                case '*':
                case '%':
                case '<':
                case '>':
                case '&':
                case '|':
                case '^':
                case '?':
                case '~':
                    if (illegal_terminators == OPERATOR_SYMBOLS) {
                        break;
                    } // Otherwise, intentionally fall through to the OPERATOR_OR_DOT case
                // fall through
                case '.':
                    if (illegal_terminators == OPERATOR_OR_DOT) {
                        break;
                    } // Otherwise, fall through to DEFAULT which checks its groups directly
                // fall through
                default:
                    if (iswalnum(lexer->lookahead) && illegal_terminators == ALPHANUMERIC) {
                        break;
                    }

                    if (!iswspace(lexer->lookahead) && illegal_terminators == NON_WHITESPACE) {
                        break;
                    }

                    full_match = op_idx;
                    if (mark_end) {
                        lexer->mark_end(lexer);
                    }
                }

                possible_operator_count -= 1;
                possible_operators[candidate_idx] = possible_operators[possible_operator_count];
                continue;
            }

            if (OPERATORS[op_idx][str_idx] != lexer->lookahead) {
                possible_operator_count -= 1;
                possible_operators[candidate_idx] = possible_operators[possible_operator_count];
                continue;
            }

            candidate_idx += 1;
        }

        if (possible_custom_operator) {
            for (int op_idx = 0; op_idx < RESERVED_OP_COUNT; op_idx++) {
                if (!reserved_operators[op_idx]) {
                    continue;
                }

                if (RESERVED_OPS[op_idx][str_idx] == '\0') {
                    reserved_operators[op_idx] = 0;
                    continue;
                }

                if (RESERVED_OPS[op_idx][str_idx] != lexer->lookahead) {
                    reserved_operators[op_idx] = 0;
                    continue;
                }

                if (RESERVED_OPS[op_idx][str_idx + 1] == '\0') {
                    reserved_operators[op_idx] = 2;
                    continue;
                }
            }
        }

        possible_custom_operator = possible_custom_operator && is_legal_custom_operator(
                                       str_idx,
                                       first_char,
                                       lexer->lookahead
                                   );

        uint32_t encountered_ops = possible_operator_count;
        if (encountered_ops == 0) {
            if (!possible_custom_operator) {
                break;
            } else if (mark_end && full_match == -1) {
                lexer->mark_end(lexer);
            }
        }

        last_examined_char = lexer->lookahead;
        if (str_idx > 0) {
            scan_regex_char(&regex_scan, last_examined_char);
        }
        lexer->advance(lexer, false);
        str_idx += 1;

        if (encountered_ops == 0 && !is_legal_custom_operator(
                    str_idx,
                    first_char,
                    lexer->lookahead
                )) {
            break;
        }
    }

    if (full_match != -1) {
        // We have a match -- first see if that match has a symbol that suppresses it. For example, in `try!`, we do not
        // want to emit the `!` as a symbol in our scanner, because we want the parser to have the chance to parse it as
        // an immediate token.
        uint64_t suppressing_symbols = OP_SYMBOL_SUPPRESSOR[full_match];
        if (suppressing_symbols) {
            for (uint64_t suppressor = 0; suppressor < TOKEN_COUNT; suppressor++) {
                if (!(suppressing_symbols & 1ULL << suppressor)) {
                    continue;
                }

                // The suppressing symbol is valid in this position, so skip it.
                if (valid_symbols[suppressor]) {
                    return false;
                }
            }
        }
        enum TokenType matched_symbol = OP_SYMBOLS[full_match];
        if (
            matched_symbol == NIL_COALESCING_OPERATOR &&
            valid_symbols[DOUBLE_OPTIONAL]
        ) {
            if (!token_is_immediate && !valid_symbols[NIL_COALESCING_OPERATOR]) {
                return false;
            }
            matched_symbol = token_is_immediate
                             ? DOUBLE_OPTIONAL
                             : NIL_COALESCING_OPERATOR;
        }
        *symbol_result = matched_symbol;
        return true;
    }

    if (possible_custom_operator && !any_reserved_ops(reserved_operators)) {
        if ((last_examined_char != '<' || iswspace(lexer->lookahead)) && mark_end) {
            lexer->mark_end(lexer);
        }
        // Looking further along the line does not move the end of the operator.
        while (may_be_regex && regex_scan.outcome == REGEX_UNDECIDED) {
            scan_regex_char(&regex_scan, lexer->lookahead);
            lexer->advance(lexer, false);
        }
        if (may_be_regex && regex_scan.outcome == REGEX_CLOSED) {
            return false;
        }
        *symbol_result = CUSTOM_OPERATOR;
        return true;
    }

    return false;
}

// During error recovery every symbol is valid, the implicit semicolon included, so this does not apply.
static bool is_in_string_literal(const bool *valid_symbols) {
    return valid_symbols[IN_STRING_LITERAL] && !valid_symbols[IMPLICIT_SEMI];
}

static enum ParseDirective eat_comment(
    TSLexer *lexer,
    const bool *valid_symbols,
    bool mark_end,
    enum TokenType *symbol_result
) {
    if (lexer->lookahead != '/') {
        return CONTINUE_PARSING_NOTHING_FOUND;
    }

    advance(lexer);

    if (lexer->lookahead != '*') {
        return CONTINUE_PARSING_SLASH_CONSUMED;
    }

    advance(lexer);

    bool after_star = false;
    unsigned nesting_depth = 1;
    for (;;) {
        switch (lexer->lookahead) {
        case '\0':
            return STOP_PARSING_END_OF_FILE;
        case '*':
            advance(lexer);
            after_star = true;
            break;
        case '/':
            if (after_star) {
                advance(lexer);
                after_star = false;
                nesting_depth--;
                if (nesting_depth == 0) {
                    if (mark_end) {
                        lexer->mark_end(lexer);
                    }
                    *symbol_result = BLOCK_COMMENT;
                    return STOP_PARSING_TOKEN_FOUND;
                }
            } else {
                advance(lexer);
                after_star = false;
                if (lexer->lookahead == '*') {
                    nesting_depth++;
                    advance(lexer);
                }
            }
            break;
        default:
            advance(lexer);
            after_star = false;
            break;
        }
    }
}

/// What the first token of a line means for the line before it.
enum LineStart {
    /// The line starts a new statement.
    LINE_STARTS_STATEMENT,
    /// The line continues the statement, with a token that the internal lexer reads.
    LINE_CONTINUES,
    /// The line continues the statement, with a token that the scanner has read and marked the end of.
    LINE_CONTINUES_WITH_TOKEN
};

/// Decides whether the line that begins here continues the previous one. Swift reads an operator with whitespace on
/// both sides as a binary operator, and one with whitespace on its left only as a prefix operator; the line break is
/// whitespace on the left, so what follows the operator settles it. A comment counts as whitespace. `prior_char` is
/// the first character of the line if it has already been consumed, or `\0`.
static enum LineStart eat_line_start(
    TSLexer *lexer,
    const bool *valid_symbols,
    const int32_t prior_char,
    enum TokenType *symbol_result
) {
    int32_t first_char = prior_char ? prior_char : lexer->lookahead;

    // `is` is a reserved word, so it can only be the cast check.
    if (first_char == 'i') {
        advance(lexer);
        if (lexer->lookahead != 's') {
            return LINE_STARTS_STATEMENT;
        }
        advance(lexer);
        return iswalnum(lexer->lookahead) || lexer->lookahead == '_' ? LINE_STARTS_STATEMENT : LINE_CONTINUES;
    }

    bool saw_operator = eat_operators(
                            lexer,
                            valid_symbols,
                            /* mark_end */ false,
                            /* token_is_immediate */ false,
                            prior_char,
                            symbol_result
                        );
    // These either never begin a statement, or have their own rule for the character that may follow them.
    if (saw_operator && *symbol_result != CUSTOM_OPERATOR) {
        if (!is_cross_semi_token(*symbol_result)) {
            return LINE_STARTS_STATEMENT;
        }
        lexer->mark_end(lexer);
        return LINE_CONTINUES_WITH_TOKEN;
    }

    if (!saw_operator && !is_legal_custom_operator(0, first_char, first_char)) {
        return LINE_STARTS_STATEMENT;
    }

    // Read the rest of the operator, then look at what follows it. A scanner token ends with the operator, so mark its
    // end; otherwise leave the mark before the operator, where an implicit semicolon goes.
    bool before_comment = false;
    while (!before_comment && is_legal_custom_operator(2, first_char, lexer->lookahead)) {
        if (lexer->lookahead == '/') {
            if (saw_operator) {
                lexer->mark_end(lexer);
            }
            advance(lexer);
            before_comment = lexer->lookahead == '/' || lexer->lookahead == '*';
        } else {
            advance(lexer);
        }
    }

    bool spaced = before_comment || lexer->lookahead == '\0' || iswspace(lexer->lookahead);
    if (saw_operator) {
        if (!spaced) {
            return LINE_STARTS_STATEMENT;
        }
        if (!before_comment) {
            lexer->mark_end(lexer);
        }
        return LINE_CONTINUES_WITH_TOKEN;
    }

    if (!spaced) {
        // Only an operator that has a prefix form can start a statement; so can a `<#placeholder#>`.
        bool has_prefix_form = first_char == '&' || first_char == '~' || first_char == '+' || first_char == '-' ||
                               first_char == '!' || first_char == '.' || first_char == '/' ||
                               (first_char == '<' && lexer->lookahead == '#');
        return has_prefix_form ? LINE_STARTS_STATEMENT : LINE_CONTINUES;
    }

    // `...` alone on its line is the unbounded range, so an operator starting with `.` needs its operand beside it.
    if (first_char == '.') {
        while (lexer->lookahead == ' ' || lexer->lookahead == '\t') {
            advance(lexer);
        }
        if (before_comment || lexer->lookahead == '/' || lexer->lookahead == '\n' || lexer->lookahead == '\r' || lexer->lookahead == '\0') {
            return LINE_STARTS_STATEMENT;
        }
    }

    return LINE_CONTINUES;
}

/// Words that, at the start of a line, continue a declaration whose modifier ended the previous line. These are
/// reserved, so they never begin an expression.
static const char* DECLARATION_KEYWORDS[] = {
    "associatedtype", "case", "class", "deinit", "enum", "extension", "fileprivate", "func", "import", "init",
    "inout", "internal", "let", "operator", "precedencegroup", "private", "protocol", "public", "static", "struct",
    "subscript", "typealias", "var"
};

/// Words with the same role that are also legal identifiers, so they only count when another word follows them.
static const char* CONTEXTUAL_DECLARATION_WORDS[] = {
    "actor", "async", "borrowing", "consuming", "convenience", "distributed", "dynamic", "final", "indirect", "infix",
    "lazy", "macro", "mutating", "nonisolated", "nonmutating", "open", "optional", "override", "package", "postfix",
    "prefix", "required", "unowned", "weak"
};

#define MAX_DECLARATION_WORD_LENGTH 15

static bool is_identifier_char(int32_t character) {
    return iswalnum(character) || character == '_';
}

/// Consumes the next word and reports whether it shows that a declaration continues onto this line.
static bool eat_declaration_word(TSLexer *lexer) {
    char word[MAX_DECLARATION_WORD_LENGTH + 1];
    uint32_t length = 0;
    while (is_identifier_char(lexer->lookahead)) {
        if (length == MAX_DECLARATION_WORD_LENGTH || lexer->lookahead > 127) {
            return false;
        }

        word[length++] = (char) lexer->lookahead;
        lexer->advance(lexer, false);
    }
    word[length] = '\0';

    for (size_t i = 0; i < sizeof(DECLARATION_KEYWORDS) / sizeof(char*); i++) {
        if (strcmp(word, DECLARATION_KEYWORDS[i]) == 0) {
            return true;
        }
    }

    for (size_t i = 0; i < sizeof(CONTEXTUAL_DECLARATION_WORDS) / sizeof(char*); i++) {
        if (strcmp(word, CONTEXTUAL_DECLARATION_WORDS[i]) == 0) {
            while (iswspace(lexer->lookahead)) {
                lexer->advance(lexer, false);
            }

            return iswalpha(lexer->lookahead) || lexer->lookahead == '@';
        }
    }

    return false;
}

// Whether `c` can be part of a plain identifier. Every non-ASCII character that is not whitespace counts.
static bool is_label_char(int32_t c) {
    return c == '_' || iswalnum(c) || (c > 127 && !iswspace(c));
}

static bool is_label_start(int32_t c) {
    return c == '`' || (is_label_char(c) && !iswdigit(c));
}

// A line that starts `label: {` continues the call above it with a labeled trailing closure, as it does
// in Swift: no statement starts that way, apart from a `default:` case whose body is a closure.
//
// The lexer is at the start of the label, or part of the way into it where `eat_operators` has tried it
// as a keyword; `first_char` is where the label started.
static bool is_at_labeled_trailing_closure(TSLexer *lexer, int32_t first_char) {
    if (!is_label_start(first_char)) {
        return false;
    }

    // Track whether the word is `default`. A partly consumed one is left to `eat_operators`.
    const char *excluded = "default";
    uint32_t length = 0;
    bool matches_excluded = lexer->lookahead == 'd';
    if (lexer->lookahead == '`') {
        lexer->advance(lexer, false);
    }

    while (is_label_char(lexer->lookahead)) {
        matches_excluded = matches_excluded && length < 7 && lexer->lookahead == excluded[length];
        length++;
        lexer->advance(lexer, false);
    }

    if (matches_excluded && length == 7) {
        return false;
    }

    if (lexer->lookahead == '`') {
        lexer->advance(lexer, false);
    }

    while (iswspace(lexer->lookahead)) {
        lexer->advance(lexer, false);
    }

    if (lexer->lookahead != ':') {
        return false;
    }
    lexer->advance(lexer, false);

    while (iswspace(lexer->lookahead)) {
        lexer->advance(lexer, false);
    }

    return lexer->lookahead == '{';
}

/// Whether a character extends the word before it, so that `#elsewhere` is a macro rather than `#else`.
static bool continues_word(int32_t character) {
    return iswalnum(character) || character == '_' || (character > 127 && !iswspace(character));
}

/// Skips whitespace and comments. Returns false at a `/` that opens no comment.
static bool skip_whitespace_and_comments(TSLexer *lexer) {
    for (;;) {
        while (iswspace(lexer->lookahead)) {
            advance(lexer);
        }

        if (lexer->lookahead != '/') {
            return true;
        }

        enum TokenType comment;
        if (eat_comment(lexer, NULL, /* mark_end */ false, &comment) == STOP_PARSING_TOKEN_FOUND) {
            continue;
        }

        if (lexer->lookahead != '/') {
            return false;
        }

        while (lexer->lookahead != '\n' && lexer->lookahead != '\0') {
            advance(lexer);
        }
    }
}

/// Skips whitespace and block comments up to the next token on this line. Returns false if the line ends first. Records
/// whether anything was skipped, and whether the token is a `/` that has been read already.
static bool skip_to_token_on_line(TSLexer *lexer, bool *skipped, bool *slash_consumed) {
    for (;;) {
        while (iswspace(lexer->lookahead)) {
            if (lexer->lookahead == '\n' || lexer->lookahead == '\r') {
                return false;
            }
            advance(lexer);
            *skipped = true;
        }

        if (lexer->lookahead != '/') {
            return lexer->lookahead != '\0';
        }

        advance(lexer);
        if (lexer->lookahead == '/') {
            return false;
        }
        if (lexer->lookahead != '*') {
            *slash_consumed = true;
            return true;
        }
        advance(lexer);
        *skipped = true;

        unsigned nesting_depth = 1;
        int32_t previous = '\0';
        while (nesting_depth > 0) {
            int32_t current = lexer->lookahead;
            // As in Swift, what follows a comment that spans lines is at the start of a line.
            if (current == '\0' || current == '\n' || current == '\r') {
                return false;
            }
            advance(lexer);
            if (previous == '*' && current == '/') {
                nesting_depth--;
                previous = '\0';
            } else if (previous == '/' && current == '*') {
                nesting_depth++;
                previous = '\0';
            } else {
                previous = current;
            }
        }
    }
}

/// Reads `unsafe` where it is an operator, following Swift's rule. The operand has to be on the same line. A `(`, `[`, `.`
/// or operator that touches the word continues an expression that starts with a variable of that name; after whitespace or
/// a comment, it starts the operand, unless it is an operator with whitespace on both sides, which is a binary one.
static bool eat_unsafe_operator(TSLexer *lexer, const bool *valid_symbols, enum TokenType *symbol_result) {
    for (const char *c = "unsafe"; *c; c++) {
        if (lexer->lookahead != *c) {
            return false;
        }
        advance(lexer);
    }
    if (continues_word(lexer->lookahead)) {
        return false;
    }
    lexer->mark_end(lexer);

    *symbol_result = UNSAFE_OPERATOR;
    bool spaced = false;
    bool slash_consumed = false;
    if (!skip_to_token_on_line(lexer, &spaced, &slash_consumed)) {
        return false;
    }

    int32_t next = slash_consumed ? '/' : lexer->lookahead;
    switch (next) {
    case '{':
        *symbol_result = UNSAFE_BEFORE_BRACE;
        return valid_symbols[UNSAFE_BEFORE_BRACE];
    case '"':
    case '`':
    case '#':
    case '@':
    case '\\':
        return true;
    case ')':
    case ']':
    case '}':
    case ',':
    case ':':
    case ';':
    // A ternary's `?`.
    case '?':
        return false;
    default:
        break;
    }

    if (!spaced) {
        return false;
    }

    if (is_legal_custom_operator(0, next, next)) {
        // None of these has a prefix form.
        if (next == '=' || next == '*' || next == '%' || next == '<' || next == '>' || next == '|' || next == '^') {
            return false;
        }
        if (!slash_consumed) {
            advance(lexer);
        }
        while (is_legal_custom_operator(2, next, lexer->lookahead)) {
            advance(lexer);
        }
        return lexer->lookahead != '\0' && !iswspace(lexer->lookahead) && lexer->lookahead != ')' &&
               lexer->lookahead != ']' && lexer->lookahead != '}' && lexer->lookahead != ',';
    }

    // Reserved words that continue an expression or end it, such as `unsafe` naming a closure's parameter in
    // `{ unsafe in ... }`.
    char word[6] = {0};
    for (uint32_t length = 0; continues_word(lexer->lookahead); length++) {
        if (length == sizeof(word) - 1 || lexer->lookahead > 127) {
            return true;
        }
        word[length] = (char) lexer->lookahead;
        advance(lexer);
    }
    return strcmp(word, "as") != 0 && strcmp(word, "is") != 0 && strcmp(word, "in") != 0 &&
           strcmp(word, "else") != 0 && strcmp(word, "where") != 0;
}

/// Whether the `#if` here applies to the expression before it. As in Swift, it does if its first branch starts with a
/// member (`.padding()`), which may sit inside further `#if`s. The end of the token is not marked.
static bool is_at_postfix_if(TSLexer *lexer) {
    while (lexer->lookahead == '#') {
        advance(lexer);
        if (lexer->lookahead != 'i') {
            return false;
        }
        advance(lexer);
        if (lexer->lookahead != 'f') {
            return false;
        }
        advance(lexer);
        if (continues_word(lexer->lookahead)) {
            return false;
        }

        // The condition runs to the end of the line, or of the line that closes its parentheses.
        uint32_t paren_depth = 0;
        while (lexer->lookahead != '\0' && (paren_depth > 0 || lexer->lookahead != '\n')) {
            if (lexer->lookahead == '/') {
                enum TokenType comment;
                if (eat_comment(lexer, NULL, /* mark_end */ false, &comment) == STOP_PARSING_TOKEN_FOUND) {
                    continue;
                }
                if (lexer->lookahead != '/') {
                    return false;
                }
                while (lexer->lookahead != '\n' && lexer->lookahead != '\0') {
                    advance(lexer);
                }
                continue;
            }

            if (lexer->lookahead == '(') {
                paren_depth++;
            } else if (lexer->lookahead == ')' && paren_depth > 0) {
                paren_depth--;
            }
            advance(lexer);
        }

        if (!skip_whitespace_and_comments(lexer)) {
            return false;
        }
    }

    if (lexer->lookahead != '.') {
        return false;
    }
    advance(lexer);

    while (lexer->lookahead == ' ' || lexer->lookahead == '\t') {
        advance(lexer);
    }

    // `.0` is a member of a tuple.
    return is_label_start(lexer->lookahead) || iswdigit(lexer->lookahead);
}

/// Whether a `#if` here may apply to the expression before it. Where a directive may stand on its own, as at the start of
/// a block or during error recovery, it does not.
static bool may_be_postfix_if(TSLexer *lexer, const bool *valid_symbols) {
    return lexer->lookahead == '#' && valid_symbols[POSTFIX_IF_MARKER] && !valid_symbols[DIRECTIVE_IF];
}

static enum ParseDirective eat_whitespace(
    TSLexer *lexer,
    const bool *valid_symbols,
    enum TokenType *symbol_result,
    bool *saw_line_break
) {
    enum ParseDirective ws_directive = CONTINUE_PARSING_NOTHING_FOUND;
    bool semi_is_valid = valid_symbols[IMPLICIT_SEMI] && valid_symbols[EXPLICIT_SEMI];
    uint32_t lookahead;
    while (should_treat_as_wspace(lookahead = lexer->lookahead)) {
        if (lookahead == ';') {
            if (semi_is_valid) {
                ws_directive = STOP_PARSING_TOKEN_FOUND;
                lexer->advance(lexer, false);
                lexer->mark_end(lexer);
            }

            break;
        }

        lexer->advance(lexer, true);

        lexer->mark_end(lexer);

        if (lookahead == '\n' || lookahead == '\r') {
            *saw_line_break = true;
        }

        if (ws_directive == CONTINUE_PARSING_NOTHING_FOUND && (lookahead == '\n' || lookahead == '\r')) {
            ws_directive = CONTINUE_PARSING_TOKEN_FOUND;
        }
    }

    enum ParseDirective any_comment = CONTINUE_PARSING_NOTHING_FOUND;
    if (ws_directive == CONTINUE_PARSING_TOKEN_FOUND && lookahead == '/') {
        bool has_seen_single_comment = false;
        while (lexer->lookahead == '/') {
            // It's possible that this is a comment - start an exploratory mission to find out, and if it is, look for what
            // comes after it. We care about what comes after it for the purpose of suppressing the newline.

            enum TokenType multiline_comment_result;
            any_comment = eat_comment(lexer, valid_symbols, /* mark_end */ false, &multiline_comment_result);
            if (any_comment == STOP_PARSING_TOKEN_FOUND) {
                // This is a multiline comment. This scanner should be parsing those, so we might want to bail out and
                // emit it instead. However, we only want to do that if we haven't advanced through a _single_ line
                // comment on the way - otherwise that will get lumped into this.
                if (!has_seen_single_comment) {
                    lexer->mark_end(lexer);
                    *symbol_result = multiline_comment_result;
                    return STOP_PARSING_TOKEN_FOUND;
                }
            } else if (any_comment == STOP_PARSING_END_OF_FILE) {
                return STOP_PARSING_END_OF_FILE;
            } else if (any_comment == CONTINUE_PARSING_SLASH_CONSUMED) {
                // We accidentally ate a slash. If it may begin an operator or a regex literal, and a statement could
                // end here, decide now whether it does.
                if (semi_is_valid && lexer->lookahead != '/') {
                    switch (eat_line_start(lexer, valid_symbols, '/', symbol_result)) {
                    case LINE_STARTS_STATEMENT:
                        // The end is still marked before the slash.
                        *symbol_result = IMPLICIT_SEMI;
                        return STOP_PARSING_TOKEN_FOUND;
                    case LINE_CONTINUES_WITH_TOKEN:
                        return STOP_PARSING_TOKEN_FOUND;
                    case LINE_CONTINUES:
                        return STOP_PARSING_NOTHING_FOUND;
                    }
                }

                // Otherwise bail out, say we saw nothing, and let the next pass take it from after the newline.
                return CONTINUE_PARSING_SLASH_CONSUMED;
            } else if (lexer->lookahead == '/') {
                // There wasn't a multiline comment, which we know means that the comment parser ate its `/` and then
                // bailed out. If it had seen anything comment-like after that first `/` it would have continued going
                // and eventually had a well-formed comment or an EOF. Thus, if we're currently looking at a `/`, it's
                // the second one of those and it means we have a single-line comment.
                has_seen_single_comment = true;
                while (lexer->lookahead != '\n' && lexer->lookahead != '\0') {
                    lexer->advance(lexer, true);
                }
            } else if (iswspace(lexer->lookahead)) {
                // We didn't see any type of comment - in fact, we saw an operator that we don't normally treat as an
                // operator. Still, this is a reason to stop parsing.
                return STOP_PARSING_NOTHING_FOUND;
            }

            // If we skipped through some comment, we're at whitespace now, so advance.
            while(iswspace(lexer->lookahead)) {
                any_comment = CONTINUE_PARSING_NOTHING_FOUND; // We're advancing, so clear out the comment
                lexer->advance(lexer, true);
            }
        }

        // Every symbol is valid during error recovery, so the marker says nothing there.
        if (valid_symbols[MODIFIER_MARKER] && !valid_symbols[RAW_STR_END_PART] && iswalpha(lexer->lookahead)) {
            if (eat_declaration_word(lexer)) {
                return STOP_PARSING_NOTHING_FOUND;
            }

            *symbol_result = IMPLICIT_SEMI;
            return STOP_PARSING_TOKEN_FOUND;
        }

        // Leave the comment to be read on its own; the next pass takes the directive from after it.
        if (lexer->lookahead == '#' && !semi_is_valid &&
                (valid_symbols[POSTFIX_IF_MARKER] || valid_symbols[DIRECTIVE_ENDIF])) {
            return STOP_PARSING_NOTHING_FOUND;
        }

        if (semi_is_valid && may_be_postfix_if(lexer, valid_symbols)) {
            if (is_at_postfix_if(lexer)) {
                return STOP_PARSING_NOTHING_FOUND;
            }

            *symbol_result = IMPLICIT_SEMI;
            return STOP_PARSING_TOKEN_FOUND;
        }

        enum TokenType operator_result;
        int32_t first_char = lexer->lookahead;
        bool saw_operator = eat_operators(
                                lexer,
                                valid_symbols,
                                /* mark_end */ false,
                                /* token_is_immediate */ false,
                                '\0',
                                &operator_result
                            );
        if (saw_operator) {
            // The operator we saw should suppress the newline, so bail out.
            return STOP_PARSING_NOTHING_FOUND;
        } else if (semi_is_valid && is_at_labeled_trailing_closure(lexer, first_char)) {
            return STOP_PARSING_NOTHING_FOUND;
        } else {
            // Promote the implicit newline to an explicit one so we don't check for operators again.
            *symbol_result = IMPLICIT_SEMI;
            ws_directive = STOP_PARSING_TOKEN_FOUND;
        }
    }

    // Let's consume operators that can live after a "semicolon" style newline. Before we do that, though, we want to
    // check for a set of characters that we do not consume, but that still suppress the semi.
    if (ws_directive == CONTINUE_PARSING_TOKEN_FOUND) {
        for (int i = 0; i < NON_CONSUMING_CROSS_SEMI_CHAR_COUNT; i++) {
            if (NON_CONSUMING_CROSS_SEMI_CHARS[i] == lookahead) {
                return CONTINUE_PARSING_NOTHING_FOUND;
            }
        }
    }

    if (semi_is_valid && ws_directive != CONTINUE_PARSING_NOTHING_FOUND) {
        // If the upcoming token is a compiler directive (`#if`/`#elseif`/`#else`/`#endif`) that is
        // valid in this parse state, prefer emitting the directive over an implicit semicolon. This
        // matters when a directive is the *first* member of a type body (e.g. a `#if` directly after
        // a `{`): there both a separator-style semi and the directive are valid, but the semi has no
        // slot in the grammar, so emitting it produces a spurious error. Suppressing the semi here
        // lets the directive be scanned instead. In a genuine separator position (e.g. between two
        // members) the directive tokens are not valid until the semi has been consumed, so this does
        // not interfere with using a newline as a member/statement separator.
        bool directive_is_valid = valid_symbols[DIRECTIVE_IF] || valid_symbols[DIRECTIVE_ELSEIF] ||
            valid_symbols[DIRECTIVE_ELSE] || valid_symbols[DIRECTIVE_ENDIF];
        if (lookahead == '#' && directive_is_valid) {
            return CONTINUE_PARSING_NOTHING_FOUND;
        }

        if (may_be_postfix_if(lexer, valid_symbols)) {
            *symbol_result = is_at_postfix_if(lexer) ? POSTFIX_IF_MARKER : IMPLICIT_SEMI;
            return STOP_PARSING_TOKEN_FOUND;
        }

        *symbol_result = lookahead == ';' ? EXPLICIT_SEMI : IMPLICIT_SEMI;

        if (valid_symbols[MODIFIER_MARKER] && !valid_symbols[RAW_STR_END_PART] && iswalpha(lexer->lookahead)) {
            return eat_declaration_word(lexer) ? STOP_PARSING_NOTHING_FOUND : STOP_PARSING_TOKEN_FOUND;
        }

        return ws_directive;
    }

    return CONTINUE_PARSING_NOTHING_FOUND;
}

#define DIRECTIVE_COUNT 4
const char* DIRECTIVES[OPERATOR_COUNT] = {
    "if",
    "elseif",
    "else",
    "endif"
};

const enum TokenType DIRECTIVE_SYMBOLS[DIRECTIVE_COUNT] = {
    DIRECTIVE_IF,
    DIRECTIVE_ELSEIF,
    DIRECTIVE_ELSE,
    DIRECTIVE_ENDIF
};

static enum TokenType find_possible_compiler_directive(TSLexer *lexer) {
    bool possible_directives[DIRECTIVE_COUNT];
    for (int dir_idx = 0; dir_idx < DIRECTIVE_COUNT; dir_idx++) {
        possible_directives[dir_idx] = true;
    }

    int32_t str_idx = 0;
    int32_t full_match = -1;
    while(true) {
        for (int dir_idx = 0; dir_idx < DIRECTIVE_COUNT; dir_idx++) {
            if (!possible_directives[dir_idx]) {
                continue;
            }

            uint8_t expected_char = DIRECTIVES[dir_idx][str_idx];
            if (expected_char == '\0') {
                if (!continues_word(lexer->lookahead)) {
                    full_match = dir_idx;
                    lexer->mark_end(lexer);
                }
                // The directive has matched in full. Stop considering it: at the
                // end of input the lookahead is 0 as well, and comparing it with
                // the terminator would carry the match past the end of the string.
                possible_directives[dir_idx] = false;
                continue;
            }

            if (expected_char != lexer->lookahead) {
                possible_directives[dir_idx] = false;
                continue;
            }
        }

        uint8_t match_count = 0;
        for (int dir_idx = 0; dir_idx < DIRECTIVE_COUNT; dir_idx += 1) {
            if (possible_directives[dir_idx]) {
                match_count += 1;
            }
        }

        if (match_count == 0) {
            break;
        }

        lexer->advance(lexer, false);
        str_idx += 1;
    }

    if (full_match == -1) {
        // No compiler directive found, so just match the starting symbol
        return HASH_SYMBOL;
    }

    return DIRECTIVE_SYMBOLS[full_match];
}

// The longest delimiter that Swift's compiler supports.
#define MAX_RAW_STR_HASH_COUNT 255

// Reads the rest of a regex literal such as `##/a/##`, from the `/` after its opening hashes. It ends at the first `/`
// that `hash_count` hashes follow, and may contain line breaks only if one follows the opening `/`.
static bool eat_multi_hash_regex(TSLexer *lexer, uint32_t hash_count, bool limit_search) {
    advance(lexer);
    bool is_multiline = lexer->lookahead == '\n' || lexer->lookahead == '\r';
    uint32_t distance = 0;
    while (lexer->lookahead != '\0') {
        if (limit_search && ++distance > MAX_RAW_STR_RECOVERY_DISTANCE) {
            return false;
        }
        if (!is_multiline && (lexer->lookahead == '\n' || lexer->lookahead == '\r')) {
            return false;
        }

        int32_t current = lexer->lookahead;
        advance(lexer);
        if (current == '\\') {
            // An escaped character cannot close the literal.
            if (lexer->lookahead != '\n' && lexer->lookahead != '\r') {
                advance(lexer);
            }
        } else if (current == '/') {
            uint32_t closing_count = 0;
            while (lexer->lookahead == '#' && closing_count < hash_count) {
                closing_count += 1;
                advance(lexer);
            }
            if (closing_count == hash_count) {
                lexer->mark_end(lexer);
                return true;
            }
        }
    }

    return false;
}

static bool eat_raw_str_part(
    struct ScannerState *state,
    TSLexer *lexer,
    const bool *valid_symbols,
    enum TokenType *symbol_result
) {
    uint32_t hash_count = state->ongoing_raw_str_hash_count;
    bool is_multiline = state->ongoing_raw_str_is_multiline;
    // The last quote consumed while reading the opening delimiter, which may also start the closing one.
    uint8_t opening_quote = '\0';
    if (!valid_symbols[RAW_STR_PART]) {
        // The directives that end a branch of a postfix `#if` are valid where no string may start.
        if (!valid_symbols[DIRECTIVE_ENDIF] || lexer->lookahead != '#') {
            return false;
        }

        advance(lexer);
        *symbol_result = find_possible_compiler_directive(lexer);
        return *symbol_result != HASH_SYMBOL;
    } else if (hash_count == 0) {
        // If this is a raw_str_part, it's the first one - look for hashes
        // Every symbol is valid during error recovery, which calls this again from each character that it skips.
        // Counting all of a long run of `#` each time would take time quadratic in its length, so give up on a
        // delimiter that is too long. Elsewhere, count them all, so that longer delimiters still parse.
        bool is_recovering = valid_symbols[RAW_STR_CONTINUING_INDICATOR] && valid_symbols[IMPLICIT_SEMI];
        while (lexer->lookahead == '#') {
            hash_count += 1;
            advance(lexer);
            if (is_recovering && hash_count > MAX_RAW_STR_HASH_COUNT) {
                return false;
            }
        }

        if (hash_count == 0) {
            return false;
        }

        if (lexer->lookahead == '"') {
            advance(lexer);
            // A multiline string opens with `"""` at the end of a line.
            is_multiline = false;
            if (lexer->lookahead == '"') {
                advance(lexer);
                opening_quote = '"';
                if (lexer->lookahead == '"') {
                    advance(lexer);
                    while (lexer->lookahead == ' ' || lexer->lookahead == '\t') {
                        opening_quote = '\0';
                        advance(lexer);
                    }
                    is_multiline = lexer->lookahead == '\n' || lexer->lookahead == '\r';
                }
            }
        } else if (hash_count == 1) {
            lexer->mark_end(lexer);
            *symbol_result = find_possible_compiler_directive(lexer);
            return true;
        } else if (lexer->lookahead == '/' && valid_symbols[MULTI_HASH_REGEX_LITERAL]) {
            *symbol_result = MULTI_HASH_REGEX_LITERAL;
            return eat_multi_hash_regex(lexer, hash_count, is_recovering);
        } else {
            return false;
        }

    } else if (valid_symbols[RAW_STR_CONTINUING_INDICATOR]) {
        // This is the end of an interpolation - now it's another raw_str_part. This is a synthetic
        // marker to tell us that the grammar just consumed a `(` symbol to close a raw
        // interpolation (since we don't want to fire on every `(` in existence). We don't have
        // anything to do except continue.
    } else {
        return false;
    }

    // Every symbol is valid during error recovery, which calls this again from each character that it skips. A string
    // that is still open after an interpolation is searched for each time, and searching all of the rest of the file
    // would take time quadratic in its length, so limit how far to look then. A string that starts here is searched
    // for in full, so that a long one next to an error is still read.
    bool limit_search = state->ongoing_raw_str_hash_count > 0 && valid_symbols[IMPLICIT_SEMI];
    uint32_t distance = 0;

    // We're in a state where anything other than `hash_count` hash symbols in a row should be eaten
    // and is part of a string.
    // The last character _before_ the hashes will tell us what happens next.
    // Matters are also complicated by the fact that we don't want to consume every character we
    // visit; if we see a `\#(`, for instance, with the appropriate number of hash symbols, we want
    // to end our parsing _before_ that sequence. This allows highlighting tools to treat that as a
    // separate token.
    while (lexer->lookahead != '\0') {
        int32_t last_char = opening_quote;
        opening_quote = '\0';
        lexer->mark_end(lexer); // We always want to parse thru the start of the string so far
        // Advance through anything that isn't a hash symbol, because we want to count those.
        while (lexer->lookahead != '#' && lexer->lookahead != '\0') {
            if (limit_search && ++distance > MAX_RAW_STR_RECOVERY_DISTANCE) {
                return false;
            }
            // Only a multiline string can contain a line break; any other is unterminated at one.
            if (!is_multiline && (lexer->lookahead == '\n' || lexer->lookahead == '\r')) {
                return false;
            }

            last_char = lexer->lookahead;
            advance(lexer);
            if (last_char != '\\' || lexer->lookahead == '\\') {
                // Mark a new end, but only if we didn't just advance past a `\` symbol, since we
                // don't want to consume that. Exception: if this is a `\` that happens _right
                // after_ another `\`, we for some reason _do_ want to consume that, because
                // apparently that is parsed as a literal `\` followed by something escaped.
                lexer->mark_end(lexer);
            }
        }

        // We hit at least one hash - count them and see if they match.
        uint32_t current_hash_count = 0;
        while (lexer->lookahead == '#' && current_hash_count < hash_count) {
            if (limit_search && ++distance > MAX_RAW_STR_RECOVERY_DISTANCE) {
                return false;
            }
            current_hash_count += 1;
            advance(lexer);
        }

        // If we saw exactly the right number of hashes, one of three things is true:
        // 1. We're trying to interpolate into this string.
        // 2. The string just ended.
        // 3. This was just some hash characters doing nothing important.
        if (current_hash_count == hash_count) {
            if (last_char == '\\' && lexer->lookahead == '(') {
                // Interpolation case! Don't consume those chars; they get saved for grammar.js.
                *symbol_result = RAW_STR_PART;
                state->ongoing_raw_str_hash_count = hash_count;
                state->ongoing_raw_str_is_multiline = is_multiline;
                return true;
            } else if (last_char == '"') {
                // The string is finished! Mark the end here, on the very last hash symbol.
                lexer->mark_end(lexer);
                *symbol_result = RAW_STR_END_PART;
                state->ongoing_raw_str_hash_count = 0;
                state->ongoing_raw_str_is_multiline = false;
                return true;
            }
            // Nothing special happened - let the string continue.
        }
    }

    return false;
}

bool tree_sitter_swift_external_scanner_scan(
    void *payload,
    TSLexer *lexer,
    const bool *valid_symbols
) {
    // Figure out our scanner state
    struct ScannerState *state = (struct ScannerState *)payload;

    // Nothing here is scanned externally: whitespace and `/*` are part of the string.
    if (is_in_string_literal(valid_symbols)) {
        return false;
    }

    // Consume any whitespace at the start.
    bool token_is_immediate = !should_treat_as_wspace(lexer->lookahead);
    enum TokenType ws_result;
    bool saw_line_break = false;
    enum ParseDirective ws_directive = eat_whitespace(lexer, valid_symbols, &ws_result, &saw_line_break);
    if (ws_directive == STOP_PARSING_TOKEN_FOUND) {
        lexer->result_symbol = ws_result;
        return true;
    }

    if (ws_directive == STOP_PARSING_NOTHING_FOUND || ws_directive == STOP_PARSING_END_OF_FILE) {
        return false;
    }

    bool has_ws_result = (ws_directive == CONTINUE_PARSING_TOKEN_FOUND);
    int32_t first_char = lexer->lookahead;

    // A `(` or `[` at the start of a line never opens a call's or subscript's arguments: it begins a new expression.
    // Where a statement may end here, `eat_whitespace` has already emitted `_implicit_semi`. Where one may not, but an
    // expression has just ended (an `as` cast could follow it), the newline would otherwise be skipped and the bracket
    // taken as a call or subscript suffix: inside an `if` condition, a block read as a trailing closure then
    // subscripts the next line (`if f() { return }` NEWLINE `[1].forEach { ... }`). Ending the expression anyway
    // fails that reading, and the parser keeps the one in which the line break ended a statement. During error
    // recovery every symbol is valid, the semi included, so this does not apply.
    if (
        saw_line_break &&
        valid_symbols[AS_KEYWORD] &&
        !valid_symbols[IMPLICIT_SEMI] &&
        (lexer->lookahead == '(' || lexer->lookahead == '[')
    ) {
        lexer->result_symbol = IMPLICIT_SEMI;
        return true;
    }

    // The same after a dotted name read as a type (only a `.` may follow, not an operand such as a raw string): there
    // the bracket would open a constructor's arguments (`let p = o.q` NEWLINE `(a ?? b).run()` read as
    // `o.q(a ?? b)`, `(a) == b` as `o.q(a) == b`). An attribute's name never gets here: its dots are not `_dot` (see
    // `_attribute_name`), so `.` is not valid after it, and there a function type, closure parameters or a capture
    // list may follow on the next line (`@escaping @Sendable` NEWLINE `(Int) -> Void`, `{ @MainActor` NEWLINE
    // `[weak self] (x: Int) in`).
    if (
        saw_line_break &&
        valid_symbols[DOT_OPERATOR] &&
        !valid_symbols[RAW_STR_PART] &&
        !valid_symbols[IMPLICIT_SEMI] &&
        (lexer->lookahead == '(' || lexer->lookahead == '[')
    ) {
        lexer->result_symbol = IMPLICIT_SEMI;
        return true;
    }

    // Where no statement may end, as inside parentheses, there is no implicit semicolon to weigh the marker against.
    if (
        may_be_postfix_if(lexer, valid_symbols) &&
        !valid_symbols[IMPLICIT_SEMI] &&
        !valid_symbols[RAW_STR_PART]
    ) {
        lexer->mark_end(lexer);
        // The branch of an enclosing `#if` may end here instead.
        if (!is_at_postfix_if(lexer)) {
            return false;
        }
        lexer->result_symbol = POSTFIX_IF_MARKER;
        return true;
    }

    // Now consume comments (before custom operators so that those aren't treated as comments)
    enum TokenType comment_result;
    enum ParseDirective comment = ws_directive == CONTINUE_PARSING_SLASH_CONSUMED ? ws_directive : eat_comment(lexer, valid_symbols, /* mark_end */ true, &comment_result);
    if (comment == STOP_PARSING_TOKEN_FOUND) {
        lexer->mark_end(lexer);
        lexer->result_symbol = comment_result;
        return true;
    }

    if (comment == STOP_PARSING_END_OF_FILE) {
        return false;
    }

    // No other token that is read here starts with a `u`.
    if (
        !has_ws_result &&
        comment != CONTINUE_PARSING_SLASH_CONSUMED &&
        lexer->lookahead == 'u' &&
        valid_symbols[UNSAFE_OPERATOR] &&
        !valid_symbols[IMPLICIT_MEMBER_MARKER]
    ) {
        enum TokenType unsafe_result;
        if (!eat_unsafe_operator(lexer, valid_symbols, &unsafe_result)) {
            return false;
        }
        lexer->result_symbol = unsafe_result;
        return true;
    }

    // Now consume any operators that might cause our whitespace to be suppressed.
    // Overwritten only if a token is read, so this stands for "no keyword".
    enum TokenType operator_result = IMPLICIT_SEMI;
    if (has_ws_result) {
        switch (eat_line_start(lexer, valid_symbols, '\0', &operator_result)) {
        case LINE_STARTS_STATEMENT:
            if (ws_result == IMPLICIT_SEMI && operator_result != DEFAULT_KEYWORD &&
                    is_at_labeled_trailing_closure(lexer, first_char)) {
                return false;
            }

            // Don't `mark_end`, since we may have advanced through some operators.
            lexer->result_symbol = ws_result;
            return true;
        case LINE_CONTINUES_WITH_TOKEN:
            lexer->result_symbol = operator_result;
            return true;
        case LINE_CONTINUES:
            return false;
        }
    }

    bool saw_operator = eat_operators(
                            lexer,
                            valid_symbols,
                            /* mark_end */ true,
                            token_is_immediate,
                            comment == CONTINUE_PARSING_SLASH_CONSUMED ? '/' : '\0',
                            &operator_result
                        );

    if (saw_operator) {
        lexer->result_symbol = operator_result;
        return true;
    }

    // NOTE: this will consume any `#` characters it sees, even if it does not find a result. Keep
    // it at the end so that it doesn't interfere with special literals or selectors!
    enum TokenType raw_str_result;
    bool saw_raw_str_part = eat_raw_str_part(state, lexer, valid_symbols, &raw_str_result);
    if (saw_raw_str_part) {
        lexer->result_symbol = raw_str_result;
        return true;
    }

    return false;
}
