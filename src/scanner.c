#include "tree_sitter/parser.h"
#include <stdlib.h>
#include <string.h>
#include <wctype.h>

#define TOKEN_COUNT 64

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
    EACH_OPERATOR,
    CONSUME_OPERATOR,
    COPY_OPERATOR,
    AWAIT_NAME,
    UNSAFE_BEFORE_BRACE,
    UNSAFE_NAME_MARKER,
    TRAILING_CLOSURE_MARKER,
    BEFORE_BLOCK_MARKER,
    CLOSING_BRACE_MARKER,
    IMPLICIT_SEMI_BEFORE_BRACE,
    POSTFIX_THREE_DOT,
    POSTFIX_OPERATOR,
    NEVER,
    NOT_CALLABLE_MARKER,
    GENERIC_ARGUMENTS_END,
    LINE_END_BRACE_MARKER,
    QUEST_AFTER_COMMENT,
    OBSERVERS_MARKER,
    GENERIC_ARGUMENTS_START,
    OPERATOR_MARKER,
    NOT_GENERIC_MARKER,
    LESS_THAN,
    MACRO_NAME_MARKER,
    INFIX_OPERATOR_MARKER,
    RESERVED_NAME,
    MULTI_HASH_REGEX_LITERAL
};

/// Tokens with a fixed spelling, apart from `as?` and `as!`.
static const struct {
    const char *text;
    enum TokenType token;
} FIXED_TOKENS[] = {
    {"->", ARROW_OPERATOR},
    {".", DOT_OPERATOR},
    {"&&", CONJUNCTION_OPERATOR},
    {"||", DISJUNCTION_OPERATOR},
    {"??", NIL_COALESCING_OPERATOR},
    {"??", DOUBLE_OPTIONAL},
    {"=", EQUAL_SIGN},
    {"==", EQ_EQ},
    {"+", PLUS_THEN_WS},
    {"-", MINUS_THEN_WS},
    {"!", BANG},
    {"...", POSTFIX_THREE_DOT},
    {"throws", THROWS_KEYWORD},
    {"rethrows", RETHROWS_KEYWORD},
    {"default", DEFAULT_KEYWORD},
    {"where", WHERE_KEYWORD},
    {"else", ELSE_KEYWORD},
    {"catch", CATCH_KEYWORD},
    {"as", AS_KEYWORD},
    {"async", ASYNC_KEYWORD},
};

/// Stands for no token, as the scanner never produces this one.
#define NO_TOKEN NEVER

/// Operators that are part of the language, which the grammar reads itself, and the ends of a comment.
#define RESERVED_OPERATORS "/ = - + ! * % < > & | ^ ? ~ . .. -> /* */ += -= *= /= %= >> << ++ -- === ... ..<"

/// Reserved words that begin a statement, or a part of one.
#define STATEMENT_KEYWORDS "break continue defer do else for guard if repeat return switch throw while"

/// Words that, at the start of a line, continue a declaration whose modifier ended the previous line. These are
/// reserved, so they never begin an expression.
#define DECLARATION_KEYWORDS \
    "associatedtype case class deinit enum extension fileprivate func import init inout internal let operator " \
    "precedencegroup private protocol public static struct subscript typealias var"

/// Words with the same role that are also legal identifiers, so they only count when another word follows them.
#define CONTEXTUAL_DECLARATION_WORDS \
    "actor async borrowing consuming convenience distributed dynamic final indirect infix lazy macro mutating " \
    "nonisolated nonmutating open optional override package postfix prefix required unowned weak"

/// How many raw strings may be open at once, each in an interpolation of the one before it.
#define MAX_RAW_STR_DEPTH 32

struct RawString {
    uint32_t hash_count;
    // Whether the string is delimited by `"""`, and so may contain line breaks.
    bool is_multiline;
};

struct ScannerState {
    // The raw strings that an interpolation has interrupted, the innermost last.
    struct RawString raw_strs[MAX_RAW_STR_DEPTH];
    uint32_t raw_str_depth;
    // One more than the column where a block comment ends, if that was the last token. Zero otherwise.
    uint32_t comment_end;
    // One more than the column of the token after that comment, and the first character of that token. An internal
    // token does not update this state, so these tell the place after the comment from the same column on a later line.
    uint32_t after_comment;
    int32_t after_comment_char;
    // Whether a line break precedes that comment or runs through it, so that what follows the comment starts a line.
    bool comment_has_line_break;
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
    state->raw_str_depth = 0;
    state->comment_end = 0;
    state->after_comment = 0;
    state->after_comment_char = '\0';
    state->comment_has_line_break = false;
}

static void write_u32(char *buffer, uint32_t value) {
    for (int i = 0; i < 4; i++) {
        buffer[i] = (char) ((value >> (24 - 8 * i)) & 0xff);
    }
}

static uint32_t read_u32(const char *buffer) {
    uint32_t value = 0;
    for (int i = 0; i < 4; i++) {
        value = (value << 8) | (uint8_t) buffer[i];
    }
    return value;
}

// The size of the state with no open raw strings, and of each of those.
#define SERIALIZED_STATE_SIZE 13
#define SERIALIZED_RAW_STR_SIZE 5

unsigned tree_sitter_swift_external_scanner_serialize(void *payload, char *buffer) {
    struct ScannerState *state = (struct ScannerState *)payload;
    write_u32(buffer, state->comment_end);
    write_u32(buffer + 4, state->after_comment);
    write_u32(buffer + 8, (uint32_t) state->after_comment_char);
    buffer[12] = state->comment_has_line_break;
    unsigned length = SERIALIZED_STATE_SIZE;
    for (uint32_t i = 0; i < state->raw_str_depth; i++) {
        write_u32(buffer + length, state->raw_strs[i].hash_count);
        buffer[length + 4] = state->raw_strs[i].is_multiline;
        length += SERIALIZED_RAW_STR_SIZE;
    }
    return length;
}

void tree_sitter_swift_external_scanner_deserialize(
    void *payload,
    const char *buffer,
    unsigned length
) {
    tree_sitter_swift_external_scanner_reset(payload);
    if (length < SERIALIZED_STATE_SIZE) {
        return;
    }

    struct ScannerState *state = (struct ScannerState *)payload;
    state->comment_end = read_u32(buffer);
    state->after_comment = read_u32(buffer + 4);
    state->after_comment_char = (int32_t) read_u32(buffer + 8);
    state->comment_has_line_break = buffer[12];
    for (unsigned i = SERIALIZED_STATE_SIZE; i + SERIALIZED_RAW_STR_SIZE <= length; i += SERIALIZED_RAW_STR_SIZE) {
        struct RawString *raw_str = &state->raw_strs[state->raw_str_depth++];
        raw_str->hash_count = read_u32(buffer + i);
        raw_str->is_multiline = buffer[i + 4];
    }
}

/// What the scanner is asked for, and what it has passed on the way to the next token.
struct Scan {
    TSLexer *lexer;
    const bool *valid;
    struct ScannerState *state;
    /// Whether whitespace or a comment comes directly before the token.
    bool spaced;
    /// Whether the token is the first of its line.
    bool line_break;
    /// Whether a block comment comes directly before the token.
    bool after_comment;
};

static void advance(TSLexer *lexer) {
    lexer->advance(lexer, false);
}

static bool emit(struct Scan *scan, enum TokenType token) {
    scan->lexer->result_symbol = token;
    return true;
}

/// The same for a token that ends here.
static bool emit_to_here(struct Scan *scan, enum TokenType token) {
    scan->lexer->mark_end(scan->lexer);
    return emit(scan, token);
}

static void skip_spaces(TSLexer *lexer) {
    while (iswspace(lexer->lookahead)) {
        advance(lexer);
    }
}

/// Skips spaces and tabs.
static void skip_blanks(TSLexer *lexer) {
    while (lexer->lookahead == ' ' || lexer->lookahead == '\t') {
        advance(lexer);
    }
}

static bool is_line_break(int32_t c) {
    return c == '\n' || c == '\r';
}

/// Whether a character may be part of a name. Every non-ASCII character that is not whitespace counts.
static bool continues_word(int32_t c) {
    return iswalnum(c) || c == '_' || (c > 127 && !iswspace(c));
}

static bool is_label_start(int32_t c) {
    return c == '`' || (continues_word(c) && !iswdigit(c));
}

static bool is_operand_start(int32_t c) {
    return continues_word(c) || (c != '\0' && strchr("`$([{\"#\\", c < 128 ? c : 'a') != NULL);
}

/// Whether a character ends an operand before it, as a closing bracket or a separator does. So does the end of the
/// file.
static bool closes_operand(int32_t c) {
    return c == ')' || c == ']' || c == '}' || c == ',' || c == ';' || c == ':' || c == '\0';
}

/// How a character changes the number of open brackets.
static int32_t bracket_change(int32_t c) {
    return (c == '(' || c == '[' || c == '{') - (c == ')' || c == ']' || c == '}');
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

static bool is_operator_start(int32_t c) {
    return is_legal_custom_operator(0, c, c);
}

/// Skips the rest of a comment whose first `/` has been read. A line comment ends before its line break. Returns false
/// if a block comment is not closed.
static bool skip_comment(TSLexer *lexer, bool *saw_line_break) {
    if (lexer->lookahead == '/') {
        while (lexer->lookahead != '\n' && lexer->lookahead != '\0') {
            advance(lexer);
        }
        return true;
    }

    int32_t previous = '\0';
    for (unsigned nesting_depth = 1; nesting_depth > 0;) {
        advance(lexer);
        int32_t c = lexer->lookahead;
        if (c == '\0') {
            return false;
        }
        *saw_line_break = *saw_line_break || is_line_break(c);
        if (previous == '*' && c == '/') {
            nesting_depth--;
            previous = '\0';
        } else if (previous == '/' && c == '*') {
            nesting_depth++;
            previous = '\0';
        } else {
            previous = c;
        }
    }
    advance(lexer);
    return true;
}

/// The whitespace and comments between two tokens.
struct Gap {
    bool is_empty;
    /// Whether it begins with a comment that is not closed.
    bool is_unclosed;
    bool has_line_break;
    /// The first character after it, or `\0` at the end of the file. A `/`, which opens no comment or one that is not
    /// closed, has been read already.
    int32_t next;
};

/// Reads up to the next token. `in_comment` tells that the `/` of a comment has been read.
static struct Gap read_gap(TSLexer *lexer, bool in_comment) {
    struct Gap gap = {.is_empty = !in_comment};
    bool is_first = true;
    for (;;) {
        if (in_comment && !skip_comment(lexer, &gap.has_line_break)) {
            gap.is_unclosed = is_first;
            gap.has_line_break = true;
            gap.next = '/';
            return gap;
        }
        is_first = false;
        while (iswspace(lexer->lookahead)) {
            gap.is_empty = false;
            gap.has_line_break = gap.has_line_break || is_line_break(lexer->lookahead);
            advance(lexer);
        }
        gap.next = lexer->lookahead;
        if (gap.next != '/') {
            return gap;
        }
        advance(lexer);
        in_comment = lexer->lookahead == '/' || lexer->lookahead == '*';
        if (!in_comment) {
            return gap;
        }
        gap.is_empty = false;
    }
}

/// Whether nothing but whitespace and comments comes before the end of the line.
static bool ends_line(struct Gap gap) {
    return gap.has_line_break || gap.next == '\0';
}

#define WORD_SIZE 16

/// Reads ASCII letters and digits, as many as fit.
static void read_word(TSLexer *lexer, char *word) {
    uint32_t length = 0;
    while (length < WORD_SIZE - 1 && lexer->lookahead <= 127 && iswalnum(lexer->lookahead)) {
        word[length++] = (char) lexer->lookahead;
        advance(lexer);
    }
    word[length] = '\0';
}

/// Whether a word is in a list of words with a space between each two.
static bool is_one_of(const char *word, const char *list) {
    size_t length = strlen(word);
    for (const char *start = list; length > 0 && *list != '\0'; list++) {
        bool is_start = list == start || list[-1] == ' ';
        if (is_start && strncmp(list, word, length) == 0 && (list[length] == ' ' || list[length] == '\0')) {
            return true;
        }
    }
    return false;
}

/// Reads the next word and tells whether it is one of a list.
static bool is_at_word(TSLexer *lexer, const char *list) {
    char word[WORD_SIZE];
    read_word(lexer, word);
    return !continues_word(lexer->lookahead) && is_one_of(word, list);
}

/// Whether a reserved word comes next that continues an expression or ends it, such as after `unsafe` naming a
/// closure's parameter in `{ unsafe in ... }`.
static bool is_at_continuing_word(TSLexer *lexer) {
    return is_at_word(lexer, "as is in else where case default");
}

/// Whether a word that has been read shows that a declaration, or else a statement, begins or continues with it.
static bool is_declaration_word(TSLexer *lexer, const char *word, bool or_statement) {
    if (iswalnum(lexer->lookahead) || lexer->lookahead == '_') {
        return false;
    }
    if (is_one_of(word, DECLARATION_KEYWORDS) || (or_statement && is_one_of(word, STATEMENT_KEYWORDS))) {
        return true;
    }
    if (!is_one_of(word, CONTEXTUAL_DECLARATION_WORDS)) {
        return false;
    }
    skip_spaces(lexer);
    return iswalpha(lexer->lookahead) || lexer->lookahead == '@';
}

static bool is_at_declaration_word(TSLexer *lexer) {
    char word[WORD_SIZE];
    read_word(lexer, word);
    return is_declaration_word(lexer, word, /* or_statement */ true);
}

/// Finds the fixed token with this text, if it can come here.
static enum TokenType find_fixed_token(const bool *valid, const char *text) {
    for (size_t i = 0; i < sizeof(FIXED_TOKENS) / sizeof(FIXED_TOKENS[0]); i++) {
        if (valid[FIXED_TOKENS[i].token] && strcmp(FIXED_TOKENS[i].text, text) == 0) {
            return FIXED_TOKENS[i].token;
        }
    }
    return NO_TOKEN;
}

/// Whether the type of a cast comes before this. After a name that may also be a value, as in `[a!]`, a closure could
/// follow.
static bool is_after_cast_type(const bool *valid) {
    return valid[DOUBLE_OPTIONAL] && valid[NOT_CALLABLE_MARKER];
}

/// Skips the rest of an operator whose first character is given.
static void skip_operator(TSLexer *lexer, int32_t first) {
    while (is_legal_custom_operator(2, first, lexer->lookahead)) {
        advance(lexer);
    }
}

/// An operator: all the characters up to the first one that cannot be part of it.
struct Operator {
    /// The first four characters, with a `\x7f` for each that is not ASCII.
    char text[5];
    int32_t first;
    int32_t last;
    int32_t length;
    /// The character after it. This is a space ahead of a comment, of which the `/` has been read.
    int32_t next;
    bool before_comment;
    /// The fixed token that it is or begins with.
    enum TokenType fixed;
    /// Whether it includes a `/` that may open a regex literal, and what comes after that.
    bool may_open_regex;
    struct RegexScan regex;
};

static bool is_operator(const struct Operator *op, const char *text) {
    return strcmp(op->text, text) == 0;
}

/// Whether this is one of the prefix operators that the grammar reads itself.
static bool is_prefix_operator(const struct Operator *op) {
    if (op->first == '.') {
        return op->length == 3 && (op->last == '.' || op->last == '<');
    }
    return is_one_of(op->text, "- + ! ~ &");
}

/// Whether a `/` after this belongs to a regex literal where an operand is expected: `!/a+/`.
static bool may_precede_regex(const struct Operator *op) {
    return op->length == 0 || is_prefix_operator(op) || is_one_of(op->text, "% > | ^ *") ||
           (op->length > 1 && op->first != '.' && op->first != '<');
}

/// Finds the fixed token that ends after what has been read of an operator. `+` and `-` are fixed tokens only ahead of
/// whitespace, and the others only where no operator character follows.
static enum TokenType find_fixed_operator(const bool *valid, const struct Operator *op) {
    if (op->next <= 127 && is_legal_custom_operator(op->length, op->first, op->next)) {
        return NO_TOKEN;
    }
    enum TokenType token = find_fixed_token(valid, op->text);
    return (token == PLUS_THEN_WS || token == MINUS_THEN_WS) && !iswspace(op->next) ? NO_TOKEN : token;
}

/// Reads operator characters that count as part of an operator without being kept.
static void finish_operator(TSLexer *lexer, struct Operator *op) {
    while (!op->before_comment && is_legal_custom_operator(2, op->first, lexer->lookahead)) {
        bool is_slash = lexer->lookahead == '/';
        advance(lexer);
        op->before_comment = is_slash && (lexer->lookahead == '/' || lexer->lookahead == '*');
    }
    op->next = op->before_comment ? ' ' : lexer->lookahead;
}

/// Reads an operator, whose first character is `prior_char` if that has been read already, and marks its end, or that
/// of the fixed token that it begins with. At the start of a line, where the mark otherwise stays before the operator,
/// only a fixed token with a comment after it is marked.
static struct Operator read_operator(struct Scan *scan, int32_t prior_char, bool starts_line) {
    TSLexer *lexer = scan->lexer;
    const bool *valid = scan->valid;
    // Where an operand is expected (a `.foo` may start here, and no infix operator may), a `/` with a closing `/` opens
    // a regex literal, even when an operator character follows it (`/^a/`).
    bool may_be_operand = valid[DOT_OPERATOR] && !valid[CONJUNCTION_OPERATOR];
    bool is_declared_name = !valid[RAW_STR_PART] && !valid[CONJUNCTION_OPERATOR];
    struct Operator op = {.first = prior_char ? prior_char : lexer->lookahead, .fixed = NO_TOKEN};
    for (;;) {
        int32_t c = prior_char ? prior_char : lexer->lookahead;
        if (!prior_char) {
            advance(lexer);
        }
        prior_char = '\0';
        if (!op.may_open_regex && c == '/' && may_be_operand && may_precede_regex(&op)) {
            op.may_open_regex = true;
        } else if (op.length > 0) {
            // After a `/` that opens none, as in `→/+/a`, the next one always closes a literal.
            scan_regex_char(&op.regex, c);
        }
        if (op.length < 4) {
            op.text[op.length] = c <= 127 ? (char) c : '\x7f';
        }
        op.last = c;
        op.length++;

        op.next = lexer->lookahead;
        bool goes_on = is_legal_custom_operator(op.length, op.first, op.next);
        bool may_open_comment = goes_on && op.next == '/';
        if (may_open_comment) {
            op.next = ' ';
        }
        if (!goes_on && (op.next == '/' || op.next == '*')) {
            // The rest of a line comment, see `scan_token`. It is only an operator where a declared one may come.
            op.before_comment = !valid[CUSTOM_OPERATOR];
            finish_operator(lexer, &op);
            return op;
        }
        enum TokenType fixed = op.fixed == NO_TOKEN ? find_fixed_operator(valid, &op) : NO_TOKEN;
        // In `func ^<T>()` a final `<` opens the generic parameters.
        bool opens_generics = is_declared_name && op.last == '<' && !goes_on && !iswspace(op.next);
        if (
            starts_line
            ? may_open_comment && fixed != NO_TOKEN && !is_prefix_operator(&op)
            : op.fixed == NO_TOKEN && !opens_generics
        ) {
            lexer->mark_end(lexer);
        }
        if (may_open_comment) {
            advance(lexer);
            op.before_comment = lexer->lookahead == '/' || lexer->lookahead == '*';
            if (!op.before_comment) {
                prior_char = '/';
                continue;
            }
        }
        if (op.fixed == NO_TOKEN) {
            op.fixed = fixed;
        }
        if (!goes_on || op.before_comment || (op.fixed != NO_TOKEN && !valid[CUSTOM_OPERATOR])) {
            return op;
        }
    }
}

/// Whether a `/` in the operator opens a regex literal. Looks for its end along the line. Operator characters where
/// that stops still count as part of the operator.
static bool opens_regex(TSLexer *lexer, struct Operator *op) {
    if (!op->may_open_regex) {
        return false;
    }
    if (op->regex.outcome == REGEX_UNDECIDED) {
        while (op->regex.outcome == REGEX_UNDECIDED) {
            scan_regex_char(&op->regex, lexer->lookahead);
            advance(lexer);
        }
        finish_operator(lexer, op);
    }
    return op->regex.outcome == REGEX_CLOSED;
}

/// Whether a program can declare this as a postfix operator. The others are part of the language: `a!`, `a?`, `a...`,
/// `a++`, `a = b`, `a -> b` and the end of generic arguments, as in `A<B>?.none` and `A<B>&C`.
static bool may_be_postfix_operator(const struct Operator *op) {
    switch (op->first) {
    case '!':
    case '?':
        return false;
    case '>':
        return op->text[1] != '>' && !is_one_of(op->text, "> >&");
    case '.':
        return op->length > 3 || (op->length == 3 && op->last != '.' && op->last != '<');
    default:
        return !is_one_of(op->text, "= ++ -- ->");
    }
}

/// As in Swift, an operator directly after its operand is a postfix one if whitespace, a closing delimiter or a `.`
/// comes next. If an operand then follows on the line, as in `a+ b`, it is read as an infix one. An operator that only
/// a program can declare has no such use, and in `a+++ (b)` it is what is called.
static bool is_after_postfix_operator(TSLexer *lexer, struct Gap gap, bool is_declared) {
    int32_t next = gap.next;
    if (ends_line(gap)) {
        return true;
    }
    if (gap.is_empty) {
        return closes_operand(next) || next == '.' || next == '?';
    }

    if (is_declared && (next == '(' || next == '[')) {
        return true;
    }
    if (is_declared && next == '.') {
        advance(lexer);
        if (lexer->lookahead != '.') {
            return true;
        }
    }
    if (is_operator_start(next)) {
        // An infix operator has whitespace after it too.
        skip_operator(lexer, next);
        return iswspace(lexer->lookahead);
    }
    if (next == '{' || closes_operand(next)) {
        return true;
    }
    // This stops inside any longer word, where `is_at_postfix_operator` finds none.
    char word[6] = {0};
    for (int i = 0; i < 5 && lexer->lookahead <= 127 && continues_word(lexer->lookahead); i++) {
        word[i] = (char) lexer->lookahead;
        advance(lexer);
    }
    return !continues_word(lexer->lookahead) && is_one_of(word, "as is else where");
}

/// Whether a postfix operator begins here, as `...` does in `a?? >...`.
static bool is_at_postfix_operator(TSLexer *lexer) {
    int32_t first = lexer->lookahead;
    if (first == '?' || first == '!' || !is_operator_start(first)) {
        return false;
    }
    skip_operator(lexer, first);
    return is_after_postfix_operator(lexer, read_gap(lexer, false), /* is_declared */ false);
}

/// Whether `any` or `some` comes next, before the first `>` or the end of the line.
static bool is_before_opaque_type(TSLexer *lexer) {
    while (lexer->lookahead != '>' && lexer->lookahead != '\n' && lexer->lookahead != '\0') {
        if (!iswalnum(lexer->lookahead) && lexer->lookahead != '_') {
            advance(lexer);
            continue;
        }
        if (is_at_word(lexer, "any some")) {
            return !ends_line(read_gap(lexer, false));
        }
        while (iswalnum(lexer->lookahead) || lexer->lookahead == '_') {
            advance(lexer);
        }
    }
    return false;
}

/// Skips a name that may be that of a type. The words that Swift reserves are not.
static bool skip_type_name(TSLexer *lexer, bool *is_constraint) {
    if (iswdigit(lexer->lookahead) || !continues_word(lexer->lookahead)) {
        return false;
    }
    char word[WORD_SIZE];
    read_word(lexer, word);
    bool is_whole = !continues_word(lexer->lookahead);
    while (continues_word(lexer->lookahead)) {
        advance(lexer);
    }
    *is_constraint = is_whole && is_one_of(word, "any some");
    return !is_whole || !is_one_of(
               word, "as await catch do else false for func if in init is let nil repeat return self super switch throw "
               "true try var where while"
           );
}

static bool skip_type(TSLexer *lexer, uint32_t depth, bool *is_type_only);

/// Skips the types of a list up to and including its closing delimiter. Reports an `any P`, which no operand
/// is, and an `A<B>>`, whose `>>` may belong to an operator after it.
static bool skip_types(TSLexer *lexer, int32_t close, uint32_t depth, bool *is_type_only) {
    while (skip_type(lexer, depth, is_type_only)) {
        int32_t c = lexer->lookahead;
        if (c != close && c != ',') {
            return false;
        }
        advance(lexer);
        if (c == close) {
            return true;
        }
    }
    return false;
}

/// Skips a type and the whitespace after it. Returns false at anything unusual, such as an attribute or a comment.
static bool skip_type(TSLexer *lexer, uint32_t depth, bool *is_type_only) {
    if (depth > 8) {
        return false;
    }
    skip_spaces(lexer);
    if (lexer->lookahead == '[') {
        advance(lexer);
        if (!skip_type(lexer, depth + 1, is_type_only)) {
            return false;
        }
        if (lexer->lookahead == ':') {
            advance(lexer);
            if (!skip_type(lexer, depth + 1, is_type_only)) {
                return false;
            }
        }
        if (lexer->lookahead != ']') {
            return false;
        }
        advance(lexer);
    } else if (lexer->lookahead == '(') {
        advance(lexer);
        skip_spaces(lexer);
        if (lexer->lookahead == ')') {
            advance(lexer);
        } else if (!skip_types(lexer, ')', depth + 1, is_type_only)) {
            return false;
        }
    } else {
        bool is_constraint = false;
        if (!skip_type_name(lexer, &is_constraint)) {
            return false;
        }
        if (is_constraint && (iswspace(lexer->lookahead) || lexer->lookahead == '/')) {
            *is_type_only = true;
            return skip_type(lexer, depth + 1, is_type_only);
        }
        while (true) {
            if (lexer->lookahead == '<') {
                advance(lexer);
                if (!skip_types(lexer, '>', depth + 1, is_type_only)) {
                    return false;
                }
                *is_type_only = *is_type_only || lexer->lookahead == '>';
            }
            if (lexer->lookahead != '.') {
                break;
            }
            advance(lexer);
            if (!skip_type_name(lexer, &is_constraint)) {
                return false;
            }
        }
    }
    while (lexer->lookahead == '?') {
        advance(lexer);
    }
    skip_spaces(lexer);
    return true;
}

/// Whether the `<` of `a</* b */`, after whose comment this reads on, is a postfix operator. It is one if no
/// operand comes after the comment, or after the name of a macro if no generic arguments do.
static bool is_postfix_before_comment(TSLexer *lexer, struct Gap gap, const bool *valid) {
    if (valid[MACRO_NAME_MARKER]) {
        bool is_type_only = false;
        return !skip_types(lexer, '>', 0, &is_type_only);
    }
    if (gap.next == '{') {
        return valid[BEFORE_BLOCK_MARKER];
    }
    if (gap.next == '#') {
        advance(lexer);
        return lexer->lookahead == 'i' || lexer->lookahead == 'e';
    }
    if (gap.next != '.' && is_operator_start(gap.next)) {
        // An infix operator has whitespace after it. A `*/` is none.
        advance(lexer);
        bool closes_comment = gap.next == '*' && lexer->lookahead == '/';
        while (is_legal_custom_operator(1, gap.next, lexer->lookahead)) {
            advance(lexer);
        }
        return iswspace(lexer->lookahead) && !closes_comment;
    }
    if (!iswalpha(gap.next)) {
        return gap.next != '.' && !is_operand_start(gap.next);
    }
    char word[WORD_SIZE];
    read_word(lexer, word);
    if (continues_word(lexer->lookahead)) {
        return false;
    }
    if (is_one_of(word, "as is where")) {
        return iswspace(lexer->lookahead) || lexer->lookahead == '?' || lexer->lookahead == '!';
    }
    if (is_one_of(word, "import static")) {
        // On their own these are names.
        read_gap(lexer, false);
        return iswalpha(lexer->lookahead) && !is_at_word(lexer, "else");
    }
    if (strcmp(word, "else") == 0) {
        return valid[ELSE_KEYWORD];
    }
    // These two are also expressions.
    return !is_one_of(word, "if switch") && is_declaration_word(lexer, word, /* or_statement */ true);
}

/// Whether a name or literal comes next on this line, which nothing but an operator can come before.
static bool is_at_operand_on_line(TSLexer *lexer) {
    skip_blanks(lexer);
    if (!continues_word(lexer->lookahead)) {
        return lexer->lookahead == '"' || lexer->lookahead == '$';
    }
    return !is_at_word(lexer, "as is in else where");
}

/// Whether a `<` here may open generic arguments.
static bool may_open_generic_arguments(const bool *valid) {
    return (valid[GENERIC_ARGUMENTS_START] || valid[NOT_GENERIC_MARKER] || valid[MACRO_NAME_MARKER]) &&
           !valid[OPERATOR_MARKER];
}

/// Whether an operand comes directly before this, of which the token may be a postfix operator.
static bool may_be_postfix(const struct Scan *scan) {
    return !scan->spaced && scan->valid[POSTFIX_OPERATOR] && scan->valid[CUSTOM_OPERATOR];
}

/// Reads a `<` with a comment directly after it, of which the `/` has been read.
static bool scan_less_than_before_comment(struct Scan *scan) {
    TSLexer *lexer = scan->lexer;
    const bool *valid = scan->valid;
    struct Gap gap = read_gap(lexer, true);
    if (gap.is_unclosed) {
        return false;
    }
    if (
        valid[LESS_THAN] && may_open_generic_arguments(valid) &&
        (is_after_cast_type(valid) || (valid[MACRO_NAME_MARKER] && scan->spaced))
    ) {
        // `#a </* b */c` and `a as T </* b */c`, where no generic arguments come after the comment
        if (closes_operand(gap.next)) {
            return may_be_postfix(scan) && emit(scan, POSTFIX_OPERATOR);
        }
        bool is_type_only = false;
        return (gap.next == '/' || !skip_types(lexer, '>', 0, &is_type_only) || is_at_operand_on_line(lexer)) &&
               emit(scan, LESS_THAN);
    }
    return may_be_postfix(scan) && is_postfix_before_comment(lexer, gap, valid) && emit(scan, POSTFIX_OPERATOR);
}

/// Whether the operator, with an operand directly before it, is a postfix one that the program has declared.
static bool is_declared_postfix(struct Scan *scan, const struct Operator *op) {
    if (
        !may_be_postfix_operator(op) ||
        // After a type, `&` joins it to another one.
        (is_operator(op, "&") && is_after_cast_type(scan->valid)) ||
        // A `<` directly before a name may open generic arguments.
        (op->next != '.' && (op->next == '<' || (op->first == '<' && (op->length == 1 || !iswspace(op->next)))))
    ) {
        return false;
    }
    bool is_doubled = op->length == 2 && op->last == op->first && !is_one_of(op->text, "^^ %% ** ~~");
    bool is_declared = (op->length > 1 || op->first == '~') && op->last != '=' && op->first != '&' && !is_doubled;
    if (!op->before_comment) {
        scan->lexer->mark_end(scan->lexer);
    }
    return is_after_postfix_operator(scan->lexer, read_gap(scan->lexer, op->before_comment), is_declared);
}

/// Decides whether a fixed token that has been read is one here.
static bool scan_fixed_operator(struct Scan *scan, const struct Operator *op) {
    TSLexer *lexer = scan->lexer;
    const bool *valid = scan->valid;
    switch (op->fixed) {
    case BANG: {
        // In `try!` the parser reads the `!` itself.
        if (valid[FAKE_TRY_BANG]) {
            return false;
        }
        // With whitespace on both sides, `!` is an infix operator that the program has declared.
        bool is_infix = scan->spaced && iswspace(op->next) && valid[INFIX_OPERATOR_MARKER];
        return emit(scan, is_infix ? CUSTOM_OPERATOR : BANG);
    }
    case NIL_COALESCING_OPERATOR: {
        if (scan->spaced) {
            break;
        }
        if (valid[DOUBLE_OPTIONAL]) {
            // In `(a??.b, c)`, where the parentheses could also hold types, these are two postfix ones.
            return op->next != '.' && emit(scan, DOUBLE_OPTIONAL);
        }
        // In `a?? + b` these are two postfix ones.
        if (op->next == '(' || op->next == '[' || op->next == '{') {
            return false;
        }
        struct Gap gap = read_gap(lexer, op->before_comment);
        if (
            is_after_postfix_operator(lexer, gap, /* is_declared */ true) ||
            (!op->before_comment && is_at_postfix_operator(lexer))
        ) {
            return false;
        }
        break;
    }
    case DOUBLE_OPTIONAL:
        return !scan->spaced && op->next != '.' && emit(scan, DOUBLE_OPTIONAL);
    case POSTFIX_THREE_DOT:
        // A postfix operator has whitespace or a closing delimiter after it: `a...` ends there, while in `a...b` and
        // `a ... b` the range goes on.
        return (closes_operand(op->next) || (!scan->spaced && iswspace(op->next))) && emit(scan, POSTFIX_THREE_DOT);
    default:
        break;
    }
    return emit(scan, op->fixed);
}

/// Whether an operator that the grammar has another use for is an infix one here, between two operands.
static bool is_infix_use(struct Scan *scan, const struct Operator *op) {
    if (is_one_of(op->text, "++ --")) {
        // Whitespace is on both sides or on neither.
        if (!op->before_comment && (closes_operand(op->next) || op->next == '.' || op->next == '?')) {
            return false;
        }
        if (!op->before_comment && iswspace(op->next) && ends_line(read_gap(scan->lexer, false))) {
            return false;
        }
        return scan->spaced == (iswspace(op->next) != 0);
    }
    if (is_operator(op, "~")) {
        return scan->spaced ? iswspace(op->next) : is_operand_start(op->next);
    }
    // `a^{ }`, where `^{` does not open a closure.
    return is_operator(op, "^") && !scan->spaced && op->next == '{';
}

/// Whether a reserved operator is a prefix one that the program has declared: directly before an operand, and where no
/// infix operator fits. A `/` there opens a regex literal, a `<#` a placeholder.
static bool is_declared_prefix(struct Scan *scan, const struct Operator *op) {
    return !op->before_comment && (is_operand_start(op->next) || op->next == '.') &&
           (is_one_of(op->text, "% > | ^ * %% >> || ^^ ** <<") ||
            (is_operator(op, "<") && op->next != '#' && scan->spaced));
}

/// Reads an operator, whose first character is `prior_char` if that has been read already.
static bool scan_operator(struct Scan *scan, int32_t prior_char) {
    const bool *valid = scan->valid;
    struct Operator op = read_operator(scan, prior_char, /* starts_line */ false);
    if (is_operator(&op, "<") && op.before_comment) {
        return scan_less_than_before_comment(scan);
    }
    if (may_be_postfix(scan) && is_declared_postfix(scan, &op)) {
        return emit(scan, POSTFIX_OPERATOR);
    }
    if (op.fixed != NO_TOKEN) {
        return scan_fixed_operator(scan, &op);
    }
    if (!valid[CUSTOM_OPERATOR]) {
        return false;
    }
    if (valid[CONJUNCTION_OPERATOR] && is_infix_use(scan, &op)) {
        return emit(scan, CUSTOM_OPERATOR);
    }
    if (valid[RAW_STR_PART] && !valid[CONJUNCTION_OPERATOR] && is_declared_prefix(scan, &op)) {
        return emit(scan, CUSTOM_OPERATOR);
    }
    // Directly after an expression, a `?` is always the postfix one, also in `a???`, `a?!`, `a?==b` and `a??~b`.
    if (is_one_of(op.text, RESERVED_OPERATORS) || (!scan->spaced && op.first == '?' && valid[AS_KEYWORD])) {
        return false;
    }
    return !opens_regex(scan->lexer, &op) && emit(scan, CUSTOM_OPERATOR);
}

/// Decides whether the line that begins with this operator continues the previous one. Swift reads an operator with
/// whitespace on both sides as a binary operator, and one with whitespace on its left only as a prefix operator; the
/// line break is whitespace on the left, so what follows the operator settles it. A comment counts as whitespace.
static bool scan_operator_at_line_start(struct Scan *scan, int32_t prior_char) {
    TSLexer *lexer = scan->lexer;
    const bool *valid = scan->valid;
    struct Operator op = read_operator(scan, prior_char, /* starts_line */ true);
    bool may_be_infix_use = valid[CONJUNCTION_OPERATOR] && valid[CUSTOM_OPERATOR] && iswspace(op.next);

    // These never begin a statement, or have their own rule for the character that may follow them.
    bool is_prefix_before_comment = is_prefix_operator(&op) && op.before_comment;
    bool is_bang = is_operator(&op, "!");
    bool is_of_try = op.fixed == BANG && valid[FAKE_TRY_BANG];
    if (op.fixed != NO_TOKEN && op.fixed != BANG && op.fixed != POSTFIX_THREE_DOT && !is_prefix_before_comment) {
        return op.before_comment ? emit(scan, op.fixed) : emit_to_here(scan, op.fixed);
    }
    if (
        (op.fixed == BANG && !may_be_infix_use && !op.before_comment && !is_of_try) ||
        (op.fixed == POSTFIX_THREE_DOT && closes_operand(op.next))
    ) {
        return emit(scan, IMPLICIT_SEMI);
    }

    bool is_custom = false;
    if (is_one_of(op.text, RESERVED_OPERATORS)) {
        is_custom = may_be_infix_use && (is_operator(&op, "~") || (is_bang && !op.before_comment));
    } else if (valid[CUSTOM_OPERATOR] && op.fixed != POSTFIX_THREE_DOT && !is_of_try) {
        is_custom = !is_prefix_before_comment && !opens_regex(lexer, &op);
    }
    bool is_spaced = iswspace(op.next) || op.next == '\0';
    if (op.before_comment && (is_custom || is_bang)) {
        struct Gap gap = read_gap(lexer, true);
        bool is_operand = !gap.is_unclosed && gap.next != '?' && (gap.next == ':' || !closes_operand(gap.next));
        // After a brace that may have ended a block, a statement begins.
        if (is_operand && valid[INFIX_OPERATOR_MARKER] && !valid[CLOSING_BRACE_MARKER]) {
            return emit(scan, INFIX_OPERATOR_MARKER);
        }
        bool ends = is_custom || gap.is_unclosed || valid[IMPLICIT_SEMI] || !valid[CUSTOM_OPERATOR];
        return emit(scan, ends ? IMPLICIT_SEMI : CUSTOM_OPERATOR);
    }
    if (is_custom) {
        return is_spaced ? emit_to_here(scan, CUSTOM_OPERATOR) : emit(scan, IMPLICIT_SEMI);
    }

    if (!is_spaced) {
        // Only an operator that has a prefix form can start a statement; so can a `<#placeholder#>`.
        bool has_prefix_form = op.first == '&' || op.first == '~' || op.first == '+' || op.first == '-' ||
                               op.first == '!' || op.first == '.' || op.first == '/' ||
                               (op.first == '<' && op.next == '#') ||
                               // Where no infix operator fits, as after the block of an `if`, this is one that the
                               // program has declared.
                               (!valid[CUSTOM_OPERATOR] && !is_operator(&op, "<"));
        return has_prefix_form && emit(scan, IMPLICIT_SEMI);
    }

    // `...` alone on its line, without a comment before it, is the unbounded range, so an operator starting with `.`
    // needs its operand beside it.
    return op.first == '.' && !(is_operator(&op, "..<") && valid[CUSTOM_OPERATOR]) && !scan->after_comment &&
           ends_line(read_gap(lexer, op.before_comment)) && emit(scan, IMPLICIT_SEMI);
}

/// Reads the rest of a keyword that has been read as a word. Returns false if it is none.
static bool scan_keyword(struct Scan *scan, const char *word, bool starts_line) {
    TSLexer *lexer = scan->lexer;
    enum TokenType token = iswalnum(lexer->lookahead) ? NO_TOKEN : find_fixed_token(scan->valid, word);
    if (token == NO_TOKEN) {
        return false;
    }
    int32_t suffix = lexer->lookahead;
    bool has_suffix = token == AS_KEYWORD && scan->valid[AS_QUEST] && (suffix == '?' || suffix == '!');
    lexer->mark_end(lexer);
    if (has_suffix) {
        advance(lexer);
    }
    int32_t next = lexer->lookahead;
    bool goes_on = next <= 127 && next != '.' && is_operator_start(next);
    if (has_suffix && (!goes_on || next == '/' || starts_line)) {
        lexer->mark_end(lexer);
    }
    if (next == '/') {
        advance(lexer);
        if (lexer->lookahead == '/' || lexer->lookahead == '*') {
            goes_on = false;
        } else if (starts_line) {
            // A `/` directly after a keyword here is read along with it.
            lexer->mark_end(lexer);
        }
    }
    if (has_suffix && !goes_on) {
        token = suffix == '?' ? AS_QUEST : AS_BANG;
    }
    return emit(scan, token);
}

/// Whether `unsafe`, which has been read, is an operator, following Swift's rule. The operand has to be on the same
/// line. A `(`, `[`, `.` or operator that touches the word continues an expression that starts with a variable of that
/// name; after whitespace or a comment, it starts the operand, unless it is an operator with whitespace on both sides,
/// which is a binary one.
static bool scan_unsafe(struct Scan *scan) {
    TSLexer *lexer = scan->lexer;
    struct Gap gap = read_gap(lexer, false);
    if (ends_line(gap)) {
        return false;
    }
    int32_t next = gap.next;
    if (next == '{') {
        return scan->valid[UNSAFE_BEFORE_BRACE] && emit(scan, UNSAFE_BEFORE_BRACE);
    }
    if (next == '"' || next == '`' || next == '#' || next == '@' || next == '\\') {
        return emit(scan, UNSAFE_OPERATOR);
    }
    // A `?` is that of a ternary.
    if (gap.is_empty || closes_operand(next) || next == '?') {
        return false;
    }

    if (is_operator_start(next)) {
        // None of these has a prefix form.
        if (next == '=' || next == '*' || next == '%' || next == '<' || next == '>' || next == '|' || next == '^') {
            return false;
        }
        skip_operator(lexer, next);
        int32_t after = lexer->lookahead;
        return !iswspace(after) && (!closes_operand(after) || after == ':' || after == ';') &&
               emit(scan, UNSAFE_OPERATOR);
    }

    // Where `unsafe` cannot begin a value, this is the header of a loop: `for unsafe case let x? in y { }`.
    bool is_loop_header = !scan->valid[UNSAFE_BEFORE_BRACE];
    bool is_name = is_loop_header ? is_at_word(lexer, "as is in else where") : is_at_continuing_word(lexer);
    return !is_name && emit(scan, UNSAFE_OPERATOR);
}

/// Reads a word where no statement may end before it.
static bool scan_word(struct Scan *scan) {
    TSLexer *lexer = scan->lexer;
    const bool *valid = scan->valid;
    char word[WORD_SIZE];
    read_word(lexer, word);
    lexer->mark_end(lexer);
    // Directly after a prefix operator, `await` and `unsafe` are names.
    bool is_name = valid[UNSAFE_NAME_MARKER] && !scan->spaced;
    if (is_name && valid[AWAIT_NAME] && word[0] == 'a') {
        return !continues_word(lexer->lookahead) && strcmp(word, "await") == 0 && emit(scan, AWAIT_NAME);
    }
    if (
        valid[RESERVED_NAME] && valid[NOT_GENERIC_MARKER] && !continues_word(lexer->lookahead) &&
        is_one_of(word, "nil true false super if switch try repeat")
    ) {
        return emit(scan, RESERVED_NAME);
    }
    if (continues_word(lexer->lookahead)) {
        // Where an operand may come too, `else∆` is a name.
        return !(word[0] == 'e' && valid[EACH_OPERATOR]) && scan_keyword(scan, word, /* starts_line */ false);
    }
    if (valid[UNSAFE_OPERATOR] && strcmp(word, "unsafe") == 0) {
        return !is_name && scan_unsafe(scan);
    }

    enum TokenType operator = strcmp(word, "each") == 0      ? EACH_OPERATOR
                              : strcmp(word, "copy") == 0    ? COPY_OPERATOR
                              : strcmp(word, "consume") == 0 ? CONSUME_OPERATOR
                                                             : NO_TOKEN;
    if (operator == NO_TOKEN || !valid[operator]) {
        return scan_keyword(scan, word, /* starts_line */ false);
    }
    // These are operators ahead of a name on the same line, or of what could not follow a variable of that name.
    struct Gap gap = read_gap(lexer, false);
    int32_t next = gap.next;
    return !gap.has_line_break &&
           (next == '`' || next == '$' || next == '#' || next == '"' ||
            (continues_word(next) && !is_operator_start(next) && !is_at_continuing_word(lexer))) &&
           emit(scan, operator);
}

/// Where `async` is valid, whether a type comes before it rather than the parameters of a function: a `where` clause
/// may follow those, and also the type of a property, which a `=` may follow as well.
static bool is_after_type(const bool *valid) {
    return !valid[WHERE_KEYWORD] || valid[EQUAL_SIGN];
}

/// Whether a word that starts with this character may belong to the declaration of a modifier before it.
static bool may_follow_modifier(const bool *valid, int32_t c) {
    return valid[MODIFIER_MARKER] && iswalpha(c) &&
           (!valid[UNSAFE_NAME_MARKER] || (c <= 127 && strchr("lvaiewt", c)));
}

/// Decides whether a statement ends before this word, after a line or a `;` whose last word may be a modifier.
static bool ends_after_modifier(struct Scan *scan) {
    TSLexer *lexer = scan->lexer;
    const bool *valid = scan->valid;
    char word[WORD_SIZE];
    read_word(lexer, word);
    if (!valid[UNSAFE_NAME_MARKER]) {
        // A name after `actor`, on any line, is the actor's. Before a word that is never a name, `actor` itself is one.
        if (valid[MACRO_NAME_MARKER]) {
            if (continues_word(lexer->lookahead)) {
                return false;
            }
            if (is_one_of(word, "as is")) {
                return scan_keyword(scan, word, /* starts_line */ true);
            }
            bool is_reserved = is_one_of(word, STATEMENT_KEYWORDS " " DECLARATION_KEYWORDS) ||
                               is_one_of(word, "default false nil self super true try");
            return is_reserved && emit(scan, IMPLICIT_SEMI);
        }
        return !is_declaration_word(lexer, word, /* or_statement */ false) && emit(scan, IMPLICIT_SEMI);
    }

    // After `async`
    if (continues_word(lexer->lookahead)) {
        return emit(scan, IMPLICIT_SEMI);
    }
    if (strcmp(word, "is") == 0) {
        // `is` is read as the keyword wherever a cast can come, so what follows it tells.
        read_gap(lexer, false);
        int32_t next = lexer->lookahead;
        bool is_name = (is_label_start(next) || next == '(' || next == '[') && !is_at_declaration_word(lexer);
        return emit(scan, is_name ? IMPLICIT_SEMI_BEFORE_BRACE : IMPLICIT_SEMI);
    }
    // `async` may be cast, or be the name of a value ahead of one named `as`.
    if (strcmp(word, "as") == 0) {
        return emit(scan, IMPLICIT_SEMI_BEFORE_BRACE);
    }
    bool continues = is_one_of(word, "let var");
    if (valid[ARROW_OPERATOR]) {
        // `async` may be an effect of a closure or the name of its parameter.
        if (strcmp(word, "throws") == 0) {
            read_gap(lexer, false);
            continues = lexer->lookahead != '}';
        } else if (strcmp(word, "async") == 0) {
            skip_spaces(lexer);
            continues = is_at_word(lexer, "in throws");
        } else if (strcmp(word, "in") == 0) {
            continues = true;
        }
    }
    return !continues && emit(scan, IMPLICIT_SEMI);
}

/// Whether the word here, which may have been read in part, is a label ahead of a `{`. Such a line continues the call
/// above it with a labeled trailing closure, as it does in Swift: no statement starts that way, apart from a `default:`
/// case whose body is a closure.
static bool is_at_labeled_closure(TSLexer *lexer) {
    while (continues_word(lexer->lookahead)) {
        advance(lexer);
    }
    if (lexer->lookahead == '`') {
        advance(lexer);
    }
    if (read_gap(lexer, false).next != ':') {
        return false;
    }
    advance(lexer);
    return read_gap(lexer, false).next == '{';
}

/// Decides whether the line that begins with this word continues the previous one.
static bool scan_word_at_line_start(struct Scan *scan) {
    TSLexer *lexer = scan->lexer;
    const bool *valid = scan->valid;
    char word[WORD_SIZE];
    read_word(lexer, word);
    // After a type, unlike after a function's parameters, only the rest of a function type follows its `async`.
    // Otherwise this is `async let` or a use of that name.
    if (valid[ASYNC_KEYWORD] && is_after_type(valid) && strcmp(word, "async") == 0 && !iswalnum(lexer->lookahead)) {
        if (read_gap(lexer, false).next == '-') {
            advance(lexer);
            return lexer->lookahead != '>' && emit(scan, IMPLICIT_SEMI);
        }
        // `in` counts after a part of `throws` too, as in `tin`.
        const char *rest = "throws";
        while (*rest != '\0' && lexer->lookahead == *rest) {
            rest++;
            advance(lexer);
        }
        if ((*rest == '\0' && !continues_word(lexer->lookahead)) || is_at_word(lexer, "in")) {
            return false;
        }
    } else if (scan_keyword(scan, word, /* starts_line */ true)) {
        return true;
    } else if (is_one_of(word, "is in") && !iswalnum(lexer->lookahead) && lexer->lookahead != '_') {
        return false;
    } else if (!continues_word(lexer->lookahead)) {
        // These are reserved, and only belong to what is before them.
        if (is_one_of(word, "where else")) {
            return false;
        }
        if (strcmp(word, "default") == 0) {
            return emit(scan, IMPLICIT_SEMI);
        }
    }
    return !is_at_labeled_closure(lexer) && emit(scan, IMPLICIT_SEMI);
}

/// Whether the `#if` here applies to the expression before it. As in Swift, it does if its first branch starts with a
/// member (`.padding()`), which may sit inside further `#if`s. The end of the token is not marked.
static bool is_at_postfix_if(TSLexer *lexer) {
    while (lexer->lookahead == '#') {
        advance(lexer);
        if (!is_at_word(lexer, "if")) {
            return false;
        }

        // The condition runs to the end of the line, or of the line that closes its parentheses.
        int32_t paren_depth = 0;
        while (lexer->lookahead != '\0' && (paren_depth > 0 || lexer->lookahead != '\n')) {
            int32_t c = lexer->lookahead;
            advance(lexer);
            if (c == '/') {
                bool saw_line_break = false;
                bool is_comment = lexer->lookahead == '/' || lexer->lookahead == '*';
                if (!is_comment || !skip_comment(lexer, &saw_line_break)) {
                    return false;
                }
            } else if (c == '(') {
                paren_depth++;
            } else if (c == ')' && paren_depth > 0) {
                paren_depth--;
            }
        }

        if (read_gap(lexer, false).next == '/') {
            return false;
        }
    }

    if (lexer->lookahead != '.') {
        return false;
    }
    advance(lexer);
    skip_blanks(lexer);
    // `.0` is a member of a tuple.
    return is_label_start(lexer->lookahead) || iswdigit(lexer->lookahead);
}

/// Decides whether a statement ends here: after a `;`, or at the start of a line that does not continue it.
static bool scan_statement_end(struct Scan *scan, bool is_explicit, int32_t prior_char) {
    TSLexer *lexer = scan->lexer;
    int32_t c = prior_char ? prior_char : lexer->lookahead;
    if (c == '#' && scan->valid[POSTFIX_IF_MARKER]) {
        return emit(scan, is_at_postfix_if(lexer) ? POSTFIX_IF_MARKER : IMPLICIT_SEMI);
    }
    if (may_follow_modifier(scan->valid, c)) {
        return ends_after_modifier(scan);
    }
    if (is_explicit) {
        return emit(scan, EXPLICIT_SEMI);
    }
    if (is_operator_start(c)) {
        if (!scan_operator_at_line_start(scan, prior_char)) {
            return false;
        }
        // The grammar lets a name start with any character that is not ASCII, also one that operators consist of.
        bool may_be_label = c > 127 && scan->valid[IMPLICIT_SEMI] && lexer->result_symbol == IMPLICIT_SEMI;
        return !may_be_label || !is_at_labeled_closure(lexer);
    }
    if (c == '`') {
        advance(lexer);
        return !is_at_labeled_closure(lexer) && emit(scan, IMPLICIT_SEMI);
    }
    if (is_label_start(c)) {
        return scan_word_at_line_start(scan);
    }
    // The next binding: `let a = b` NEWLINE `, c = d`
    return c != ',' && emit(scan, IMPLICIT_SEMI);
}

/// Finds which directive follows a `#`, and marks its end.
static enum TokenType eat_directive(TSLexer *lexer) {
    char word[WORD_SIZE];
    read_word(lexer, word);
    if (continues_word(lexer->lookahead) || !is_one_of(word, "if elseif else endif")) {
        return HASH_SYMBOL;
    }
    lexer->mark_end(lexer);
    return strcmp(word, "if") == 0       ? DIRECTIVE_IF
           : strcmp(word, "elseif") == 0 ? DIRECTIVE_ELSEIF
           : strcmp(word, "else") == 0   ? DIRECTIVE_ELSE
                                         : DIRECTIVE_ENDIF;
}

// The longest delimiter that Swift's compiler supports.
#define MAX_RAW_STR_HASH_COUNT 255

/// Reads the rest of a regex literal such as `##/a/##`, from the `/` after its opening hashes. It ends at the first `/`
/// that `hash_count` hashes follow, and may contain line breaks only if one follows the opening `/`.
static bool eat_multi_hash_regex(TSLexer *lexer, uint32_t hash_count, bool limit_search) {
    advance(lexer);
    bool is_multiline = is_line_break(lexer->lookahead);
    uint32_t distance = 0;
    while (lexer->lookahead != '\0' && !(limit_search && ++distance > MAX_RAW_STR_RECOVERY_DISTANCE)) {
        int32_t current = lexer->lookahead;
        if (!is_multiline && is_line_break(current)) {
            return false;
        }

        advance(lexer);
        if (current == '\\' && !is_line_break(lexer->lookahead)) {
            // An escaped character cannot close the literal.
            advance(lexer);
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
    TSSymbol *symbol_result
) {
    // After an interpolation, the string around it goes on. Inside one, another string may start.
    bool is_continuing = valid_symbols[RAW_STR_CONTINUING_INDICATOR] && state->raw_str_depth > 0;
    uint32_t hash_count = 0;
    bool is_multiline = false;
    // The last quote consumed while reading the opening delimiter, which may also start the closing one.
    uint8_t opening_quote = '\0';
    if (!valid_symbols[RAW_STR_PART]) {
        // The directives that end a branch of a postfix `#if` are valid where no string may start.
        if (!valid_symbols[DIRECTIVE_ENDIF] || lexer->lookahead != '#') {
            return false;
        }

        advance(lexer);
        *symbol_result = eat_directive(lexer);
        return *symbol_result != HASH_SYMBOL;
    } else if (!is_continuing) {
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
            if (lexer->lookahead == '"') {
                advance(lexer);
                opening_quote = '"';
                if (lexer->lookahead == '"') {
                    advance(lexer);
                    while (lexer->lookahead == ' ' || lexer->lookahead == '\t') {
                        opening_quote = '\0';
                        advance(lexer);
                    }
                    is_multiline = is_line_break(lexer->lookahead);
                }
            }
        } else if (hash_count == 1) {
            lexer->mark_end(lexer);
            *symbol_result = eat_directive(lexer);
            return true;
        } else if (lexer->lookahead == '/' && valid_symbols[MULTI_HASH_REGEX_LITERAL]) {
            *symbol_result = MULTI_HASH_REGEX_LITERAL;
            return eat_multi_hash_regex(lexer, hash_count, is_recovering);
        } else {
            return false;
        }

    } else {
        // This is the end of an interpolation - now it's another raw_str_part. The indicator is a synthetic
        // marker to tell us that the grammar just consumed a `)` symbol to close a raw
        // interpolation (since we don't want to fire on every `)` in existence).
        hash_count = state->raw_strs[state->raw_str_depth - 1].hash_count;
        is_multiline = state->raw_strs[state->raw_str_depth - 1].is_multiline;
    }

    // Every symbol is valid during error recovery, which calls this again from each character that it skips. A string
    // that is still open after an interpolation is searched for each time, and searching all of the rest of the file
    // would take time quadratic in its length, so limit how far to look then. A string that starts here is searched
    // for in full, so that a long one next to an error is still read.
    bool limit_search = is_continuing && valid_symbols[IMPLICIT_SEMI];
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
        uint32_t quote_count = 0;
        lexer->mark_end(lexer); // We always want to parse thru the start of the string so far
        // Advance through anything that isn't a hash symbol, because we want to count those.
        while (lexer->lookahead != '#' && lexer->lookahead != '\0') {
            if (limit_search && ++distance > MAX_RAW_STR_RECOVERY_DISTANCE) {
                return false;
            }
            // Only a multiline string can contain a line break; any other is unterminated at one.
            if (!is_multiline && is_line_break(lexer->lookahead)) {
                return false;
            }

            last_char = lexer->lookahead;
            quote_count = last_char == '"' ? quote_count + 1 : 0;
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
                if (!is_continuing) {
                    if (state->raw_str_depth == MAX_RAW_STR_DEPTH) {
                        return false;
                    }
                    state->raw_strs[state->raw_str_depth++] =
                        (struct RawString) {.hash_count = hash_count, .is_multiline = is_multiline};
                }
                return true;
            } else if (last_char == '"' && (!is_multiline || quote_count >= 3)) {
                // The string is finished! Mark the end here, on the very last hash symbol.
                lexer->mark_end(lexer);
                *symbol_result = RAW_STR_END_PART;
                if (is_continuing) {
                    state->raw_str_depth--;
                }
                return true;
            }
            // Nothing special happened - let the string continue.
        }
    }

    return false;
}

/// Remembers where a block comment ended, with its end already marked, unless the line ends there too.
static void remember_comment(struct Scan *scan, bool may_end) {
    TSLexer *lexer = scan->lexer;
    struct ScannerState *state = scan->state;
    uint32_t end = lexer->get_column(lexer) + 1;
    skip_blanks(lexer);
    int32_t next = lexer->lookahead;
    uint32_t next_column = lexer->get_column(lexer) + 1;
    if (next == '\0' || iswspace(next)) {
        return;
    }
    // Two readings of the same text can only be merged if their scanner states are equal, so nothing is kept that makes
    // no difference. A line break before `in` ends nothing, nor does one before any other word where no statement can
    // end. Whitespace only matters to an operator.
    bool ends_nothing = (next == 'i' && is_at_word(lexer, "in")) || (!may_end && continues_word(next));
    bool has_line_break = scan->line_break && !ends_nothing;
    if (!has_line_break && !is_operator_start(next)) {
        return;
    }
    state->comment_end = end;
    state->after_comment = next_column;
    state->after_comment_char = next;
    state->comment_has_line_break = has_line_break;
}

/// After the `?` of `a` NEWLINE `?/* c */ b : c`, whether that is a ternary: a `:` comes later, outside of any bracket.
static bool is_ternary(TSLexer *lexer) {
    int32_t depth = 0;
    int32_t ternaries = 0;
    bool is_after_space = false;
    read_gap(lexer, false);
    for (int32_t c; (c = lexer->lookahead) != '\0' && depth >= 0; advance(lexer)) {
        if (depth == 0 && (c == ':' || c == ',' || c == ';') && !(c == ':' && ternaries-- > 0)) {
            return c == ':';
        }
        ternaries += depth == 0 && c == '?' && is_after_space;
        is_after_space = iswspace(c);
        depth += bracket_change(c);
    }
    return false;
}

/// Whether what comes after `await` or `unsafe` on its line can only be its operand, not go on from a name.
static bool is_operand_after_name(TSLexer *lexer) {
    switch (lexer->lookahead) {
    case '(':
    case '{':
        return false;
    case '[':
        advance(lexer);
        return read_gap(lexer, false).next == ':';
    case '!':
    case '~':
        advance(lexer);
        return is_operand_start(lexer->lookahead) || lexer->lookahead == '.';
    default:
        return is_operand_start(lexer->lookahead) && !is_at_continuing_word(lexer);
    }
}

/// Whether this line goes on to a comma and another binding of the same declaration.
static bool is_before_next_binding(TSLexer *lexer) {
    int32_t depth = 0;
    for (int32_t c; (c = lexer->lookahead) != '\0' && c != '\n' && c != ';' && depth >= 0;) {
        advance(lexer);
        if (depth > 0 || c != ',') {
            depth += bracket_change(c);
            continue;
        }
        if (read_gap(lexer, false).next == '(') {
            return true;
        }
        while (continues_word(lexer->lookahead) || lexer->lookahead == '`') {
            advance(lexer);
        }
        int32_t next = read_gap(lexer, false).next;
        return next == '=' || next == ':';
    }
    return false;
}

/// Reads the infix operator that follows its marker, which nothing else can.
static bool scan_marked_operator(struct Scan *scan) {
    TSLexer *lexer = scan->lexer;
    while (is_legal_custom_operator(1, '!', lexer->lookahead)) {
        bool is_slash = lexer->lookahead == '/';
        advance(lexer);
        if (is_slash && (lexer->lookahead == '/' || lexer->lookahead == '*')) {
            break;
        }
        lexer->mark_end(lexer);
    }
    return emit(scan, CUSTOM_OPERATOR);
}

/// Reads `?` with the `*` or `/` of a comment after it, at the start of a line. Only a ternary has a comment there.
static bool scan_quest_before_comment(struct Scan *scan) {
    TSLexer *lexer = scan->lexer;
    // A `*` or `/` that belongs to the operator is read, but one more belongs to the comment too.
    int32_t kind = lexer->lookahead;
    int32_t previous = '\0';
    bool is_closed = false;
    while (is_legal_custom_operator(1, '?', lexer->lookahead)) {
        previous = lexer->lookahead;
        advance(lexer);
        is_closed = is_closed || (kind == '*' && previous == '*' && lexer->lookahead == '/');
    }
    lexer->mark_end(lexer);
    if (!scan->after_comment) {
        previous = '\0';
        while (!is_closed && lexer->lookahead != '\0' && !(kind == '/' && lexer->lookahead == '\n')) {
            is_closed = kind == '*' && previous == '*' && lexer->lookahead == '/';
            previous = lexer->lookahead;
            advance(lexer);
        }
        if (is_ternary(lexer)) {
            return false;
        }
    }
    return scan->valid[CUSTOM_OPERATOR] && emit(scan, CUSTOM_OPERATOR);
}

/// Reads a `?` at the start of a line, after an expression.
static bool scan_quest_at_line_start(struct Scan *scan) {
    TSLexer *lexer = scan->lexer;
    const bool *valid = scan->valid;
    uint32_t length = 0;
    bool ends_at_comment = false;
    bool only_quests = true;
    bool starts_with_nil_coalescing = false;
    // A regex literal ends the operator, so there it is an infix one: `?+/a/`.
    struct RegexScan regex_scan = {0};
    while (is_legal_custom_operator(1, '?', lexer->lookahead)) {
        if (lexer->lookahead == '/') {
            if (only_quests && length == 2) {
                lexer->mark_end(lexer);
                starts_with_nil_coalescing = true;
            }
            advance(lexer);
            ends_at_comment = lexer->lookahead == '/' || lexer->lookahead == '*';
            if (ends_at_comment && length == 1) {
                return scan_quest_before_comment(scan);
            }
            if (ends_at_comment) {
                break;
            }
            only_quests = false;
            while (length > 1 && !starts_with_nil_coalescing && regex_scan.outcome == REGEX_UNDECIDED) {
                scan_regex_char(&regex_scan, lexer->lookahead);
                advance(lexer);
            }
        } else {
            only_quests = only_quests && lexer->lookahead == '?';
            advance(lexer);
        }
        length++;
    }
    if (starts_with_nil_coalescing && !ends_at_comment && length > 2) {
        return valid[CUSTOM_OPERATOR] && emit_to_here(scan, CUSTOM_OPERATOR);
    }
    if (only_quests && length <= 2) {
        if (!ends_at_comment) {
            lexer->mark_end(lexer);
        }
        return length == 1 ? scan->after_comment && valid[QUEST_AFTER_COMMENT] && emit(scan, QUEST_AFTER_COMMENT)
                           : valid[NIL_COALESCING_OPERATOR] && emit(scan, NIL_COALESCING_OPERATOR);
    }
    bool begins_statement = !ends_at_comment && valid[IMPLICIT_SEMI_BEFORE_BRACE] &&
                            regex_scan.outcome != REGEX_CLOSED && !iswspace(lexer->lookahead) &&
                            lexer->lookahead != '\0';
    // After a prefix operator these are names, as `x` in `!x`, so that `?+await x` is no statement.
    if (begins_statement && is_at_word(lexer, "await unsafe")) {
        struct Gap gap = read_gap(lexer, false);
        begins_statement = ends_line(gap) || gap.next == '/' || !is_operand_after_name(lexer);
    }
    // Nor where another binding comes after the operand: `let x = a` NEWLINE `?+b, y = c`.
    if (begins_statement && !(valid[OBSERVERS_MARKER] && is_before_next_binding(lexer))) {
        return emit(scan, IMPLICIT_SEMI);
    }
    return valid[INFIX_OPERATOR_MARKER] && emit(scan, INFIX_OPERATOR_MARKER);
}

/// Reads a `?`.
static bool scan_quest(struct Scan *scan, int32_t prior_char) {
    TSLexer *lexer = scan->lexer;
    const bool *valid = scan->valid;
    bool is_after_block = valid[AS_KEYWORD] && valid[IMPLICIT_SEMI] && !valid[CUSTOM_OPERATOR];
    if (scan->line_break && (valid[INFIX_OPERATOR_MARKER] || is_after_block)) {
        return scan_quest_at_line_start(scan);
    }
    // Swift takes a comment for whitespace, so a `?` after one is that of a ternary.
    if (scan->after_comment && valid[QUEST_AFTER_COMMENT]) {
        advance(lexer);
        if (!is_legal_custom_operator(1, '?', lexer->lookahead)) {
            return emit_to_here(scan, QUEST_AFTER_COMMENT);
        }
        if (lexer->lookahead == '/') {
            // This belongs to the operator, also in `?//`.
            advance(lexer);
            lexer->mark_end(lexer);
            return valid[CUSTOM_OPERATOR] && scan_marked_operator(scan);
        }
        return scan_operator(scan, '?');
    }
    return scan_operator(scan, prior_char);
}

/// Whether the brace ahead opens the observers of a property.
static bool opens_observers(TSLexer *lexer) {
    advance(lexer);
    int32_t next = read_gap(lexer, false).next;
    // Attributes, and lines like `#if DEBUG`
    while (next == '@' || next == '#') {
        bool is_directive = next == '#';
        int32_t depth = 0;
        advance(lexer);
        if (is_directive && !is_at_word(lexer, "if elseif else endif")) {
            return false;
        }
        while (
            lexer->lookahead != '\0' && lexer->lookahead != '\n' &&
            (is_directive || depth > 0 || lexer->lookahead == '(' || lexer->lookahead == '.' ||
             continues_word(lexer->lookahead))
        ) {
            depth += (lexer->lookahead == '(') - (lexer->lookahead == ')');
            advance(lexer);
        }
        next = read_gap(lexer, false).next;
    }

    if (next == '/' || !is_at_word(lexer, "willSet didSet")) {
        return false;
    }
    next = read_gap(lexer, false).next;
    return next == '{' || next == '(';
}

/// Whether the parser has reduced a whole statement, which nothing can go on with.
static bool is_after_statement(const bool *valid) {
    for (int symbol = 0; symbol < TOKEN_COUNT; symbol++) {
        if (
            valid[symbol] && symbol != BLOCK_COMMENT && symbol != IMPLICIT_SEMI && symbol != EXPLICIT_SEMI &&
            symbol != IMPLICIT_SEMI_BEFORE_BRACE && symbol != DEFAULT_KEYWORD
        ) {
            return false;
        }
    }
    return true;
}

/// Reads what comes, with no width, before a brace.
static bool scan_brace(struct Scan *scan) {
    TSLexer *lexer = scan->lexer;
    const bool *valid = scan->valid;
    // Where an operand may begin, as after a prefix operator, the brace opens a closure.
    if (valid[RAW_STR_END_PART]) {
        return false;
    }

    lexer->mark_end(lexer);
    // Where a block is expected, tell the parser that a brace has nothing after it on its line, so that it opens the
    // block: `if f(x) {` NEWLINE.
    if (valid[BEFORE_BLOCK_MARKER]) {
        advance(lexer);
        return ends_line(read_gap(lexer, false)) && emit(scan, LINE_END_BRACE_MARKER);
    }

    // On the line after a statement that ends in a brace, or after a value that takes no closure, a brace begins a new
    // statement. Where an operator may follow but no closure, a whole operation ends here, such as an assignment.
    bool begins_statement = scan->line_break && valid[IMPLICIT_SEMI_BEFORE_BRACE] &&
                            (valid[CLOSING_BRACE_MARKER] || valid[NOT_CALLABLE_MARKER] ||
                             (valid[AS_KEYWORD] && !valid[LINE_END_BRACE_MARKER]) || is_after_statement(valid));
    // Swift never takes the observers of a property for a closure.
    if (valid[OBSERVERS_MARKER] && opens_observers(lexer)) {
        return emit(scan, OBSERVERS_MARKER);
    }
    return begins_statement && emit(scan, IMPLICIT_SEMI_BEFORE_BRACE);
}

/// Whether the word that comes next ends a type before it, with the line break there may be between them.
static bool ends_type(const struct Scan *scan) {
    char word[WORD_SIZE];
    read_word(scan->lexer, word);
    return (!continues_word(scan->lexer->lookahead) && is_one_of(word, "else where")) ||
           (scan->line_break && is_declaration_word(scan->lexer, word, /* or_statement */ true));
}

/// After a `>`, reads the end of the generic arguments if the next token shows that they are complete. A `.`,
/// or a comment before that token, is read here too, as looking for the end goes past it.
static bool scan_generic_arguments_end(struct Scan *scan) {
    TSLexer *lexer = scan->lexer;
    struct ScannerState *state = scan->state;
    lexer->mark_end(lexer);
    scan->line_break = state->comment_end != 0 && lexer->get_column(lexer) + 1 == state->comment_end &&
                       state->comment_has_line_break;
    bool directly_after = lexer->lookahead == '^' || lexer->lookahead == '&';
    bool after_line_comment = false;
    while (iswspace(lexer->lookahead) || lexer->lookahead == '/') {
        if (lexer->lookahead != '/') {
            scan->line_break = scan->line_break || is_line_break(lexer->lookahead);
            lexer->advance(lexer, /* skip */ true); // Not part of a `.` after it.
            continue;
        }
        advance(lexer);
        bool is_block_comment = lexer->lookahead == '*';
        // After a line comment, the token would hide it. The lexer reads that comment first.
        if ((is_block_comment && after_line_comment) || (!is_block_comment && lexer->lookahead != '/') ||
            !skip_comment(lexer, &scan->line_break)) {
            return false;
        }
        after_line_comment = !is_block_comment;
        if (is_block_comment) {
            emit_to_here(scan, BLOCK_COMMENT);
            remember_comment(scan, /* may_end */ true);
            return true;
        }
    }
    int32_t next = lexer->lookahead;
    bool ends = closes_operand(next);
    switch (next) {
    case '.':
        advance(lexer);
        return !after_line_comment && lexer->lookahead != '.' && emit_to_here(scan, DOT_OPERATOR);
    case '&':
    case '^':
        advance(lexer);
        // In `a.b<C>& [d]` the operator is `>&`. No operator fits here, which ends the reading as generic arguments.
        if (directly_after) {
            return emit_to_here(scan, CUSTOM_OPERATOR);
        }
        // `A<T> & B`
        ends = next == '&' && (iswspace(lexer->lookahead) || lexer->lookahead == '/');
        break;
    case '{':
        ends = (scan->line_break && scan->valid[NOT_CALLABLE_MARKER]) || opens_observers(lexer);
        break;
    default:
        ends = ends || (scan->line_break && next == '@') || ends_type(scan);
        break;
    }
    return ends && emit(scan, GENERIC_ARGUMENTS_END);
}

/// Whether what follows a `<` can only be generic arguments, as in `a.0<b>)`, `a.0<any P>` and `a.0<() -> b>`.
static bool are_only_generic_arguments(TSLexer *lexer) {
    bool is_type_only = false;
    if (skip_types(lexer, '>', 0, &is_type_only)) {
        return is_type_only || closes_operand(lexer->lookahead);
    }
    if (is_type_only) {
        return true;
    }
    if (lexer->lookahead == '-') {
        advance(lexer);
        if (lexer->lookahead == '>') {
            return true;
        }
    }
    return is_before_opaque_type(lexer);
}

/// Reads a `<` that may open generic arguments.
static bool scan_less_than(struct Scan *scan) {
    TSLexer *lexer = scan->lexer;
    const bool *valid = scan->valid;
    if (!may_open_generic_arguments(valid)) {
        return scan_operator(scan, '\0');
    }
    advance(lexer);
    if (lexer->lookahead == '#') {
        // Where an operand may begin, `<#` is the start of a placeholder.
        return eat_raw_str_part(scan->state, lexer, valid, &lexer->result_symbol);
    }
    if (is_legal_custom_operator(1, '<', lexer->lookahead)) {
        return scan_operator(scan, '<');
    }
    lexer->mark_end(lexer);
    if (valid[NOT_GENERIC_MARKER] && !valid[MACRO_NAME_MARKER]) {
        // An operand cannot name an `any` type here, so `a.0<any P>(b)` is left to the other reading.
        return valid[LESS_THAN] && !are_only_generic_arguments(lexer) && emit(scan, LESS_THAN);
    }
    bool is_type_only = false;
    if (!skip_types(lexer, '>', 0, &is_type_only)) {
        return false;
    }
    int32_t next = lexer->lookahead;
    advance(lexer);
    if (valid[MACRO_NAME_MARKER]) {
        bool opens_comment = next == '/' && (lexer->lookahead == '/' || lexer->lookahead == '*');
        return !is_type_only && next != '?' && next != '!' && next != '.' && is_operator_start(next) &&
               !opens_comment && emit(scan, LESS_THAN);
    }
    // These can be nothing else. Swift decides that from the `>`, which a call or a member has to follow directly.
    return (next == '(' || next == '[' || (next == '.' && continues_word(lexer->lookahead))) &&
           emit(scan, GENERIC_ARGUMENTS_START);
}

/// Reads a `!` directly after an expression. That is the postfix operator, also in `x!!`, `x!?.y` and `x!-y`. Only
/// `x!=y` compares.
static bool scan_bang_after_operand(struct Scan *scan) {
    TSLexer *lexer = scan->lexer;
    advance(lexer);
    int32_t next = lexer->lookahead;
    if (next == '.' || !is_legal_custom_operator(1, '!', next)) {
        return scan_operator(scan, '!');
    }
    lexer->mark_end(lexer);
    if (next == '=') {
        advance(lexer);
        if (lexer->lookahead == '=') {
            advance(lexer);
        }
        // `x!=y` or `x!==y`, but in `x!===y` the operator is `===`.
        if (!is_legal_custom_operator(3, '!', lexer->lookahead)) {
            return emit_to_here(scan, CUSTOM_OPERATOR);
        }
    }
    return emit(scan, BANG);
}

/// Reads a `&` after what may be a type or an operand with generic arguments. `A<T> & !b` is an operation, as the
/// operand after the `&` is not a type.
static bool scan_ampersand_after_generic(struct Scan *scan) {
    TSLexer *lexer = scan->lexer;
    lexer->mark_end(lexer);
    if (scan->spaced) {
        remember_comment(scan, /* may_end */ true); // Keeps the `&` from being read as a postfix operator.
    }
    advance(lexer);
    if (!iswspace(lexer->lookahead) && lexer->lookahead != '/') {
        return scan_operator(scan, '&');
    }
    int32_t next = read_gap(lexer, false).next;
    return next != '/' && !iswalnum(next) && next != '_' && next != '`' && next != '(' && next != '~' && next != '@' &&
           emit(scan, GENERIC_ARGUMENTS_END);
}

/// Skips the whitespace ahead of the token, and recognizes the place after a comment that has been read before.
static void skip_leading_whitespace(struct Scan *scan) {
    TSLexer *lexer = scan->lexer;
    struct ScannerState *state = scan->state;
    if (state->comment_end != 0 && lexer->get_column(lexer) + 1 == state->comment_end) {
        while (lexer->lookahead == ' ' || lexer->lookahead == '\t') {
            scan->spaced = true;
            lexer->advance(lexer, true);
        }
        if (lexer->get_column(lexer) + 1 == state->after_comment && lexer->lookahead == state->after_comment_char) {
            scan->spaced = true;
            scan->after_comment = true;
            scan->line_break = state->comment_has_line_break;
        }
    }
    state->comment_end = 0;
    while (iswspace(lexer->lookahead)) {
        scan->spaced = true;
        scan->line_break = scan->line_break || is_line_break(lexer->lookahead);
        lexer->advance(lexer, true);
    }
    lexer->mark_end(lexer);
}

/// Whether an expression ends before a member at the start of this line. As in Swift, a condition with a block after it
/// does after a closure, so the closure is the block. Nor is there a member of an `if` or `switch` that is a whole
/// value (`x = if a { b } else { c }` NEWLINE `.d()`).
static bool ends_before_member(const bool *valid) {
    if (valid[TRAILING_CLOSURE_MARKER]) {
        // The braces of an empty `switch` could be either.
        return valid[BEFORE_BLOCK_MARKER] && (!valid[IMPLICIT_SEMI] || valid[CLOSING_BRACE_MARKER]);
    }
    return valid[CLOSING_BRACE_MARKER] && valid[IMPLICIT_SEMI];
}

/// Whether an expression ends before the token that starts this line, although no statement may end there. A `(` or `[`
/// never opens a call's or subscript's arguments there: it begins a new expression. Inside an `if` condition, a block
/// read as a trailing closure would otherwise take the next line for its subscript (`if f() { return }` NEWLINE
/// `[1].forEach { ... }`). Ending the expression fails that reading, and the parser keeps the one in which the line break
/// ended a statement.
static bool may_end_expression(const bool *valid, int32_t c, int32_t next) {
    bool is_bracket = next == '(' || next == '[';
    if (valid[AS_KEYWORD]) {
        return is_bracket || (c != '.' && c != '?' && is_operator_start(c));
    }
    // The same after a dotted name read as a type, where the bracket would open a constructor's arguments (`let p = o.q`
    // NEWLINE `(a ?? b).run()` read as `o.q(a ?? b)`). An attribute's name never gets here: its dots are not `_dot` (see
    // `_attribute_name`), and there a function type, closure parameters or a capture list may follow on the next line.
    return is_bracket && valid[DOT_OPERATOR] && !valid[RAW_STR_PART] && !valid[NEVER];
}

static bool scan_token(struct Scan *scan) {
    TSLexer *lexer = scan->lexer;
    const bool *valid = scan->valid;
    bool may_end_statement = valid[IMPLICIT_SEMI] && valid[EXPLICIT_SEMI];
    int32_t c = lexer->lookahead;
    int32_t prior_char = '\0';

    if (c == ';' && may_end_statement) {
        advance(lexer);
        lexer->mark_end(lexer);
        return scan_statement_end(scan, /* is_explicit */ true, '\0');
    }
    bool is_slash = c == '/';
    if (is_slash) {
        advance(lexer);
        if (lexer->lookahead == '*') {
            if (!skip_comment(lexer, &scan->line_break)) {
                return false;
            }
            emit_to_here(scan, BLOCK_COMMENT);
            remember_comment(scan, valid[IMPLICIT_SEMI] || valid[IMPLICIT_SEMI_BEFORE_BRACE] ||
                                       valid[TRAILING_CLOSURE_MARKER]);
            return true;
        }
    }
    // After an interpolation, all but a comment is text.
    if (valid[RAW_STR_CONTINUING_INDICATOR] && !valid[IMPLICIT_SEMI]) {
        return eat_raw_str_part(scan->state, lexer, valid, &lexer->result_symbol);
    }
    if (is_slash) {
        // At the start of a line where an expression but no statement may end, a line comment is read as an operator
        // from its second slash on.
        if (lexer->lookahead == '/' && !(scan->line_break && valid[AS_KEYWORD] && !valid[IMPLICIT_SEMI])) {
            return false;
        }
        prior_char = lexer->lookahead == '/' ? '\0' : c;
    }

    int32_t next = lexer->lookahead;
    if (scan->line_break) {
        if (c == '.' && ends_before_member(valid)) {
            return emit(scan, IMPLICIT_SEMI);
        }
        bool is_directive = c == '#' && (valid[DIRECTIVE_IF] || valid[DIRECTIVE_ENDIF]);
        if (
            may_end_statement ? c != '?' && c != ':' && c != '{' && !is_directive
                              : !valid[IMPLICIT_SEMI] && may_end_expression(valid, c, next)
        ) {
            return scan_statement_end(scan, /* is_explicit */ false, prior_char);
        }
    }

    if (prior_char && scan->line_break && (next == '#' || next == '{' || next == '?' || next == '&')) {
        // At the start of a line that decides nothing, a `/` is read along with what follows it.
        c = next;
    } else if (prior_char && next == '#') {
        return eat_raw_str_part(scan->state, lexer, valid, &lexer->result_symbol);
    }
    switch (c) {
    case '#':
        // Where no statement may end, as inside parentheses, there is no implicit semicolon to weigh the marker
        // against. The branch of an enclosing `#if` may end here instead.
        if (valid[POSTFIX_IF_MARKER] && !valid[IMPLICIT_SEMI] && !valid[RAW_STR_PART]) {
            lexer->mark_end(lexer);
            return is_at_postfix_if(lexer) && emit(scan, POSTFIX_IF_MARKER);
        }
        return eat_raw_str_part(scan->state, lexer, valid, &lexer->result_symbol);
    case '{':
        return scan_brace(scan);
    case '?':
        if (scan_quest(scan, prior_char)) {
            return true;
        }
        break;
    case '<':
        return scan_less_than(scan);
    case '&':
        if (valid[GENERIC_ARGUMENTS_END]) {
            return scan_ampersand_after_generic(scan);
        }
        break;
    case '!':
        if (!scan->spaced && valid[INFIX_OPERATOR_MARKER] && !is_after_cast_type(valid)) {
            return scan_bang_after_operand(scan);
        }
        break;
    default:
        break;
    }
    if (c != '?' && (is_operator_start(c) ? scan_operator(scan, prior_char) : scan_word(scan))) {
        return true;
    }
    // During error recovery, an open raw string may go on here.
    return valid[RAW_STR_CONTINUING_INDICATOR] && scan->state->raw_str_depth > 0 &&
           lexer->lookahead != '#' && eat_raw_str_part(scan->state, lexer, valid, &lexer->result_symbol);
}

bool tree_sitter_swift_external_scanner_scan(
    void *payload,
    TSLexer *lexer,
    const bool *valid_symbols
) {
    // Every symbol is valid during error recovery, so what these say about the place is not true there.
    static const enum TokenType CONTEXT_MARKERS[] = {
        IN_STRING_LITERAL,  MODIFIER_MARKER,       POSTFIX_IF_MARKER,       AWAIT_NAME,
        POSTFIX_THREE_DOT,  POSTFIX_OPERATOR,      NOT_CALLABLE_MARKER,     GENERIC_ARGUMENTS_END,
        MACRO_NAME_MARKER,  QUEST_AFTER_COMMENT,   GENERIC_ARGUMENTS_START, NOT_GENERIC_MARKER,
        INFIX_OPERATOR_MARKER,
    };
    bool recovery_symbols[TOKEN_COUNT];
    if (valid_symbols[NEVER] && valid_symbols[RAW_STR_CONTINUING_INDICATOR]) {
        memcpy(recovery_symbols, valid_symbols, sizeof(recovery_symbols));
        for (size_t i = 0; i < sizeof(CONTEXT_MARKERS) / sizeof(CONTEXT_MARKERS[0]); i++) {
            recovery_symbols[CONTEXT_MARKERS[i]] = false;
        }
        valid_symbols = recovery_symbols;
    }

    struct Scan scan = {.lexer = lexer, .valid = valid_symbols, .state = payload};
    // Nothing here is scanned externally: whitespace and `/*` are part of the string.
    if (valid_symbols[IN_STRING_LITERAL]) {
        return false;
    }
    // Where these may belong to a type, as in `(A<T>, B)`, only a `&` can tell.
    if (valid_symbols[GENERIC_ARGUMENTS_END] && !valid_symbols[DOUBLE_OPTIONAL]) {
        return scan_generic_arguments_end(&scan);
    }
    if (valid_symbols[CUSTOM_OPERATOR] && !valid_symbols[EQ_EQ] && is_operator_start(lexer->lookahead)) {
        return scan_marked_operator(&scan);
    }

    skip_leading_whitespace(&scan);
    return scan_token(&scan);
}
