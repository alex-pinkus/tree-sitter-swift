; format-ignore
[
  ; ... refers to the section that will get affected by this indent.begin capture
  (protocol_body)               ; protocol Foo { ... }
  (class_body)                  ; class Foo { ... }
  (enum_class_body)             ; enum Foo { ... }
  (function_declaration)        ; func Foo (...) {...}
  (init_declaration)            ; init(...) {...}
  (deinit_declaration)          ; deinit {...}
  (computed_property)           ; { ... }
  (subscript_declaration)       ; subscript Foo(...) { ... }

  (computed_getter)             ; get { ... }
  (computed_setter)             ; set { ... }

  (assignment)                  ; a = b

  (control_transfer_statement)  ; return ...
  (for_statement)
  (while_statement)
  (repeat_while_statement)
  (do_statement)
  (if_statement)
  (switch_statement)
  (guard_statement)

  (type_parameters)             ; x<Foo>
  (tuple_type)                  ; (...)
  (array_type)                  ; [String]
  (dictionary_type)             ; [Foo: Bar]

  (call_expression)             ; callFunc(...)
  (postfix_if_config_expression) ; foo #if ... .bar() #endif
  (tuple_expression)            ; ( foo + bar )
  (array_literal)               ; [ foo, bar ]
  (dictionary_literal)          ; [ foo: bar, x: y ]
  (lambda_literal)
  (willset_didset_block)
  (willset_clause)
  (didset_clause)
] @indent.begin

(init_declaration) @indent.begin

(init_declaration
  (modifiers)
  "init" @indent.branch)

(init_declaration
  (modifiers
    .
    [
      (attribute)
      (if_config_block)
    ]
    (_)* @indent.branch))

(init_declaration
  "(" @indent.branch)

; indentation for init parameters
(init_declaration
  ")" @indent.branch @indent.end)

(init_declaration
  (parameter) @indent.begin
  (#set! indent.immediate))

; @something(...)
(modifiers
  (attribute) @indent.begin)

(if_config_clause
  (attribute) @indent.begin)

(function_declaration
  (modifiers
    .
    [
      (attribute)
      (if_config_block)
    ]
    (_)* @indent.branch)
  .
  _ @indent.branch
  (#not-kind-eq? @indent.branch "type_parameters" "parameter"))

; #if DEBUG
; @something
; #endif
; func ...
(function_declaration
  (modifiers
    (if_config_block
      [
        (if_config_clause
          (attribute) @indent.branch)
        (if_config_clause
          (directive
            [
              "#elseif"
              "#else"
            ]) @indent.branch)
        (directive) @indent.branch
      ])))

(ERROR
  [
    "<"
    "{"
    "("
    "["
  ]) @indent.begin

; arguments on their own lines, when the call itself started on an earlier line
((value_arguments) @indent.begin
  (#lua-match? @indent.begin "^[([][ \t]*\n"))

; modifiers chained onto a multi-line block line up with its first line:
; VStack {
; }
; .padding()
(call_expression
  (navigation_expression
    target: (_) @_target)
  (#lua-match? @_target "^[^\n]*[{([][ \t]*\n")) @indent.dedent

; VStack {
; }
; #if os(iOS)
; .padding()
; #endif
(postfix_if_config_expression
  target: (_) @_target
  (#lua-match? @_target "^[^\n]*[{([][ \t]*\n")) @indent.dedent

; VStack { item in
; }
; .padding()
(call_expression
  (navigation_expression
    target: (_) @_target)
  (#lua-match? @_target "^[^\n]*{[^\n{}]* in[ \t]*\n")) @indent.dedent

; VStack { item in
; }
; #if os(iOS)
; .padding()
; #endif
(postfix_if_config_expression
  target: (_) @_target
  (#lua-match? @_target "^[^\n]*{[^\n{}]* in[ \t]*\n")) @indent.dedent

; if-elseif
(if_statement
  (if_statement) @indent.dedent)

; case Foo:
; default Foo:
; @attribute default Foo:
(switch_entry
  .
  _ @indent.branch)

(function_declaration
  ")" @indent.branch)

(type_parameters
  ">" @indent.branch @indent.end .)

(tuple_expression
  ")" @indent.branch @indent.end)

(value_arguments
  ")" @indent.branch @indent.end)

(tuple_type
  ")" @indent.branch @indent.end)

(modifiers
  (attribute
    ")" @indent.branch @indent.end))

(if_config_clause
  (attribute
    ")" @indent.branch @indent.end))

[
  "}"
  "]"
] @indent.branch @indent.end

[
  ; (ERROR)
  (comment)
  (multiline_comment)
  (raw_str_part)
  (multi_line_string_literal)
] @indent.auto

(directive) @indent.ignore

