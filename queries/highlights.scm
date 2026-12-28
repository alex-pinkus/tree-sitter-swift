[
  "."
  ";"
  ":"
  ","
] @punctuation.delimiter

[
  "("
  ")"
  "["
  "]"
  "{"
  "}"
] @punctuation.bracket

; Identifiers
(type_identifier) @type

[
  (self_expression)
  (super_expression)
] @variable.builtin

; Keywords
;
; Keywords are matched as bare tokens wherever possible: in incomplete code the parser may not
; have built the surrounding node yet.
;
; The exceptions are the words that can also name things (`actor`, `open`, `copy`, ...). Such a
; name is a `simple_identifier` with the keyword token inside it, so a bare pattern would claim it.
[
  "func"
  "deinit"
  "macro"
] @keyword.function

[
  "public"
  "private"
  "internal"
  "fileprivate"
  "infix"
  "postfix"
  "prefix"
  "mutating"
  "nonmutating"
  "static"
  "dynamic"
  "optional"
  "distributed"
  "inout"
  "@escaping"
  "@autoclosure"
] @keyword.modifier

[
  (visibility_modifier)
  (member_modifier)
  (function_modifier)
  (property_modifier)
  (parameter_modifier)
  (inheritance_modifier)
  (property_behavior_modifier)
  (mutation_modifier)
] @keyword.modifier

(simple_identifier) @variable

(module_selector) @module

(function_declaration
  (simple_identifier) @function.method)

(protocol_function_declaration
  name: (simple_identifier) @function.method)

(init_declaration
  "init" @constructor)

(parameter
  external_name: (simple_identifier) @variable.parameter)

(parameter
  name: (simple_identifier) @variable.parameter)

(type_parameter
  (type_identifier) @variable.parameter)

(inheritance_constraint
  (identifier
    (simple_identifier) @variable.parameter))

(equality_constraint
  (identifier
    (simple_identifier) @variable.parameter))

[
  "protocol"
  "extension"
  "indirect"
  "nonisolated"
  "override"
  "convenience"
  "required"
  "associatedtype"
  "precedencegroup"
  "operator"
  "some"
  "any"
  "weak"
  "unowned"
  "unowned(safe)"
  "unowned(unsafe)"
  "didSet"
  "willSet"
  "get"
  "_modify"
  "borrow"
  "mutate"
  "_read"
  "yielding"
  "subscript"
  "let"
  "var"
  "is"
  "as"
  "as?"
  "as!"
  "case"
  "fallthrough"
  "yield"
  (throws)
  (where_keyword)
  (default_keyword)
  ; `get`, `set` and `_modify` along with any modifier in front of them
  (getter_specifier)
  (setter_specifier)
  (modify_specifier)
  (else)
  (as_operator)
] @keyword

[
  "enum"
  "struct"
  "class"
  "typealias"
] @keyword.type

[
  "async"
  "await"
] @keyword.coroutine

"import" @keyword.import

[
  "for"
  "while"
  "repeat"
  "continue"
  "break"
] @keyword.repeat

[
  "guard"
  "if"
  "switch"
] @keyword.conditional

"return" @keyword.return

[
  "do"
  "try"
  (try_operator)
  (throw_keyword)
  (catch_keyword)
] @keyword.exception

"init" @constructor

"self" @variable.builtin

[
  "true"
  "false"
] @boolean

; Keywords that are matched in context
(for_statement
  "in" @keyword.repeat)

(lambda_literal
  "in" @keyword.operator)

(class_declaration
  declaration_kind: "actor" @keyword.type)

(unsafe_expression
  "unsafe" @keyword)

[
  (type_parameter_pack
    "each" @keyword)
  (value_parameter_pack
    "each" @keyword)
]

(discard_statement
  "discard" @keyword)

(consume_expression
  [
    "consume"
    "copy"
  ] @keyword)

; Incomplete code, where the surrounding node may be missing
(ERROR
  "actor" @keyword.type)

(ERROR
  [
    "in"
  ] @keyword)

(shebang_line) @keyword.directive

(class_body
  (property_declaration
    (pattern
      (simple_identifier) @variable.member)))

(if_config_clause
  member: (property_declaration
    (pattern
      (simple_identifier) @variable.member)))

(protocol_property_declaration
  (pattern
    (simple_identifier) @variable.member))

(navigation_expression
  (navigation_suffix
    (simple_identifier) @variable.member))

(value_argument
  name: (value_argument_label
    (simple_identifier) @variable.member))

(modifiers
  (attribute
    "@" @attribute
    (user_type
      (type_identifier) @attribute)))

(if_config_clause
  (attribute
    "@" @attribute
    (user_type
      (type_identifier) @attribute)))

; Function calls
(call_expression
  (simple_identifier) @function.call) ; foo()

(call_expression
  ; foo.bar.baz(): highlight the baz()
  (navigation_expression
    (navigation_suffix
      (simple_identifier) @function.call)))

(call_expression
  (prefix_expression
    (simple_identifier) @function.call)) ; .foo()

(call_expression
  (scoped_identifier
    (simple_identifier) @function.call)) ; Module::foo()

((navigation_expression
  (simple_identifier) @type) ; SomeType.method(): highlight SomeType as a type
  (#match? @type "^[A-Z]"))

(directive) @keyword.directive

; See https://docs.swift.org/swift-book/documentation/the-swift-programming-language/lexicalstructure/#Keywords-and-Punctuation
[
  (diagnostic)
  (availability_condition)
  (playground_literal)
  (key_path_string_expression)
  (selector_expression)
  (external_macro_definition)
] @function.macro

(special_literal) @constant.macro

(ternary_expression
  [
    "?"
    ":"
  ] @keyword.conditional.ternary)

(statement_label) @label

; Comments
[
  (comment)
  (multiline_comment)
] @comment @spell

((comment) @comment.documentation
  (#match? @comment.documentation "^///[^/]"))

((comment) @comment.documentation
  (#match? @comment.documentation "^///$"))

((multiline_comment) @comment.documentation
  (#match? @comment.documentation "^/[*][*][^*].*[*]/$"))

; String literals
(line_str_text) @string

(str_escaped_char) @string.escape

(multi_line_str_text) @string

(raw_str_part) @string

(raw_str_end_part) @string

(line_string_literal
  [
    "\\("
    ")"
  ] @punctuation.special)

(multi_line_string_literal
  [
    "\\("
    ")"
  ] @punctuation.special)

(raw_str_interpolation
  [
    (raw_str_interpolation_start)
    ")"
  ] @punctuation.special)

[
  "\""
  "\"\"\""
] @string

; Basic literals
[
  (integer_literal)
  (hex_literal)
  (oct_literal)
  (bin_literal)
] @number

(real_literal) @number.float

(boolean_literal) @boolean

(nil_literal) @constant.builtin

(wildcard_pattern) @character.special

; Regex literals
(regex_literal) @string.regexp

; Operators
(custom_operator) @operator

[
  "+"
  "-"
  "*"
  "/"
  "%"
  "="
  "+="
  "-="
  "*="
  "/="
  "<"
  ">"
  "<<"
  ">>"
  "<="
  ">="
  "++"
  "--"
  "^"
  "&"
  "&&"
  "|"
  "||"
  "~"
  "%="
  "!="
  "!=="
  "=="
  "==="
  "?"
  "??"
  "->"
  "..<"
  "..."
  (bang)
] @operator

(type_arguments
  [
    "<"
    ">"
  ] @punctuation.bracket)
