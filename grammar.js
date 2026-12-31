"use strict";
/*
 * MIT License
 *
 * Copyright (c) 2021 alex-pinkus
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */
const PRECS = {
  // The binary operators, in Swift's order (its standard library's precedence groups):
  disjunction: 3, // ||
  conjunction: 4, // &&
  equality: 5, // == (ComparisonPrecedence, as are the next two)
  comparison: 6, // <
  // An operator the scanner lexes as `custom_operator`: the comparisons it takes from
  // the standard library (`!=`, `<=`, `>=`, `===`, `~=`) as well as user-defined ones.
  infix_operations: 6,
  nil_coalescing: 8, // ??
  check: 9, // is (CastingPrecedence, with `as`)
  as: 9,
  // RangeFormationPrecedence (`..<`, `...`) sits between casting and addition.
  range: 10,
  addition: 11, // + - | ^
  multiplication: 12, // * / % &
  bitwise_shift: 13, // << >>
  // Prefix operators bind tighter than any binary operator (`-a * b` is `(-a) * b`,
  // `~a & b` is `(~a) & b`) and looser than calls (`!f()` is `!(f())`).
  prefix_operations: 14,
  postfix_if: 15,
  consume: 16,
  // Above the default 0 of the operator-reference and binary-operator readings of the same token.
  prefix_operator_token: 1,
  // Above every binary and prefix operator: see `call_expression`.
  call_with_arguments: 17,
  // An implicit member (`.foo`) is complete before an argument list applies to it: `.foo(x)`
  // calls `.foo`, as it always has. `x!`, `x++` bind at the same level.
  implicit_member: 18,
  postfix_operations: 18,
  // Highest: `.a.b` and `!a.b` keep the navigation inside the prefix.
  navigation: 19,
  block: 2,
  loop: 1,
  keypath: 1,
  repeat_keyword: 1,
  control_transfer: 0,
  // Above taking a directive as the operand: see `first_local_statement`.
  bare_control_transfer: 1,
  tuple: -1,
  if: -1,
  switch: -1,
  do: -1,
  fully_open_range: -1,
  expr: -1,
  ty: -1,
  // A pack expansion that ends a condition: above the routes through `_expression`, which only meet it on
  // the `{` or `,` there.
  condition_effect: 1,
  call: -2,
  // A trailing closure on an expression that is not usually a callee (`a + b { }`). Below everything, so that an
  // operator or `try` ends first.
  call_any: -5,
  // `try`, `await` and `unsafe` ending a condition (`_effect_before_block`). The same as `call`, so that a `{` may be
  // either a trailing closure or the block.
  effect_before_block: -2,
  // A `?` after a ternary's last operand opens a ternary of that operand
  // (`a ? b : c ? d : e` is `a ? b : (c ? d : e)`, as Swift reads it) instead of ending the first one
  // there, which read `(a ? b : c) ? d : e`.
  ternary: -1,
  call_suffix: -2,
  range_suffix: -2,
  // No higher than anything that can continue an expression: `repeat each x ? a : b` repeats the whole ternary.
  pack_expansion: -2,
  // `try`, `await` and `unsafe` with any operand. Below `call`, so that a `{` after the operand is its trailing
  // closure, and above `assignment`: `try x = y` assigns to `try x`.
  effect: -2,
  // Below `effect_before_block`: ahead of a block, only `_effect_before_block` weighs this against a function named
  // `unsafe`.
  unsafe_before_brace: -3,
  assignment: -4,
  comment: -3,
  lambda: -3,
  regex: -4,
};

const DYNAMIC_PRECS = {
  call: 1,
};

const DEC_DIGITS = token(sep1(/[0-9]+/, /_+/));
const HEX_DIGITS = token(sep1(/[0-9a-fA-F]+/, /_+/));
const OCT_DIGITS = token(sep1(/[0-7]+/, /_+/));
const BIN_DIGITS = token(sep1(/[01]+/, /_+/));
const REAL_EXPONENT = token(seq(/[eE]/, optional(/[+-]/), DEC_DIGITS));
const HEX_REAL_EXPONENT = token(seq(/[pP]/, optional(/[+-]/), DEC_DIGITS));

const EMOJI = tree_sitter_version_supports_emoji();

const NON_LOWER_START = EMOJI
  ? String.raw`(_|[^a-z\P{XID_Start}]|[^0-9#*\P{Emoji}])`
  : String.raw`(_|[^a-z\P{XID_Start}])`;
const NON_LOWER_CONTINUE = EMOJI
  ? String.raw`([^a-z\P{XID_Continue}]|[^#*\P{Emoji}]|\x{200D})`
  : String.raw`[^a-z\P{XID_Continue}]`;
const MODIFIER = EMOJI ? String.raw`(\p{EMod}|\x{FE0F}\x{20E3}?)?` : "";
const ID_TAIL = `${MODIFIER}(([a-z]|${NON_LOWER_CONTINUE})${MODIFIER})*`;
const LEXICAL_IDENTIFIER = new RegExp(`([a-z]|${NON_LOWER_START})${ID_TAIL}`);
const RESERVED_WORDS = (
  "as associatedtype break case catch class continue default defer deinit do " +
  "else enum extension fallthrough false fileprivate for func guard if import " +
  "in init inout internal is let nil operator precedencegroup private protocol " +
  "public rethrows return self static struct subscript super switch throw " +
  "throws true try typealias var where while"
).split(" ");

module.exports = grammar({
  name: "swift",
  conflicts: ($) => [
    // The braces in `a.b<C> { didSet { } }` are observers, or closures passed to what comes before them.
    [$._final_specialized_member, $.call_expression],
    // `borrow {` in a computed property opens an accessor, or calls `borrow` with a trailing closure.
    [$._contextual_simple_identifier, $._borrow_specifier],
    [$._contextual_simple_identifier, $._mutate_specifier],
    [$._contextual_simple_identifier, $._async_name],
    [
      $._direct_or_indirect_binding,
      $._if_let_binding,
      $._unbound_expression_pattern,
      $._final_case_keyword,
    ],
    [$._if_let_binding, $._unbound_expression_pattern, $._final_case_keyword],
    // `if case nil as T = x`: a cast in a pattern, or an expression
    [$._primary_expression, $._direct_or_indirect_binding],
    [$.as_expression, $.check_expression, $._top_level_statement],
    [$.as_expression, $.check_expression, $._unconditional_local_statement],
    // `f(x) {`: the closure is passed along with the arguments, or to what the call returns, or the brace opens a body.
    [
      $._call_suffix_arguments,
      $.call_suffix,
      $._call_suffix_arguments_and_closures,
    ],
    [$._call_suffix_arguments, $.call_suffix],
    [$._call_suffix_arguments, $._call_suffix_arguments_and_closures],
    // `a.b<C>`: a method that is given generic arguments, a member of a generic type, or a comparison.
    [
      $._key_path_value,
      $._key_path_value_call,
      $._specialized_member,
      $._final_specialized_member,
      $.call_expression,
      $._closure_call_callee,
    ],
    [
      $._postfix_operand,
      $._specialized_member,
      $._final_specialized_member,
      $.call_expression,
      $._closure_call_callee,
    ],
    // Whether a name follows the dot after `\\A`.
    [$.key_path_expression],
    [$._specialized_member, $.call_expression],
    // Whether the name after the `\\` has generic arguments.
    [$._key_path_type_name, $._generic_type_name],
    // The `{` in `if .a.b<T> {` opens a closure passed to the method, or the block.
    [$._implicit_member_generic_call, $._implicit_member_before_block_member],
    [$._dotted_specialized_type, $._dotted_type_before_block],
    // The dot in `case .a` begins a pattern, or an expression such as `.a + b`; `A<T>.b` is either as well.
    [$._implicit_member_dot, $._case_pattern],
    [$._implicit_member_dot, $._pattern_implicit_member, $._case_pattern],
    // `case (a)` is a pattern, or begins an expression such as `(a) + b`.
    [$._binding_pattern_with_expr, $.tuple_expression],
    [$._parenthesized_callee, $.tuple_expression, $._binding_pattern_with_expr],
    // `f(*` begins a reference to the operator or, as in `f(*/a/)`, applies it to a regex literal.
    [$._operator_before_regex, $._referenceable_operator],
    [$._multiplicative_operator, $._operator_before_regex],
    [$._comparison_operator, $._operator_before_regex],
    // The braces of a property that hold nothing but empty blocks.
    [$._undecided_accessors, $._undecided_observers],
    // A `case` without statements may be followed by an attribute, which belongs to the next case or to a statement.
    [$.switch_entry],
    [$._branch_switch_entry],
    [
      $._contextual_simple_identifier,
      $._nonisolated_unsafe_modifier,
      $.member_modifier,
    ],
    [$._nonisolated_unsafe_modifier, $.member_modifier],
    [$._contextual_simple_identifier, $._nonisolated_unsafe_modifier],
    // @Type(... could either be an annotation constructor invocation or an annotated expression
    [$.attribute],
    [$._attribute_argument],
    // Is `foo { ... }` a constructor invocation or function invocation?
    [$._simple_user_type, $.simple_identifier],
    // Is the `<` in `a < b` the start of generic arguments or a comparison?
    [$._generic_type_name, $.simple_identifier],
    [$._simple_user_type, $._generic_type_name],
    // `(Set<Int>?.none, 1)` is a tuple of expressions, `(Set<Int>?, Int).self` one of types.
    [$._simple_user_type, $._specialized_type],
    // `[(A) -> B]()` creates a collection, `[(A)]()` calls a literal.
    [$._unannotated_type, $._weighted_type],
    [$._unannotated_type, $.tuple_type_item],
    [$._unannotated_type, $._metatype_tuple_type_item],
    [$._unannotated_type, $.tuple_type_item, $._metatype_tuple_type_item],
    [$._optional_specialized_type, $._optional_generic_type],
    // To support nested types A.B not being interpreted as `(navigation_expression ... (type_identifier)) (navigation_suffix)`
    [$.user_type, $._user_type_prefix],
    // How to tell the difference between Foo.bar(with:and:), and Foo.bar(with: smth, and: other)? You need GLR
    [$.value_argument],
    // { (foo, bar) ...
    [$._closure_callee, $.lambda_parameter],
    [$._primary_expression, $.lambda_parameter],
    [$.lambda_function_type_parameters],
    [$.lambda_parameter],
    // After a `{` in a function or switch context, it's ambigous whether we're starting a set of local statements or
    // applying some modifiers to a capture or pattern.
    [$.modifiers],
    // Inside a switch case, an attribute or modifier after a statement could start either the next statement or the
    // next case's modifiers (`@unknown default:`).
    [$._case_statements],
    [$._case_branch_statements],
    // `{ [self, b, c] ...` could be a capture list or an array literal depending on what else happens.
    [$._closure_callee, $.capture_list_item],
    [$._primary_expression, $.capture_list_item],
    // `foo() { }` is one call with a trailing closure, or a call followed by something else that opens with `{`
    // (an `if` body, say). The same choice `call_suffix` leaves to the parser.
    [$.call_suffix],
    [$.call_suffix, $._call_suffix_arguments_and_closures],
    // `f(x) { } { }` and `(f) { }`: the closure is passed to what comes before it, or opens a body.
    [$._parenthesized_callee, $.tuple_expression],
    // The `{` in `each x {` opens a closure passed to `x`, or a body.
    [$.value_parameter_pack, $._each_closure_call],
    // `try`, `await` and `unsafe` apply to as much as they can. Ahead of a `{` the operand may also end there, before a
    // block (`if try f { }`) or observers (`var x = try f() { didSet { } }`). Follow both and keep the one that parses.
    [$.try_expression, $._try_before_block],
    [$.await_expression, $._await_before_block],
    [$.unsafe_expression, $._unsafe_before_block],
    // `A<T>.b`: a type, or a member of one.
    [$._simple_user_type, $._navigable_generic_type],
    [$._simple_user_type, $._specialized_type, $._navigable_generic_type],
    [$._simple_user_type, $._specialized_type, $._dotted_specialized_type],
    // `.a.b` before a `<`: a member compared, a type with generic arguments, or a method given some.
    [
      $.prefix_expression,
      $._implicit_member_generic_call,
      $._implicit_member_specialized,
      $._implicit_member_final_member,
    ],
    [
      $.prefix_expression,
      $._implicit_member_generic_call,
      $._implicit_member_specialized,
      $._implicit_member_final_member,
      $._implicit_member_before_block_member,
    ],
    [$._simple_user_type, $._dotted_specialized_type],
    // Both readings of `unsafe {` in `if a ? unsafe { } : b { }`.
    [$.call_expression, $._unsafe_name_closure_call],
    // In `if a<T> { }` nothing is constructed, in `if a<T> { } { }` something is.
    [$._specialized_type, $._type_before_block],
    // `f(x)` is a call, or constructs a type `f`.
    [$.simple_identifier, $._unspecialized_type],
    // Whether the `{` after a constructor's arguments belongs to them, to a call of the result, or to a body.
    [$._closures_suffix],
    [$._subscript_suffix],
    [$._subscript_suffix, $._arguments_and_closures_suffix],
    [$._arguments_and_closures_suffix, $.constructor_suffix],
    // The `{` in `if #a(x) {` opens a closure passed to the macro, or the body.
    [$._macro_call_suffix],
    [$.tuple_type_item, $._metatype_tuple_type_item],
    [$.tuple_type, $.tuple_expression],
    [
      $._tuple_type_item_identifier,
      $._metatype_tuple_type_item,
      $.tuple_expression,
    ],
    [$._tuple_type_item_identifier, $._metatype_tuple_type_item],
    // In a computed property, when you see an @attribute, it's not yet clear if that's going to be for a
    // locally-declared class or a getter / setter specifier.
    [
      $._local_property_declaration,
      $._local_typealias_declaration,
      $._local_function_declaration,
      $._local_class_declaration,
      $._accessor_attributes,
    ],
    // The `class` modifier is legal in many of the same positions that a class declaration itself would be.
    [$._bodyless_function_declaration, $.property_modifier],
    [$.init_declaration, $.property_modifier],
    // Patterns, man
    [$._no_expr_pattern_already_bound, $._binding_pattern_no_expr],

    // On encountering a closure starting with `{ @Foo ...`, we don't yet know if that attribute applies to the closure
    // type or to a declaration within the closure. What a mess! We just have to hope that if we keep going, only one of
    // those will parse (because there will be an `in` or a `let`).
    [$._lambda_type_declaration, $._attributes],

    // We want `foo() { }` to be treated as one function call, but we _also_ want `if foo() { ... }` to be treated as a
    // full if-statement. This means we have to treat it as a conflict rather than purely a left or right associative
    // construct, and let the parser realize that the second expression won't parse properly with the `{ ... }` as a
    // lambda.
    [$.constructor_suffix],
    // The `{` after a name or a member (`if a == b {`) opens a closure passed to it, or a body.
    [$._unary_expression, $.call_expression],
    [$._postfix_operand, $.call_expression],
    [$._closure_callee, $.call_expression],
    [$._closure_callee, $.call_expression, $._unsafe_name_closure_call],
    [$.call_expression, $._closure_call_callee],
    [$.call_expression, $._primary_expression],

    // `actor` is allowed to be an identifier, even though it is also a locally permitted declaration. If we encounter
    // it, the only way to know what it's meant to be is to keep going.
    [$._modifierless_class_declaration, $.property_modifier],

    // `borrowing` and `consuming` are legal as identifiers, but are also legal modifiers
    [$.parameter_modifiers],

    // These are keywords sometimes, but simple identifiers other times, and it just depends on the rest of their usage.
    [$._contextual_simple_identifier, $._modifierless_class_declaration],
    [$._contextual_simple_identifier, $.property_behavior_modifier],
    [$._contextual_simple_identifier, $._discard_operator],
    [$._contextual_simple_identifier, $.parameter_modifier],
    [$._contextual_simple_identifier, $.type_pack_expansion],
    [$._contextual_simple_identifier, $.visibility_modifier],
    [$._contextual_simple_identifier, $.inheritance_modifier],
    [$._contextual_simple_identifier, $.ownership_modifier],
    // `consume` is a contextual keyword: identifier in most positions, operator in `consume x`.
    // `unsafe {`: a name before a block, or an operator on a closure. The scanner tells every other use apart.
    [$._unsafe_name_before_brace, $._unsafe_operator_before_brace],
  ],
  extras: ($) => [
    $.comment,
    $.multiline_comment,
    /\s+/, // Whitespace
  ],
  // Keywords are told apart from identifiers in a separate, smaller lexer. Without this, every prefix of every keyword
  // is a state in the main lexer with its own copy of the Unicode identifier ranges, and V8 runs out of memory
  // optimizing the Wasm build of a lexer that large.
  word: ($) => $._word,

  externals: ($) => [
    // Comments and raw strings are parsed in a custom scanner because they require us to carry forward state to
    // maintain symmetry. For instance, parsing a multiline comment requires us to increment a counter whenever we see
    // `/*`, and decrement it whenever we see `*/`. A standard grammar would only be able to exit the comment at the
    // first `*/` (like C does). Similarly, when you start a string with `##"`, you're required to include the same
    // number of `#` symbols to end it.
    $.multiline_comment,
    $.raw_str_part,
    $.raw_str_continuing_indicator,
    $.raw_str_end_part,
    // Because Swift doesn't have explicit semicolons, we also do some whitespace handling in a custom scanner. Line
    // breaks are _sometimes_ meaningful as the end of a statement: try to write `let foo: Foo let bar: Bar`, for
    // instance and the compiler will complain, but add either a newline or a semicolon and it's fine. We borrow the
    // idea from the Kotlin grammar that a newline is sometimes a "semicolon". By including `\n` in both `_semi` and
    // an anonymous `whitespace` extras, we _should_ be able to let the parser decide if a newline is meaningful. If the
    // parser sees something like `foo.bar(1\n)`, it knows that a "semicolon" would not be valid there, so it parses
    // that as whitespace. On the other hand, `let foo: Foo\n let bar: Bar` has a meaningful newline.
    // Unfortunately, we can't simply stop at that. There are some expressions and statements that remain valid if you
    // end them early, but are expected to be parsed across multiple lines. One particular nefarious example is a
    // function declaration, where you might have something like `func foo<A>(args: A) -> Foo throws where A: Hashable`.
    // This would still be a valid declaration even if it ended after the `)`, the `Foo`, or the `throws`, so a grammar
    // that simply interprets a newline as "sometimes a semi" would parse those incorrectly.
    // To solve that case, our custom scanner must do a bit of extra lookahead itself. If we're about to generate a
    // `_semi`, we advance a bit further to see if the next non-whitespace token would be one of these other operators.
    // If so, we ignore the `_semi` and just produce the operator; if not, we produce the `_semi` and let the rest of
    // the grammar sort it out. This isn't perfect, but it works well enough most of the time.
    $._implicit_semi,
    $._explicit_semi,
    // Every one of the below operators will suppress a `_semi` if we encounter it after a newline.
    $._arrow_operator_custom,
    $._dot_custom,
    $._conjunction_operator_custom,
    $._disjunction_operator_custom,
    $._nil_coalescing_operator_custom,
    $._double_optional_custom,
    $._eq_custom,
    $._eq_eq_custom,
    $._plus_then_ws,
    $._minus_then_ws,
    $._bang_custom,
    $._throws_keyword,
    $._rethrows_keyword,
    $.default_keyword,
    $.where_keyword,
    $["else"],
    $.catch_keyword,
    $._as_custom,
    $._as_quest_custom,
    $._as_bang_custom,
    $._async_keyword_custom,
    $._custom_operator,
    $._hash_symbol_custom,
    $._directive_if,
    $._directive_elseif,
    $._directive_else,
    $._directive_endif,
    // An `#if` whose branches hold the cases of a `switch`, rather than statements of the case above it.
    $._directive_if_case,

    // Fake operator that will never get triggered, but follows the sequence of characters for `try!`. Tracked by the
    // custom scanner so that it can avoid triggering `$.bang` for that case.
    $._fake_try_bang,

    // Never produced by the scanner. It is valid only between the quotes of a string literal, which tells the scanner
    // that `/*` there is text rather than the start of a comment.
    $._in_string_literal,

    // Never produced. Valid wherever a word just read may be a declaration modifier, which tells the custom scanner
    // that a declaration keyword on the next line continues that declaration instead of starting a new statement.
    $._modifier_marker,

    // A word such as `get` where it could start an accessor, but does not: `get()` as the first statement of a getter.
    $._accessor_word_as_name,
    // Never produced. Valid where the braces of a property may still hold either accessors or statements.
    $._accessor_marker,

    // Produced, with no width, ahead of a `#if` whose first branch starts with a member (`.padding()`), which applies
    // to the expression that ends there. Otherwise a line break ends the statement.
    $._postfix_if_marker,

    // `unsafe` where it is an operator. Swift decides that from what follows the word, whitespace included: `unsafe (x)`
    // applies the operator to `(x)`, and `unsafe(x)` calls a function of that name. The scanner produces this only for the
    // operator; as a name, `unsafe` is an ordinary keyword token.
    $._unsafe_operator_custom,
    // These words where they are operators: ahead of a name on the same line. Ahead of anything else they are names.
    $._each_operator_custom,
    $._consume_operator_custom,
    $._copy_operator_custom,
    // `await` directly after a prefix operator, where it is always a name.
    $._await_name,
    // `unsafe` ahead of a `{` on the same line: a name in `if unsafe { ... }`, an operator in `let f = unsafe { ... }`.
    $._unsafe_before_brace,
    // Never produced. Valid where `unsafe` is always a name: after the `.` of an implicit member, as in `.unsafe (x)`,
    // and after a prefix operator, as in `-unsafe { }`.
    $._unsafe_name_marker,

    // Never produced. The first is valid after a trailing closure and the second at the end of a condition with a block
    // after it. Where both are, Swift ends the condition if the next line starts with a `.`, so the custom scanner does
    // not continue it there and the braces are the block:
    //   while a { }
    //   .b { }
    $._trailing_closure_marker,
    $._before_block_marker,
    // Never produced. Valid after the brace that ends a statement.
    $._closing_brace_marker,
    // A semicolon between a statement and a closure on the next line, which is not passed to what the statement ends
    // in.
    $._implicit_semi_before_brace,
    // `...` where Swift reads a postfix operator: right after an operand, with whitespace or a closing delimiter after
    // it.
    $._postfix_three_dot_custom,
    // Any other operator in that place, which the program has declared: `a+++`, `a+++.b`.
    $._postfix_operator_custom,
    // Never produced. Marks the start of a pattern for the scanner, and ends the rules that must not match, which only
    // keep the parser from reading the same words another way.
    $._never,
    // Valid after what a closure on the next line is never passed to, such as a literal or a cast. Never produced.
    $._not_callable_marker,
    // An empty token between generic arguments and what ends the value they belong to, such as a `)`.
    $._generic_arguments_end,
    // An empty token where a block may begin, if the line ends right after the `{`.
    $._line_end_brace_marker,
    // The `?` of `a/* b */? c : d`, which would otherwise be read as directly after the `a`.
    $._quest_after_comment,
    // Produced, with no width, ahead of a brace that opens the observers of a property.
    $._observers_marker,
    // The `<` of generic arguments that a `(`, `[` or member follows directly. As in Swift, it can be nothing else
    // there.
    $._generic_arguments_start,
    // Never produced. Valid after the name in `.a`, where a `<` never opens generic arguments.
    $._operator_marker,
    // Never produced. Valid where Swift allows no generic arguments, so that a `<` is `_less_than`: after `a.0`,
    // `a.self` and `$0`. Ahead of a name instead, it marks what follows `consume` and `copy`.
    $._not_generic_marker,
    $._less_than,
    // Never produced. Valid after the name in `#a`, where a `<` is `_less_than` if an operator directly follows the
    // `>`: the `>` is part of that operator, as Swift has it.
    $._macro_name_marker,
    // Produced, with no width, ahead of an operator that begins a line and has a comment directly after it (`a` NEWLINE
    // `!/* b */c`). The operator is an infix one, which the scanner can tell only after reading past its end.
    $._infix_operator_marker,
    // Directly after `consume` or `copy`, words that begin another expression elsewhere are names, as in `copy if`.
    $._reserved_name,
    // A regex literal delimited by two or more `#`, which the scanner reads whole in order to match their number.
    $._multi_hash_regex_literal,

    // An `#if` whose branches hold only attributes, which belong to the declaration below it.
    $._directive_if_attributes,
    // One whose branches hold nothing.
    $._directive_if_empty,
    // One that opens the braces of a property and holds `get { ... }` or the like, but as a call with a trailing
    // closure: other statements follow it.
    $._directive_if_statements,
    // Never produced. Valid ahead of the first case of a `switch`, where an `#if` need not hold cases.
    $._switch_start_marker,
    // Never produced. Valid after an `#if` block or a directive that opens the braces of a property.
    $._after_directive_marker,
    // The directives of an `#if` whose branches do not each close the brackets that they open.
    $._flat_directive_if,
    $._flat_directive_elseif,
    $._flat_directive_else,
    $._flat_directive_endif,
  ],
  inline: ($) => [$._locally_permitted_modifiers, $._condition_operator],
  rules: {
    ////////////////////////////////
    // File Structure
    ////////////////////////////////
    source_file: ($) =>
      seq(
        optional($.shebang_line),
        optional(
          seq(
            $._top_level_statement,
            next_statements($, $._top_level_statement),
            optional($._semi)
          )
        )
      ),
    _semi: ($) => choice($._implicit_semi, $._explicit_semi),
    shebang_line: ($) => seq($._hash_symbol, "!", /[^\r\n]*/),
    ////////////////////////////////
    // Lexical Structure - https://docs.swift.org/swift-book/ReferenceManual/LexicalStructure.html
    ////////////////////////////////
    comment: ($) => token(prec(PRECS.comment, seq("//", /.*/))),
    // Identifiers
    _word: ($) => LEXICAL_IDENTIFIER,
    simple_identifier: ($) =>
      choice(
        $._type_name,
        seq(/\$[0-9]+/, optional($._not_generic_marker)),
        new RegExp(RESERVED_WORDS.join("|")),
        $._accessor_word_as_name
      ),
    _type_name: ($) =>
      choice(
        $._word,
        /`[^\r\n`]+`/,
        token(seq("$", LEXICAL_IDENTIFIER)),
        alias($._await_name, "await"),
        $._reserved_name,
        $._contextual_simple_identifier
      ),
    // Keywords that were added after they were already legal as identifiers. `tree-sitter` will prefer exact matches
    // when parsing so unless we explicitly say that these are legal, the parser will interpret them as their keyword.
    _contextual_simple_identifier: ($) =>
      choice(
        "actor",
        "async",
        "consume",
        "copy",
        "discard",
        "each",
        "lazy",
        "open",
        "repeat",
        "package",
        "unsafe",
        // Declaration modifiers that are not reserved words
        "convenience",
        "distributed",
        "dynamic",
        "final",
        "indirect",
        "infix",
        "mutating",
        "nonisolated",
        "nonmutating",
        "optional",
        "override",
        "postfix",
        "prefix",
        "required",
        "unowned",
        "weak",
        // Accessors
        "borrow",
        "mutate",
        "yielding",
        "_read",
        $._parameter_ownership_modifier
      ),
    identifier: ($) => sep1($.simple_identifier, $._dot),
    // Literals
    _basic_literal: ($) =>
      choice(
        $.integer_literal,
        $.hex_literal,
        $.oct_literal,
        $.bin_literal,
        $.real_literal,
        $.boolean_literal,
        $._string_literal,
        $.regex_literal,
        $.nil_literal
      ),
    real_literal: ($) =>
      token(
        choice(
          seq(DEC_DIGITS, REAL_EXPONENT),
          seq(optional(DEC_DIGITS), ".", DEC_DIGITS, optional(REAL_EXPONENT)),
          seq(
            "0x",
            HEX_DIGITS,
            optional(seq(".", HEX_DIGITS)),
            HEX_REAL_EXPONENT
          )
        )
      ),
    integer_literal: ($) => token(seq(optional(/[1-9]/), DEC_DIGITS)),
    hex_literal: ($) => token(seq("0", /[xX]/, HEX_DIGITS)),
    oct_literal: ($) => token(seq("0", /[oO]/, OCT_DIGITS)),
    bin_literal: ($) => token(seq("0", /[bB]/, BIN_DIGITS)),
    boolean_literal: ($) => choice("true", "false"),
    nil_literal: ($) => "nil",
    // String literals
    _string_literal: ($) =>
      choice(
        $.line_string_literal,
        $.multi_line_string_literal,
        $.raw_string_literal
      ),
    line_string_literal: ($) =>
      seq(
        '"',
        repeat(
          choice(
            field("text", $._line_string_content),
            $._interpolation,
            $._in_string_literal
          )
        ),
        token.immediate(prec(-1, '"'))
      ),
    // Every token up to the closing quote is immediate, so that no line break is skipped as whitespace: a
    // single-line string ends on the line it starts on.
    _line_string_content: ($) =>
      choice(
        $.line_str_text,
        alias($._line_str_escaped_char, $.str_escaped_char)
      ),
    _line_str_escaped_char: ($) =>
      token.immediate(/\\([0\\tnr"']|u\{[0-9a-fA-F]+\})/),
    line_str_text: ($) => token.immediate(/[^\\"\r\n]+/),
    str_escaped_char: ($) =>
      choice($._escaped_identifier, $._uni_character_literal),
    _uni_character_literal: ($) => seq("\\", "u", /\{[0-9a-fA-F]+\}/),
    multi_line_string_literal: ($) =>
      seq(
        '"""',
        repeat(
          choice(
            field("text", $._multi_line_string_content),
            $._interpolation,
            $._in_string_literal
          )
        ),
        '"""'
      ),
    raw_string_literal: ($) =>
      seq(
        repeat(
          seq(
            field("text", $.raw_str_part),
            field("interpolation", $.raw_str_interpolation),
            optional($.raw_str_continuing_indicator)
          )
        ),
        field("text", $.raw_str_end_part)
      ),
    raw_str_interpolation: ($) =>
      seq($.raw_str_interpolation_start, $._interpolation_contents, ")"),
    raw_str_interpolation_start: ($) => /\\#*\(/,
    _multi_line_string_content: ($) =>
      choice(
        $.multi_line_str_text,
        $.str_escaped_char,
        // A line continuation may have trailing whitespace after its backslash.
        alias($._spaced_line_continuation, $.str_escaped_char),
        '"'
      ),
    // Immediate so that a single-line string cannot continue onto the next line. Multiline strings share the token:
    // queries on older tree-sitter versions cannot match two different tokens that are both named `\(`.
    _interpolation: ($) =>
      seq(alias(token.immediate("\\("), "\\("), $._interpolation_contents, ")"),
    _interpolation_contents: ($) =>
      sep1Opt(
        field(
          "interpolation",
          alias($.value_argument, $.interpolated_expression)
        ),
        ","
      ),
    _spaced_line_continuation: ($) => /\\[ \t]+\r?\n/,
    _escaped_identifier: ($) => /\\([0\\tnr"']|\r?\n)/,
    multi_line_str_text: ($) => /[^\\"]+/,
    // Based on https://gitlab.com/woolsweater/tree-sitter-swifter/-/blob/3d47c85bd47ce54cdf2023a9c0e01eb90adfcc1d/grammar.js#L1019
    // But required modifications to hit all of the cases in SE-354
    regex_literal: ($) =>
      choice(
        $._extended_regex_literal,
        $._multiline_regex_literal,
        $._oneline_regex_literal,
        $._multi_hash_regex_literal
      ),

    _extended_regex_literal: ($) =>
      // The body cannot contain `/#`, so the literal ends at the first one. An escape is a single unit, and a run of
      // slashes belongs to the body unless a `#` follows it.
      seq(
        $._hash_symbol,
        /\/([^\/\\\n]|\\[^\n]|\/+[^\/#\\\n]|\/+\\[^\n])+\/+#/
      ),

    _multiline_regex_literal: ($) =>
      // The closing `/#` may be indented, as it is in practice.
      seq($._hash_symbol, /\/\r?\n/, /(\/[^#]|[^/])*?\n[ \t]*\/#/),

    _oneline_regex_literal: ($) =>
      token(
        prec(
          PRECS.regex,
          seq(
            "/",
            // An escaped character (e.g. `\/`) is part of the body.
            token.immediate(
              /([^ \t\n/\\]|\\[^\n])(([^/\n\\]|\\[^\n])*([^ \t\n/\\]|\\[^\n]))?/
            ),
            token.immediate("/")
          )
        )
      ),
    ////////////////////////////////
    // Types - https://docs.swift.org/swift-book/ReferenceManual/Types.html
    ////////////////////////////////
    type_annotation: ($) =>
      seq(":", field("type", $._possibly_implicitly_unwrapped_type)),
    _possibly_implicitly_unwrapped_type: ($) =>
      // Where the type may also be a value, as in `{ (a: A<T>!) in }`, the scanner reads the `!`.
      seq(
        $._type,
        optional(choice(token.immediate("!"), alias($._bang_custom, "!")))
      ),
    _type: ($) =>
      prec.right(
        PRECS.ty,
        seq(optional($.type_modifiers), field("name", $._unannotated_type))
      ),
    _unannotated_type: ($) =>
      prec.right(
        PRECS.ty,
        choice(
          $.user_type,
          $.tuple_type,
          $.function_type,
          $.array_type,
          $.dictionary_type,
          $.optional_type,
          $.metatype,
          $.bracket_qualified_type,
          $.opaque_type,
          $.existential_type,
          $.protocol_composition_type,
          $.type_parameter_pack,
          $.type_pack_expansion,
          $.suppressed_constraint,
          $._value_keyword
        )
      ),
    // These would otherwise be read as names here, and `a.b < self > (c)` as a call with a generic argument. Like
    // `_cast_user_type` this never matches, so only the reading as a value is left.
    _value_keyword: ($) =>
      seq(
        choice("self", $.super_expression, $.nil_literal, "true", "false"),
        $._never
      ),
    // The grammar just calls this whole thing a `type-identifier` but that's a bit confusing.
    user_type: ($) =>
      choice(
        seq(optional($._user_type_prefix), $._simple_user_type),
        seq($._user_type_prefix, self_type($))
      ),
    _user_type_prefix: ($) =>
      choice(
        seq(optional($._user_type_prefix), $._simple_user_type, $._dot),
        seq($._user_type_prefix, self_type($), $._dot)
      ),
    _simple_user_type: ($) =>
      choice(
        seq(
          optional($.module_selector),
          choice(alias($._type_name, $.type_identifier), $._generic_type_name)
        ),
        // A pattern such as `$0.b` names a type. It takes no generic arguments.
        seq(
          alias(/\$[0-9]+/, $.type_identifier),
          optional($._not_generic_marker)
        )
      ),
    // The `Module::` that says which module's declaration a name refers to. Written without spaces it is one token,
    // which is longer than, and so preferred to, the statement label `Module:`.
    module_selector: ($) =>
      choice(token(seq(LEXICAL_IDENTIFIER, "::")), seq($._type_name, "::")),
    // A name in an expression, together with its module selector.
    scoped_identifier: ($) =>
      seq($.module_selector, field("name", $.simple_identifier)),
    // The dynamic precedence prefers generic arguments over comparisons: `Box<Int> { }` is not `Box < Int > { }`.
    _generic_type_name: ($) =>
      prec.dynamic(
        4,
        seq(alias($._type_name, $.type_identifier), $.type_arguments)
      ),
    // A type name that ends in generic arguments, where a type without them would read as an
    // ordinary expression: `Set<Int>?.none`, `Box<Int>[0]`.
    _specialized_type: ($) =>
      seq(
        optional($._user_type_prefix),
        optional($.module_selector),
        $._generic_type_name
      ),
    // Any other type name.
    _unspecialized_type: ($) =>
      seq(
        optional($._user_type_prefix),
        optional($.module_selector),
        alias($._type_name, $.type_identifier)
      ),
    // An optional generic type (`Set<Int>?.none`), shaped like the optional chain `Int?.none`.
    _optional_specialized_type: ($) =>
      seq(
        alias($._specialized_type, $.user_type),
        alias($._immediate_quest, "?")
      ),
    // `[() -> A]()`, `[A<B>?]()` and `[(A, () -> B)]()` create a collection. They are no literals with an operator in
    // them, though `[A]()` and `[A?]()` do read as calls of a literal.
    _weighted_type: ($) => choice($._type, value_unlike_type($)),
    _optional_generic_type: ($) =>
      seq(
        field("wrapped", alias($._specialized_type, $.user_type)),
        alias($._immediate_quest, "?")
      ),
    tuple_type: ($) =>
      choice(
        // As tightly as the value `()`, so that the parser follows both.
        prec(PRECS.tuple, seq("(", ")")),
        seq("(", sep1Opt(field("element", $.tuple_type_item), ","), ")"),
        alias($._parenthesized_type, $.tuple_type_item)
      ),
    tuple_type_item: ($) =>
      prec(
        PRECS.expr,
        seq(
          optional($._tuple_type_item_identifier),
          optional($.parameter_modifiers),
          field("type", choice($._type, value_unlike_type($)))
        )
      ),
    _tuple_type_item_identifier: ($) =>
      prec(
        PRECS.expr,
        seq(
          optional($.wildcard_pattern),
          field("name", $.simple_identifier),
          ":"
        )
      ),
    function_type: ($) =>
      seq(
        $._function_type_head,
        optional($.parameter_modifiers),
        field("return_type", $._type)
      ),
    _function_type_head: ($) =>
      seq(
        field(
          "params",
          choice(
            $.tuple_type,
            // Swift 2 and earlier allow a lone parameter type without
            // parentheses (`T -> U`). The penalty keeps a parenthesized list
            // as the parameters wherever both readings exist.
            prec.dynamic(
              -1,
              choice(
                $.user_type,
                $.optional_type,
                $.array_type,
                $.dictionary_type,
                $.bracket_qualified_type,
                $.metatype
              )
            )
          )
        ),
        optional(choice($._async_keyword, $._async_modifier)),
        optional(choice($.throws_clause, $.throws)),
        $._arrow_operator
      ),
    array_type: ($) =>
      choice(
        seq("[", field("element", $._weighted_type), "]"),
        seq(
          "[",
          field("count", choice($.integer_literal, $.simple_identifier)),
          "of",
          field("element", $._type),
          "]"
        )
      ),
    dictionary_type: ($) =>
      seq(
        "[",
        field("key", $._weighted_type),
        ":",
        field("value", $._weighted_type),
        "]"
      ),
    optional_type: ($) =>
      prec.left(
        seq(
          field(
            "wrapped",
            choice(
              $.user_type,
              $.tuple_type,
              $.array_type,
              $.dictionary_type,
              $.bracket_qualified_type
            )
          ),
          repeat1(
            choice(
              alias($._immediate_quest, "?"),
              // The scanner keeps an immediate `??` type suffix distinct from a
              // nil-coalescing operator that follows whitespace.
              alias($._double_optional, "??")
            )
          )
        )
      ),
    metatype: ($) => seq($._unannotated_type, ".", choice("Type", "Protocol")),
    // `[Element].Index` and `[Key: Value].Index` are equivalent to
    // `Array<Element>.Index` and `Dictionary<Key, Value>.Index`. The grammar
    // already models `Array<T>.Index` via `user_type` (nested identifiers via
    // `_dot`), but the bracket-literal form needs its own rule. Narrow the
    // left-hand side to just the two bracket forms to avoid conflicts with
    // tuple types, parameter packs, and other constructs.
    bracket_qualified_type: ($) =>
      prec.left(
        PRECS.ty,
        seq(
          choice($.array_type, $.dictionary_type),
          repeat1(seq(".", alias($._type_name, $.type_identifier)))
        )
      ),
    _quest: ($) => choice("?", alias($._quest_after_comment, "?")),
    _immediate_quest: ($) => token.immediate("?"),
    opaque_type: ($) => prec.right(seq("some", $._unannotated_type)),
    existential_type: ($) => prec.right(seq("any", $._unannotated_type)),
    type_parameter_pack: ($) =>
      prec.left(seq($._each_operator, $._unannotated_type)),
    type_pack_expansion: ($) => prec.left(seq("repeat", $._unannotated_type)),
    protocol_composition_type: ($) =>
      prec.left(
        seq(
          $._unannotated_type,
          repeat1(seq("&", prec.right($._unannotated_type)))
        )
      ),
    // The dynamic precedence leaves `[a: ~b]` to the reading as a dictionary of values.
    suppressed_constraint: ($) =>
      prec.right(
        seq(
          prec.dynamic(-20, "~"),
          field(
            "suppressed",
            choice(alias($._type_name, $.type_identifier), $.tuple_type)
          )
        )
      ),
    ////////////////////////////////
    // Expressions - https://docs.swift.org/swift-book/ReferenceManual/Expressions.html
    ////////////////////////////////
    _expression: ($) =>
      prec(
        PRECS.expr,
        choice(
          $._closure_callee,
          $._unary_expression,
          $._binary_expression,
          $.ternary_expression,
          $.try_expression,
          $.await_expression,
          $.unsafe_expression,
          $.value_parameter_pack,
          $.value_pack_expansion,
          $.assignment
        )
      ),
    // What a trailing closure may follow, besides the callees that `call_expression` lists. In `a = b { }`
    // and `try b { }` it belongs to `b`.
    _closure_callee: ($) =>
      prec(
        PRECS.expr,
        choice(expression_name($), $._postfix_operand, $._primary_expression)
      ),
    _optional_chain: ($) =>
      prec(
        PRECS.navigation,
        seq($._expression, alias($._immediate_quest, "?"))
      ),
    // Unary expressions
    _unary_expression: ($) =>
      choice(
        $.call_expression,
        $.macro_invocation,
        $.constructor_expression,
        alias($._operator_prefix_expression, $.prefix_expression),
        $.as_expression,
        alias($._arrow_expression, $.infix_expression),
        $.open_start_range_expression
      ),
    _postfix_operand: ($) =>
      choice(
        $.postfix_expression,
        $.navigation_expression,
        $._key_path_value,
        alias($._final_specialized_member, $.navigation_expression),
        $._final_specialized_type,
        $._optional_specialized_member,
        alias($._forced_specialized_value, $.postfix_expression),
        $._optional_specialized_type,
        // Optional chaining (`a?.b`) binds as tightly as the navigation it starts.
        $._optional_chain,
        $.prefix_expression,
        $.selector_expression,
        $.open_end_range_expression,
        $.postfix_if_config_expression
      ),
    // `A<T>!` or `f().a<T>!`. As with a `?`, the angle brackets hold generic arguments there.
    _forced_specialized_value: ($) =>
      seq(
        field(
          "target",
          choice(
            alias($._specialized_type, $.user_type),
            alias($._specialized_member, $.navigation_expression)
          )
        ),
        field("operation", $.bang)
      ),
    postfix_expression: ($) =>
      prec.left(
        PRECS.postfix_operations,
        choice(
          seq(
            field("target", $._expression),
            field("operation", $._postfix_unary_operator)
          )
        )
      ),
    constructor_expression: ($) =>
      prec(
        PRECS.call,
        choice(
          // The dynamic precedence leaves `[a](b) { }` to the reading as a call of an array.
          prec.dynamic(
            -1,
            constructor_of(
              choice($.array_type, $.dictionary_type),
              choice(
                $.constructor_suffix,
                // Never matches. It keeps the marker valid here, so that in `var a = [b] { didSet { } }` the braces are
                // not an argument.
                seq($._observers_marker, $._never)
              )
            )
          ),
          // Without generic arguments, `a.b(x)` is a call. The dynamic precedence is made up for in
          // `_generic_type_name`. That of the first is low enough for a call whose closure begins with a
          // `_line_end_brace_marker`.
          constructor_of(
            choice(
              prec.dynamic(-40, alias($._unspecialized_type, $.user_type)),
              prec.dynamic(-3, alias($._specialized_type, $.user_type))
            ),
            $.constructor_suffix
          ),
          constructor_of(
            alias($._specialized_type, $.user_type),
            closures_like_observers($, $.constructor_suffix)
          ),
          // `A<B>[0]`: only a type with generic arguments, since any other name before a `[` is
          // subscripted as a value.
          constructor_of(
            alias($._specialized_type, $.user_type),
            alias($._subscript_suffix, $.constructor_suffix)
          )
        )
      ),
    _subscript_suffix: ($) =>
      suffix_with_closures(
        $,
        alias($._subscript_value_arguments, $.value_arguments)
      ),
    _subscript_value_arguments: ($) =>
      seq("[", optional(sep1Opt($.value_argument, ",")), "]"),
    _parenthesized_type: ($) =>
      seq(
        "(",
        field(
          "element",
          choice($.opaque_type, $.existential_type, $.dictionary_type)
        ),
        ")"
      ),
    navigation_expression: ($) =>
      prec.left(
        PRECS.navigation,
        choice(
          member_of(
            choice(
              $._navigable_type_expression,
              alias($._specialized_member, $.navigation_expression),
              $._expression
            ),
            $.navigation_suffix
          ),
          // A type has no member `0`.
          member_of(
            choice(
              // `[a].b` is also a member of a literal.
              prec.dynamic(1, $._navigable_collection_type),
              alias($._dotted_specialized_type, $.user_type),
              $._parenthesized_type,
              prec.dynamic(-1, alias($._metatype_tuple_type, $.tuple_type))
            ),
            member_name($)
          )
        )
      ),
    // A key path's suffixes. Closures alone are left to `call_expression`, as one on the next line begins another
    // statement.
    ...postfix_chain("_key_path_value", ($) => [$.key_path_expression], {
      takes_closures: false,
    }),
    _key_path_value_call: ($) => {
      const call_suffix = seq(
        alias($._call_suffix_arguments, $.call_suffix),
        optional($._not_callable_marker)
      );
      return prec.dynamic(
        DYNAMIC_PRECS.call,
        choice(
          prec(PRECS.navigation, seq($._key_path_value, call_suffix)),
          prec(
            PRECS.navigation,
            seq(
              $._key_path_value,
              alias($._call_suffix_arguments_and_closures, $.call_suffix)
            )
          ),
          seq(
            alias($._key_path_value_member, $.navigation_expression),
            $.type_arguments,
            // The second never matches. The marker tells the scanner that a closure on the next line is not an
            // argument.
            choice(call_suffix, seq($._not_callable_marker, $._never))
          )
        )
      );
    },
    // `f().b<C>` ahead of another member. Where a name comes first, as in `a.b<C>`, this is a `user_type`.
    _specialized_member: ($) =>
      prec.dynamic(4, seq(field("target", member($)), $.type_arguments)),
    _optional_specialized_member: ($) =>
      seq(
        alias($._specialized_member, $.navigation_expression),
        alias($._immediate_quest, "?")
      ),
    // The same as a whole value. In `f().b<C> == d`, as in Swift, the angle brackets are operators.
    _final_specialized_member: ($) =>
      seq(
        field("target", member($)),
        $.type_arguments,
        $._generic_arguments_end,
        optional($._not_callable_marker)
      ),
    _final_specialized_type: ($) =>
      prec.dynamic(
        -8, // `(A<T>, B).self` is a tuple type.
        seq(alias($._specialized_type, $.user_type), $._generic_arguments_end)
      ),
    // A `#if` whose branches hold members of the expression above it. As in Swift's own syntax tree, each branch is an
    // expression with its base left out, so it reads as an implicit member (`.padding()`), and what follows the
    // `#endif` applies to the whole.
    postfix_if_config_expression: ($) =>
      prec.left(
        PRECS.postfix_if,
        seq(
          field("target", $._expression),
          $._postfix_if_marker,
          alias($._if_directive, $.directive),
          $._postfix_if_branches
        )
      ),
    _postfix_if_branches: ($) =>
      seq(
        optional($._postfix_if_member),
        repeat(
          seq(
            alias($._else_directive, $.directive),
            optional($._postfix_if_member)
          )
        ),
        alias($._endif_directive, $.directive)
      ),
    // Swift allows only members and their suffixes here. Going through `_expression` instead would give every kind of
    // expression its own set of parser states for use inside a branch.
    ...postfix_chain("_postfix_if_member", ($) => [
      alias($._postfix_if_implicit_member, $.prefix_expression),
      alias($._postfix_if_nested, $.postfix_if_config_expression),
    ]),
    _postfix_if_member_call: ($) =>
      seq(
        $._postfix_if_member,
        optional($.type_arguments),
        choice($.call_suffix, closures_only_suffix($))
      ),
    _postfix_if_implicit_member: ($) =>
      seq(
        field("operation", $._implicit_member_dot),
        field("target", choice($.simple_identifier, $.integer_literal))
      ),
    // A `#if` that opens a branch has no target of its own.
    _postfix_if_nested: ($) =>
      seq(
        choice(
          seq(
            field("target", $._postfix_if_member),
            $._postfix_if_marker,
            alias($._if_directive, $.directive)
          ),
          alias($._if_directive, $.directive)
        ),
        $._postfix_if_branches
      ),
    _if_directive: ($) =>
      seq(
        alias($._directive_if, "#if"),
        field("condition", $._compilation_condition)
      ),
    _attribute_if_directive: ($) =>
      seq(
        alias($._directive_if_attributes, "#if"),
        field("condition", $._compilation_condition)
      ),
    _empty_if_directive: ($) =>
      seq(
        alias($._directive_if_empty, "#if"),
        field("condition", $._compilation_condition)
      ),
    _statement_if_directive: ($) =>
      seq(
        alias($._directive_if_statements, "#if"),
        field("condition", $._compilation_condition)
      ),
    _switch_if_directive: ($) =>
      seq(
        alias($._directive_if_case, "#if"),
        field("condition", $._compilation_condition)
      ),
    _else_directive: ($) =>
      choice(
        seq(
          alias($._directive_elseif, "#elseif"),
          field("condition", $._compilation_condition)
        ),
        alias($._directive_else, "#else")
      ),
    _endif_directive: ($) => alias($._directive_endif, "#endif"),
    // A directive that is not part of an `if_config_block`. Where a branch opens a brace that it does not close, or
    // closes one from before it, as compilers accept in a branch that they skip (`#if swift(<5)`), it holds no whole
    // statements or members to group. Such directives are statements or members themselves.
    _flat_directive: ($) =>
      choice(
        seq(
          choice(
            alias($._flat_directive_if, "#if"),
            alias($._flat_directive_elseif, "#elseif")
          ),
          field("condition", $._compilation_condition)
        ),
        alias($._flat_directive_else, "#else"),
        alias($._flat_directive_endif, "#endif")
      ),
    _metatype_tuple_type: ($) =>
      seq(
        "(",
        field("element", alias($._metatype_tuple_type_item, $.tuple_type_item)),
        ",",
        sep1Opt(
          field(
            "element",
            alias($._metatype_tuple_type_item, $.tuple_type_item)
          ),
          ","
        ),
        ")"
      ),
    _metatype_tuple_type_item: ($) =>
      prec(
        PRECS.expr,
        seq(
          optional(seq(field("name", $.simple_identifier), ":")),
          field("type", choice($._type, value_unlike_type($)))
        )
      ),
    _navigable_type_expression: ($) =>
      alias($._navigable_generic_type, $.user_type),
    _navigable_generic_type: ($) =>
      seq(optional($.module_selector), $._generic_type_name),
    _navigable_collection_type: ($) => choice($.array_type, $.dictionary_type),
    ...operator_rules(($) => $._expression, ["open_start_range_expression"]),
    _range_operator: ($) =>
      choice($._open_ended_range_operator, $._three_dot_operator),
    open_end_range_expression: ($) =>
      prec.right(
        PRECS.postfix_operations,
        seq(field("start", $._expression), $._postfix_three_dot)
      ),
    prefix_expression: ($) =>
      prec(
        PRECS.implicit_member,
        seq(
          field("operation", $._implicit_member_dot),
          field(
            "target",
            choice(
              seq(implicit_member_name($), optional($._operator_marker)),
              implicit_member_value($),
              $.integer_literal,
              alias(choice("async", "if", "switch"), $._expression),
              alias($._implicit_member_generic_call, $.call_expression),
              alias($._implicit_member_final_member, $.navigation_expression),
              alias($._implicit_member_final_type, $.user_type),
              prec.dynamic(
                -3,
                alias(
                  $._implicit_member_dotted_constructor,
                  $.constructor_expression
                )
              ),
              alias($._implicit_member_constructor, $.constructor_expression),
              alias($._implicit_member_navigation, $.navigation_expression)
            )
          )
        )
      ),
    // `.a.b` is one implicit member.
    _implicit_member_chain: ($) =>
      prec.left(
        PRECS.navigation,
        member_of(
          choice(
            implicit_member_name($),
            alias($._dotted_specialized_type, $.user_type)
          ),
          member_name($)
        )
      ),
    _implicit_member_optional: ($) =>
      prec(
        PRECS.navigation,
        seq(
          choice(
            implicit_member_name($),
            implicit_member_value($),
            alias($._implicit_member_specialized, $.navigation_expression),
            alias($._dotted_specialized_type, $.user_type)
          ),
          alias($._immediate_quest, "?")
        )
      ),
    // `.a.0` or `.a?.b`, a value, so `.a.0.b<T>(1)` passes generic arguments to a method and names no type.
    _implicit_member_value_chain: ($) =>
      prec.left(
        PRECS.navigation,
        choice(
          member_of(
            choice(
              implicit_member_name($),
              alias($._dotted_specialized_type, $.user_type)
            ),
            tuple_index($)
          ),
          member_of(
            choice(
              implicit_member_value($),
              alias($._implicit_member_specialized, $.navigation_expression)
            ),
            choice(member_name($), tuple_index($))
          )
        )
      ),
    _implicit_member_generic_call: ($) =>
      prec.dynamic(
        2,
        prec(
          PRECS.implicit_member,
          seq(
            alias($._implicit_member_value_chain, $.navigation_expression),
            $.type_arguments,
            choice($.call_suffix, closures_only_suffix($))
          )
        )
      ),
    // `.a.0.b<T>` in `.a.0.b<T>.c`
    _implicit_member_specialized: ($) =>
      prec(PRECS.implicit_member, specialized_implicit_member($)),
    // `.a.b<T>` with nothing after it
    _implicit_member_final_member: ($) =>
      prec(
        PRECS.implicit_member,
        seq(specialized_implicit_member($), $._generic_arguments_end)
      ),
    _implicit_member_final_type: ($) =>
      seq($._user_type_prefix, $._generic_type_name, $._generic_arguments_end),
    // `.a.b<T>(1)`. Unlike directly after the first name, generic arguments are allowed here.
    _implicit_member_dotted_constructor: ($) =>
      constructor_of(
        alias($._dotted_specialized_type, $.user_type),
        choice(
          $.constructor_suffix,
          alias($._subscript_suffix, $.constructor_suffix)
        )
      ),
    _dotted_specialized_type: ($) =>
      seq($._user_type_prefix, $._generic_type_name),
    // Swift has no generic arguments directly after a leading-dot name: in `.a<T>(1)` the `<` and `>` are operators.
    // The dynamic precedence leaves this reading for what does not parse as operators, such as `.a<() -> T>()`.
    _implicit_member_constructor: ($) =>
      prec.dynamic(
        -30,
        constructor_of(
          alias($._generic_type_name, $.user_type),
          alias($._closures_suffix, $.constructor_suffix)
        )
      ),
    // Closures after arguments. Swift has no second closure after `A<T> { }`, so only these take one.
    _arguments_and_closures_suffix: ($) =>
      prec.dynamic(
        3,
        prec(
          PRECS.call_suffix,
          seq(
            choice(
              alias($._constructor_value_arguments, $.value_arguments),
              alias($._subscript_value_arguments, $.value_arguments)
            ),
            $._fn_call_lambda_arguments
          )
        )
      ),
    // A `constructor_suffix` for the constructors that rank below other readings. In `.a<any P>(1) { }` the closure
    // belongs to the suffix, not to a call of `.a<any P>(1)`.
    _closures_suffix: ($) =>
      choice(
        suffix_with_closures(
          $,
          choice(
            alias($._constructor_value_arguments, $.value_arguments),
            alias($._subscript_value_arguments, $.value_arguments)
          )
        ),
        prec.dynamic(3, $._fn_call_lambda_arguments)
      ),
    // `.a<any P>.b`, ranked like `_implicit_member_constructor`.
    _implicit_member_navigation: ($) =>
      prec.dynamic(
        -20,
        prec(
          PRECS.navigation,
          member_of(
            alias($._generic_type_name, $.user_type),
            $.navigation_suffix
          )
        )
      ),
    // `!x`, `-x`, `&x`: a `prefix_expression` too, but a rule of its own so that `try`, `await`,
    // `consume` and `unsafe` can prefer it directly (`if try !f(x) { ... }`) without also
    // preferring `try .success` over `try .success(x)`.
    _operator_prefix_expression: ($) =>
      prec.left(
        PRECS.prefix_operations,
        choice(
          operator_prefix($, $._prefix_unary_operator),
          // `a.b<C> & d` joins two types.
          prec.dynamic(-30, operator_prefix($, "&"))
        )
      ),
    // A prefix operator applied directly to a call, for the direct routes above.
    _operator_prefix_call: ($) =>
      prec.left(
        PRECS.expr,
        seq(
          field("operation", $._prefix_unary_operator),
          field("target", $.call_expression)
        )
      ),
    // `(A) -> B`, a function type where an expression goes.
    _arrow_expression: ($) =>
      prec.right(
        PRECS.infix_operations,
        seq(
          field("lhs", $.tuple_expression),
          field("op", alias($._arrow_operator, $.custom_operator)),
          field("rhs", $._expression)
        )
      ),
    as_expression: ($) =>
      cast(
        $,
        PRECS.as,
        "expr",
        choice(
          $._expression,
          prec.dynamic(-20, $.if_statement),
          $.switch_statement
        ),
        $.as_operator
      ),
    _async_before_cast: ($) => alias($._async_name, $.simple_identifier),
    _async_name: ($) => "async",
    // After `as` and `is`, a type name takes a `<` or `.` that follows it: `x as A.B<C>` is never a comparison or a
    // member of the cast value. These rules never match (nothing produces the last token of `_cast_user_type`). The
    // static precedence there keeps the parser from also following those readings, which would multiply over
    // consecutive lines. The others lead to the last type name in `any P<S>`, `P & Q<S>` or `() -> Q<S>`.
    _cast_type: ($) =>
      seq(optional($.type_modifiers), field("name", $._cast_unannotated_type)),
    _cast_unannotated_type: ($) =>
      choice(
        alias($._cast_user_type, $.user_type),
        alias($._cast_opaque_type, $.opaque_type),
        alias($._cast_existential_type, $.existential_type),
        alias($._cast_composition_type, $.protocol_composition_type),
        alias($._cast_function_type, $.function_type)
      ),
    _cast_user_type: ($) =>
      seq(
        optional($._user_type_prefix),
        choice(
          prec(
            1,
            seq(alias($._type_name, $.type_identifier), $.type_arguments)
          ),
          prec(1, seq($._simple_user_type, $._dot))
        ),
        $._never
      ),
    _cast_opaque_type: ($) => seq("some", $._cast_unannotated_type),
    _cast_existential_type: ($) => seq("any", $._cast_unannotated_type),
    _cast_composition_type: ($) =>
      seq($._unannotated_type, "&", $._cast_unannotated_type),
    _cast_function_type: ($) =>
      seq(
        $._function_type_head,
        optional($.parameter_modifiers),
        field("return_type", $._cast_type)
      ),
    selector_expression: ($) =>
      seq(
        $._hash_symbol,
        "selector",
        "(",
        optional(choice("getter:", "setter:")),
        $._expression,
        ")"
      ),
    // Binary expressions
    _binary_expression: ($) =>
      choice(
        $.multiplicative_expression,
        $.additive_expression,
        $.range_expression,
        $.infix_expression,
        $.nil_coalescing_expression,
        $.check_expression,
        $.equality_expression,
        $.comparison_expression,
        $.conjunction_expression,
        $.disjunction_expression,
        $.bitwise_operation
      ),
    ...operator_rules(
      ($) => $._expression,
      [
        "multiplicative_expression",
        "additive_expression",
        "range_expression",
        "infix_expression",
        "nil_coalescing_expression",
      ]
    ),
    check_expression: ($) =>
      cast(
        $,
        PRECS.check,
        "target",
        $._expression,
        field("op", $._is_operator)
      ),
    ...operator_rules(
      ($) => $._expression,
      [
        "comparison_expression",
        "equality_expression",
        "conjunction_expression",
        "disjunction_expression",
        "bitwise_operation",
      ]
    ),
    custom_operator: ($) => $._custom_operator,
    // Suffixes
    navigation_suffix: ($) =>
      seq(
        $._dot,
        optional($.module_selector),
        field(
          "suffix",
          choice(
            $.simple_identifier,
            self_member($),
            seq($.integer_literal, optional($._not_generic_marker))
          )
        )
      ),
    constructor_suffix: ($) =>
      prec(
        PRECS.call_suffix,
        choice(
          alias($._constructor_value_arguments, $.value_arguments),
          prec.dynamic(
            -1,
            seq($._fn_call_lambda_arguments, optional($._not_callable_marker))
          ), // As above
          prec.dynamic(
            2,
            seq(
              alias($._constructor_value_arguments, $.value_arguments),
              $._fn_call_lambda_arguments
            )
          )
        )
      ),
    _constructor_value_arguments: ($) =>
      seq("(", optional(sep1Opt($.value_argument, ",")), ")"),
    _fn_call_lambda_arguments: ($) =>
      choice(
        trailing_closures($),
        // Swift never reads such a brace as a closure where a block may follow. Here it still can be one if nothing
        // else fits.
        prec.dynamic(-20, seq($._line_end_brace_marker, trailing_closures($))),
        prec.dynamic(-40, seq($._observers_marker, trailing_closures($)))
      ),
    type_arguments: ($) =>
      // Where `<` ... `>` reads both as generic arguments and as two comparisons
      // (`MemoryLayout<T>.size`, `AsyncStream<E>.makeStream()`), the generic reading wins, as it
      // does in Swift itself.
      prec.left(
        prec.dynamic(
          1,
          seq(
            choice("<", alias($._generic_arguments_start, "<")),
            sep1Opt($._generic_argument, ","),
            ">"
          )
        )
      ),
    _generic_argument: ($) => choice($._type, $.integer_literal),
    value_arguments: ($) =>
      seq(
        choice(
          seq("(", optional(sep1Opt($.value_argument, ",")), ")"),
          seq("[", optional(sep1Opt($.value_argument, ",")), "]")
        )
      ),
    value_argument_label: ($) =>
      prec.left(
        choice(
          $.simple_identifier,
          // We don't rely on $._contextual_simple_identifier here because
          // these don't usually fall into that category.
          alias("if", $.simple_identifier),
          alias("switch", $.simple_identifier),
          alias("true", $.simple_identifier),
          alias("false", $.simple_identifier),
          alias($.nil_literal, $.simple_identifier),
          alias("self", $.simple_identifier),
          alias($.super_expression, $.simple_identifier)
        )
      ),
    value_argument: ($) =>
      prec.left(
        seq(
          optional($.type_modifiers),
          choice(
            repeat1(
              seq(field("reference_specifier", $.value_argument_label), ":")
            ),
            seq(
              optional(seq(field("name", $.value_argument_label), ":")),
              field(
                "value",
                choice(
                  $._expression,
                  alias($._scoped_operator, $.scoped_identifier)
                )
              )
            )
          )
        )
      ),
    // An operator with a module selector, which only an argument can be: `reduce(0, Swift::+)`.
    _scoped_operator: ($) =>
      seq($.module_selector, field("name", $._referenceable_operator)),
    try_expression: ($) => effect($.try_operator, whole_value($)),
    await_expression: ($) => effect($._await_operator, whole_value($)),
    _await_operator: ($) => alias("await", "await"),
    // The operand is postfix, so that an operator after it applies to the whole `consume` (`consume a == b` is
    // `(consume a) == b`).
    consume_expression: ($) =>
      prec(
        PRECS.consume,
        seq($._consume_operator, field("expr", $._expression))
      ),
    // `consume`, `copy` and `each` are operators only ahead of a name or `self`. Where the word also reads as a name of
    // its own (`copy.x`, `copy { ... }`, `each(x)`), the negative dynamic precedence makes that reading win.
    _consume_operator: ($) =>
      choice(
        seq(
          alias($._consume_operator_custom, "consume"),
          optional($._not_generic_marker)
        ),
        seq(
          alias($._copy_operator_custom, "copy"),
          optional($._not_generic_marker)
        )
      ),
    _member_name_suffix: ($) =>
      seq(
        $._dot,
        optional($.module_selector),
        field("suffix", choice($.simple_identifier, self_member($)))
      ),
    _tuple_index_suffix: ($) =>
      seq(
        $._dot,
        field("suffix", $.integer_literal),
        optional($._not_generic_marker)
      ),
    _call_suffix_arguments: ($) => prec(PRECS.call_suffix, $.value_arguments),
    // `unsafe` marks an expression as containing unsafe constructs, e.g. `unsafe someBuffer[i]`. Composes with `try`
    // and `await` in either order, exactly like a Swift 6.2 strict-memory-safety `unsafe` expression: `try unsafe
    // f()`, `unsafe try f()`, `await unsafe f()`, and `try await unsafe f()` all keep the real callee intact.
    unsafe_expression: ($) =>
      choice(
        effect($._unsafe_operator, whole_value($)),
        prec.right(
          PRECS.unsafe_before_brace,
          seq($._unsafe_operator_before_brace, field("expr", whole_value($)))
        )
      ),
    _unsafe_name_before_brace: ($) => alias($._unsafe_before_brace, "unsafe"),
    _unsafe_operator: ($) => alias($._unsafe_operator_custom, "unsafe"),
    // Outside a condition `unsafe { }` applies the operator to the closure.
    _unsafe_operator_before_brace: ($) =>
      alias($._unsafe_before_brace, "unsafe"),
    ...operator_rules(($) => $._expression, ["ternary_expression"]),
    call_expression: ($) =>
      choice(
        // A call with parenthesised (or subscript) arguments binds tighter than any binary
        // operator: `a && b()` calls `b`, never `a && b`. The `(`/`[` decides that on its
        // own, so this production carries a precedence above every operator.
        ...calls_with($, DYNAMIC_PRECS.call, $.call_suffix),
        // `f(x).b<C> { }`
        prec.dynamic(
          DYNAMIC_PRECS.call,
          seq(
            member($),
            $.type_arguments,
            choice(
              closures_only_suffix($),
              closures_like_observers($, $.call_suffix)
            )
          )
        ),
        // A call made of trailing closures alone. In `a + b { }` the closure goes to `b`; in `if a == b { }` the
        // parser follows that reading too, and drops it when the `if` turns out to have no body.
        prec(
          PRECS.expr,
          choice(
            closures_only_call($, 0, $.simple_identifier),
            closures_only_call(
              $,
              -1,
              alias($._unsafe_name_before_brace, $.simple_identifier)
            )
          )
        ),
        closures_only_call(
          $,
          0,
          $.navigation_expression,
          $.postfix_expression,
          $._key_path_value,
          $.selector_expression,
          $.key_path_string_expression,
          $.playground_literal,
          $.self_expression,
          $.super_expression,
          $.array_literal,
          $.dictionary_literal,
          $._optional_chain,
          $._optional_specialized_type,
          $._optional_specialized_member,
          alias($._forced_specialized_value, $.postfix_expression),
          $.open_end_range_expression,
          $.postfix_if_config_expression,
          $.prefix_expression
        ),
        // Less likely callees: `f(x) { } { }`, `(f) { }`, `{ } { }`, and then any other expression.
        closures_only_call(
          $,
          -2,
          alias($._closure_call_callee, $.call_expression),
          alias($._parenthesized_callee, $.tuple_expression),
          alias($._constructor_callee, $.constructor_expression),
          $.macro_invocation
        ),
        closures_only_call($, -10, $.lambda_literal),
        prec(PRECS.call_any, closures_only_call($, -17, $._closure_callee))
      ),
    _closure_call_callee: ($) =>
      choice(
        ...calls_with(
          $,
          2,
          alias($._call_suffix_arguments_and_closures, $.call_suffix)
        ),
        // `a { } { }`, but not with the second closure on the next line.
        prec(
          PRECS.call_any,
          closures_only_call(
            $,
            -17,
            $._closure_callee,
            alias($._closure_call_callee, $.call_expression),
            alias($._constructor_callee, $.constructor_expression)
          )
        )
      ),
    // `A<T>() { }` in `A<T>() { } { }`, where the second closure is passed to the instance.
    _constructor_callee: ($) =>
      prec(
        PRECS.call,
        constructor_of(
          alias($._specialized_type, $.user_type),
          alias($._arguments_and_closures_suffix, $.constructor_suffix)
        )
      ),
    _parenthesized_callee: ($) =>
      prec.right(PRECS.tuple, seq("(", field("value", $._expression), ")")),
    // Arguments, with closures or without. Closures alone are `closures_only_suffix`.
    call_suffix: ($) =>
      prec(
        PRECS.call_suffix,
        choice(
          $.value_arguments,
          // `try f(x) { }` is also `(try f(x)) { }`, which has two calls to add up. Without this the two readings tie.
          prec.dynamic(1, seq($.value_arguments, $._fn_call_lambda_arguments))
        )
      ),
    _call_suffix_arguments_and_closures: ($) =>
      prec(
        PRECS.call_suffix,
        seq($.value_arguments, $._fn_call_lambda_arguments)
      ),
    // After closures without arguments, a brace on the next line starts a new statement.
    _call_suffix_closures_only: ($) =>
      prec.dynamic(-1, $._fn_call_lambda_arguments),
    // Without the marker for closures. A macro takes the first brace after it even ahead of a block, so that in
    // `if #a { }` NEWLINE `.b { }` the member follows on its closure.
    _macro_call_suffix: ($) =>
      choice(
        suffix_with_closures(
          $,
          alias($._constructor_value_arguments, $.value_arguments)
        ),
        prec.dynamic(-1, $._macro_closures)
      ),
    _macro_closures: ($) =>
      choice(
        labeled_closures($),
        prec.dynamic(-20, seq($._line_end_brace_marker, labeled_closures($)))
      ),
    macro_invocation: ($) =>
      prec.right(
        PRECS.call,
        prec.dynamic(
          DYNAMIC_PRECS.call,
          seq(
            $._hash_symbol,
            optional($.module_selector),
            $.simple_identifier,
            optional(choice($.type_arguments, $._macro_name_marker)),
            // A freestanding macro may take no arguments at all: `#isolation`
            optional(
              choice(
                alias($._macro_call_suffix, $.call_suffix),
                // Without other arguments, Swift passes even `{ didSet { } }` to the macro.
                prec.dynamic(
                  30,
                  seq(
                    $._observers_marker,
                    alias($._macro_call_suffix, $.call_suffix)
                  )
                )
              )
            )
          )
        )
      ),
    _primary_expression: ($) =>
      choice(
        $.tuple_expression,
        seq($._basic_literal, optional($._not_callable_marker)),
        $.lambda_literal,
        seq($.special_literal, optional($._not_callable_marker)),
        $.playground_literal,
        $.array_literal,
        $.dictionary_literal,
        $.self_expression,
        $.super_expression,
        $.consume_expression,
        $.discard_statement,
        $._referenceable_operator,
        $.key_path_string_expression,
        prec.right(
          PRECS.fully_open_range,
          alias($._three_dot_operator, $.fully_open_range)
        )
      ),
    // No closure is passed to `()` or `(a, b)`.
    tuple_expression: ($) =>
      prec.right(
        PRECS.tuple,
        choice(
          seq("(", ")", optional($._not_callable_marker)),
          seq("(", field("value", $._expression), optional(","), ")"),
          seq(
            "(",
            field("name", $.simple_identifier),
            ":",
            field("value", $._expression),
            optional(","),
            ")",
            optional($._not_callable_marker)
          ),
          seq(
            "(",
            tuple_element($),
            repeat1(seq(",", tuple_element($))),
            optional(","),
            ")",
            optional($._not_callable_marker)
          )
        )
      ),
    array_literal: ($) =>
      seq("[", optional(sep1Opt(field("element", $._expression), ",")), "]"),
    dictionary_literal: ($) =>
      seq(
        "[",
        choice(":", sep1Opt($._dictionary_literal_item, ",")),
        optional(","),
        "]"
      ),
    _dictionary_literal_item: ($) =>
      seq(field("key", $._expression), ":", field("value", $._expression)),
    special_literal: ($) =>
      seq(
        $._hash_symbol,
        choice(
          "file",
          "fileID",
          "filePath",
          "line",
          "column",
          "function",
          "dsohandle"
        )
      ),
    playground_literal: ($) =>
      seq(
        $._hash_symbol,
        choice("colorLiteral", "fileLiteral", "imageLiteral"),
        "(",
        sep1Opt(seq($.simple_identifier, ":", $._expression), ","),
        ")"
      ),
    lambda_literal: ($) =>
      prec.left(
        PRECS.lambda,
        seq(
          choice("{", "^{"),
          optional($._lambda_type_declaration),
          optional($.statements),
          "}"
        )
      ),
    _lambda_type_declaration: ($) =>
      seq(
        repeat($.attribute),
        prec(PRECS.expr, optional(field("captures", $.capture_list))),
        optional(field("type", $.lambda_function_type)),
        "in"
      ),
    capture_list: ($) => seq("[", sep1Opt($.capture_list_item, ","), "]"),
    capture_list_item: ($) =>
      choice(
        field("name", $.self_expression),
        prec(
          PRECS.expr,
          seq(
            optional($.ownership_modifier),
            field("name", $.simple_identifier),
            optional(seq($._equal_sign, field("value", whole_value($))))
          )
        )
      ),
    lambda_function_type: ($) =>
      prec(
        PRECS.expr,
        seq(
          choice(
            $.lambda_function_type_parameters,
            seq("(", optional($.lambda_function_type_parameters), ")")
          ),
          optional(choice($._async_keyword, $._async_modifier)),
          optional(choice($.throws_clause, $.throws)),
          optional(
            seq(
              $._arrow_operator,
              optional($.parameter_modifiers),
              field("return_type", $._possibly_implicitly_unwrapped_type)
            )
          )
        )
      ),
    lambda_function_type_parameters: ($) => sep1Opt($.lambda_parameter, ","),
    lambda_parameter: ($) =>
      seq(
        choice(
          $.self_expression,
          prec(PRECS.expr, field("name", $.simple_identifier)),
          prec(
            PRECS.expr,
            seq(
              optional(field("external_name", $.simple_identifier)),
              field("name", choice($.simple_identifier, $.self_expression)),
              ":",
              optional($.parameter_modifiers),
              field("type", $._possibly_implicitly_unwrapped_type)
            )
          )
        )
      ),
    self_expression: ($) => "self",
    super_expression: ($) => "super",
    _closed_block: ($) =>
      prec.right(seq($._block, optional($._closing_brace_marker))),
    if_statement: ($) =>
      prec.right(
        PRECS["if"],
        seq(
          "if",
          condition_list($, before_block($)),
          choice(
            $._closed_block,
            seq($._block, $["else"], choice($._closed_block, $.if_statement))
          )
        )
      ),
    _if_condition_sequence_item: ($) =>
      choice($._if_let_binding, $._condition_value, $.availability_condition),
    _if_let_binding: ($) =>
      choice(
        seq(
          $._direct_or_indirect_binding,
          optional(seq($._equal_sign, whole_value($))),
          optional($.where_clause)
        ),
        seq(
          $._direct_or_indirect_binding,
          $._equal_sign,
          $._condition_operator,
          optional($.where_clause)
        ),
        expression_pattern_binding(
          $,
          choice(whole_value($), $._condition_operator)
        )
      ),
    // What only a condition, a `switch` subject, a `for` collection or a `where` clause may end with: an operator whose
    // operand stops at the `{` of the block. Elsewhere that `{` always opens a trailing closure on the operand.
    //
    // `repeat ... while` ends with the statement and has no `{` to misread, so it takes any expression. In a `guard` condition, too, `unsafe {` is a function's name.
    //
    // The factoring of these rules (a hidden `_condition_value` for a plain condition, the `let`
    // binding as two productions, `_condition_operator` inlined, `repeat` left out)
    // is deliberate. Query analysis in `ts_query_new` never converges for patterns on
    // `dictionary_literal` or `if_statement` and stops at its iteration cap, so its cost is the size of
    // its walk at that point, which swings by orders of magnitude with how these productions are
    // factored, even between factorings that build the same trees: a `choice` with
    // `_condition_operator` in each of the three positions makes compiling some
    // `dictionary_literal` queries ~400x slower. Re-time query compilation after changing them.
    _condition_value: ($) => choice($._expression, $._condition_operator),
    _condition_operator: ($) =>
      choice(
        $._effect_before_block,
        alias($._pack_expansion_before_body, $.value_pack_expansion)
      ),
    ...effect_rules("_before_block", {
      // `if unsafe { 1 }() { }` calls a function named `unsafe`, so the operator reading of `unsafe {` ranks last.
      unsafe_before_brace: {
        precedence: PRECS.effect_before_block,
        dynamic: -20,
      },
      // A call has a route of its own, above those of the plain rules, so that the parser does not follow each of
      // them at the block.
      direct: ($) => [
        prec(1, $.call_expression),
        // Outweighs the reading of `unsafe` as an operator in `try unsafe { } ? a : b`.
        prec.dynamic(3, prec(1, $.ternary_expression)),
        alias($._operator_prefix_call, $.prefix_expression),
      ],
      types: ($) => [
        // `if a<T> { }`: nothing is constructed when the braces are the body.
        alias($._type_before_block, $.user_type),
        alias($._prefix_before_block, $.prefix_expression),
        alias($._implicit_member_before_block, $.prefix_expression),
        alias($._specialized_member, $.navigation_expression),
        alias($._consume_before_block, $.consume_expression),
        alias($._pack_type_before_block, $.value_parameter_pack),
        alias($._ternary_with_unsafe_name, $.ternary_expression),
      ],
    }),
    // In `if a ? unsafe { 1 }.b : c { }` too, `unsafe` is a function's name. Outside a condition it is the operator.
    _ternary_with_unsafe_name: ($) =>
      prec.dynamic(
        12,
        seq(
          field("condition", $._expression),
          $._quest,
          field("if_true", $._unsafe_name_operand),
          ":",
          field("if_false", choice($._expression, $._effect_before_block))
        )
      ),
    ...postfix_chain("_unsafe_name_operand", ($) => [
      alias($._unsafe_name_closure_call, $.call_expression),
      alias($._unsafe_name_try, $.try_expression),
      alias($._unsafe_name_await, $.await_expression),
      alias($._unsafe_name_unsafe, $.unsafe_expression),
    ]),
    _unsafe_name_operand_call: ($) => {
      const member = alias(
        $._unsafe_name_operand_member,
        $.navigation_expression
      );
      const call = choice(
        alias($._unsafe_name_operand_call, $.call_expression),
        alias($._unsafe_name_closure_call, $.call_expression)
      );
      return choice(
        seq($._unsafe_name_operand, $.call_suffix),
        seq(choice(member, call), closures_only_suffix($)),
        seq(
          member,
          $.type_arguments,
          choice($.call_suffix, closures_only_suffix($))
        )
      );
    },
    _unsafe_name_closure_call: ($) =>
      prec(
        PRECS.expr,
        closures_only_call(
          $,
          -1,
          alias($._unsafe_name_before_brace, $.simple_identifier)
        )
      ),
    _unsafe_name_try: ($) =>
      prec.dynamic(1, effect($.try_operator, $._unsafe_name_operand)),
    _unsafe_name_await: ($) =>
      prec.dynamic(1, effect($._await_operator, $._unsafe_name_operand)),
    _unsafe_name_unsafe: ($) =>
      prec.dynamic(1, effect($._unsafe_operator, $._unsafe_name_operand)),
    // `if consume a<T> { }`
    _consume_before_block: ($) =>
      seq($._consume_operator, field("expr", $._effect_before_block)),
    _prefix_before_block: ($) =>
      seq(
        field("operation", $._prefix_unary_operator),
        field(
          "target",
          choice(
            alias($._type_before_block, $.user_type),
            alias($._specialized_member, $.navigation_expression),
            alias($._implicit_member_before_block, $.prefix_expression)
          )
        )
      ),
    _implicit_member_before_block: ($) =>
      seq(
        field("operation", $._implicit_member_dot),
        field(
          "target",
          choice(
            alias($._dotted_type_before_block, $.user_type),
            alias(
              $._implicit_member_before_block_member,
              $.navigation_expression
            )
          )
        )
      ),
    _dotted_type_before_block: ($) =>
      prec.dynamic(-4, seq($._user_type_prefix, $._generic_type_name)),
    _implicit_member_before_block_member: ($) =>
      prec(
        PRECS.implicit_member,
        prec.dynamic(4, specialized_implicit_member($))
      ),
    _type_before_block: ($) =>
      prec.dynamic(
        -4,
        seq(optional($._user_type_prefix), $._generic_type_name)
      ),
    _unbound_expression_pattern: ($) => unbound_expression_pattern($, "case"),
    // At the end of the conditions, where a `{` opens the block. With a keyword of its own, so that the parser also
    // follows the reading where the brace opens a closure in a pattern that a `=` comes after.
    _final_expression_pattern: ($) =>
      choice(
        unbound_expression_pattern($, $._final_case_keyword),
        // Ends the pattern ahead of a `=`, which would otherwise be read as an assignment.
        seq(
          $._final_case_keyword,
          $._expression_pattern,
          $._equal_sign,
          $._never
        )
      ),
    _final_case_keyword: ($) => "case",
    guard_statement: ($) =>
      prec.right(
        PRECS["if"],
        seq(
          "guard",
          sep1(
            field(
              "condition",
              choice(
                $._if_condition_sequence_item,
                $._unbound_expression_pattern
              )
            ),
            ","
          ),
          $["else"],
          $._block
        )
      ),
    switch_statement: ($) =>
      prec.right(
        PRECS["switch"],
        seq(
          "switch",
          field("expr", choice($._expression, $._condition_operator)),
          before_block($),
          "{",
          // A `case` body absorbs the diagnostics that follow it, leaving only those ahead of the first `case`. Until
          // the braces are known not to be a closure, a newline after one of these may be scanned as a `_semi`.
          repeat(
            choice(
              $._switch_diagnostic,
              $._switch_start_marker,
              seq(
                alias($._empty_if_config, $.if_config_block),
                optional($._semi)
              )
            )
          ),
          repeat(choice($.switch_entry, $._switch_if_config_item)),
          "}",
          optional($._closing_brace_marker)
        )
      ),
    _switch_diagnostic: ($) => seq($.diagnostic, optional($._semi)),
    _switch_if_config_item: ($) =>
      seq(
        choice(
          alias($._switch_if_config, $.if_config_block),
          seq(alias($._flat_directive, $.directive), optional($._semi))
        ),
        repeat($._switch_diagnostic)
      ),
    ...distinct_if_config_rules("switch", "_switch_if_directive", ($) =>
      choice(
        repeat1($._switch_diagnostic),
        seq(
          repeat($._switch_diagnostic),
          repeat1(
            choice(
              alias($._branch_switch_entry, $.switch_entry),
              $._switch_if_config_item
            )
          )
        )
      )
    ),
    _branch_switch_entry: ($) =>
      seq(
        $._switch_label,
        optional(alias($._case_branch_statements, $.statements))
      ),
    // A case may be left without statements where the next ones are in an `#if`.
    switch_entry: ($) =>
      seq($._switch_label, optional(alias($._case_statements, $.statements))),
    _switch_label: ($) =>
      seq(
        optional(alias($._switch_entry_modifiers, $.modifiers)),
        choice(
          seq(
            "case",
            sep1(
              seq(
                $.switch_pattern,
                optional(seq($.where_keyword, $._expression))
              ),
              ","
            )
          ),
          $.default_keyword
        ),
        ":"
      ),
    _switch_entry_modifiers: ($) =>
      seq(
        choice($.attribute, alias($._attribute_if_config, $.if_config_block)),
        repeat($._switch_entry_modifier)
      ),
    _switch_entry_modifier: ($) =>
      choice(
        $.attribute,
        alias($._attribute_if_config, $.if_config_block),
        alias($._empty_if_config, $.if_config_block),
        alias($._flat_directive, $.directive)
      ),
    switch_pattern: ($) => alias($._binding_pattern_with_expr, $.pattern),
    do_statement: ($) =>
      prec.right(
        PRECS["do"],
        seq(
          "do",
          optional(choice($.throws_clause, $.throws)),
          $._block,
          repeat($.catch_block),
          optional($._closing_brace_marker)
        )
      ),
    catch_block: ($) =>
      seq(
        $.catch_keyword,
        optional(
          sep1(
            choice(
              seq(
                field(
                  "error",
                  choice(
                    alias($._binding_pattern_no_expr, $.pattern),
                    alias($._catch_value, $.pattern)
                  )
                ),
                before_block($),
                optional(seq($.where_clause, before_block($)))
              ),
              // `catch where cond` binds the implicit `error`
              seq($.where_clause, before_block($))
            ),
            ","
          )
        ),
        $._block
      ),
    // Any expression that is no other pattern: `catch f(x).a`. `_case_pattern` ranks low too.
    _catch_value: ($) => prec.dynamic(-30000, $._condition_value),
    where_clause: ($) => prec.left(seq($.where_keyword, $._condition_value)),
    key_path_expression: ($) =>
      choice(
        prec(PRECS.keypath, key_path_root($)),
        // The dot of `\\A.[0]`, which no name follows.
        prec(PRECS.keypath, seq(key_path_root($), $._dot)),
        prec.right(
          PRECS.keypath,
          seq(key_path_root($), repeat1(seq(".", $._key_path_component)))
        )
      ),
    _key_path_type_name: ($) => alias($._type_name, $.type_identifier),
    key_path_string_expression: ($) =>
      prec.left(seq($._hash_symbol, "keyPath", "(", $._expression, ")")),
    _key_path_component: ($) =>
      prec.left(
        choice(
          seq(
            optional($.module_selector),
            $.simple_identifier,
            repeat($._key_path_postfixes)
          ),
          repeat1($._key_path_postfixes)
        )
      ),
    _key_path_postfixes: ($) =>
      choice(
        "?",
        $.bang,
        "self",
        seq("[", optional(sep1($.value_argument, ",")), "]")
      ),
    try_operator: ($) =>
      prec.right(
        seq("try", choice(optional($._try_operator_type), $._fake_try_bang))
      ),
    _try_operator_type: ($) =>
      choice(token.immediate("!"), token.immediate("?")),
    _assignment_and_operator: ($) =>
      choice("+=", "-=", "*=", "/=", "%=", $._equal_sign),
    _equality_operator: ($) => choice("!=", "!==", $._eq_eq, "==="),
    _comparison_operator: ($) =>
      choice("<", alias($._less_than, "<"), ">", "<=", ">="),
    _postfix_three_dot: ($) => alias($._postfix_three_dot_custom, "..."),
    _three_dot_operator: ($) => alias("...", "..."), // Weird alias to satisfy highlight queries
    _open_ended_range_operator: ($) => alias("..<", "..<"),
    _is_operator: ($) => "is",
    _additive_operator: ($) =>
      choice(
        alias($._plus_then_ws, "+"),
        alias($._minus_then_ws, "-"),
        "+",
        "-"
      ),
    // The `/` operator conflicts with a regex literal (which itself appears to conflict with a
    // comment, for some reason), so we must give it equivalent token precedence.
    _multiplicative_operator: ($) =>
      choice("*", alias(token(prec(PRECS.regex, "/")), "/"), "%"),
    as_operator: ($) => choice($._as, $._as_quest, $._as_bang),
    // Before an operand an operator is a prefix operator, never a reference to the operator function
    // (`reduce(0, +)`): `+(a, b)` applies unary `+` to a tuple, and `!(a).b` is `!((a).b)`.
    _prefix_unary_operator: ($) =>
      prec.right(
        PRECS.prefix_operator_token,
        choice(
          "++",
          "--",
          "-",
          "+",
          $.bang,
          "~",
          $.custom_operator,
          alias($._operator_before_regex, $.custom_operator)
        )
      ),
    // `^` in `^/a/`. The scanner reads every other operator that the program declares.
    _operator_before_regex: ($) =>
      choice("%", ">", "|", "^", "*", /[-+%>|^*!&~=][-+*%=<>!&|^~]+/),
    // A rule of its own, as when it was one of `_prefix_unary_operator`'s choices: the reduction is
    // where a `case` pattern (`.repeat(let x)`) and an expression (`.repeat(3)`) part ways.
    _implicit_member_dot: ($) => seq($._dot, optional($._unsafe_name_marker)),
    _postfix_unary_operator: ($) =>
      choice(
        "++",
        "--",
        $.bang,
        alias($._postfix_operator_custom, $.custom_operator)
      ),
    directly_assignable_expression: ($) => $._expression,

    ////////////////////////////////
    // Statements - https://docs.swift.org/swift-book/ReferenceManual/Statements.html
    ////////////////////////////////
    statements: ($) =>
      seq(
        choice($._local_statement, alias($._call_if_config, $.if_config_block)),
        next_statements($, $._local_statement),
        optional($._semi)
      ),
    _case_statements: ($) =>
      seq(
        $._case_statement,
        next_statements($, $._case_statement),
        optional($._semi)
      ),
    // The statements of a branch. They have no `statements` node, as they share the scope around the `#if`. Each ends in
    // a `_semi`, so that the directive after the last one is not among the tokens that may follow an expression, which
    // would give every expression more parser states.
    _branch_statements: ($) => branch_statements($, $._local_statement),
    _case_branch_statements: ($) => branch_statements($, $._case_statement),
    ...if_config_rules("local", ($) => $._branch_statements),
    ...if_config_rules("case", ($) => $._case_branch_statements),
    ...if_config_rules("top_level", ($) =>
      repeat1(seq($._top_level_statement, statement_end($)))
    ),
    ...if_config_rules("class_member", ($) =>
      repeat1(seq(field("member", $._class_member), $._class_member_separator))
    ),
    ...if_config_rules("enum_member", ($) =>
      repeat1(seq(field("member", $._enum_member), $._enum_member_separator))
    ),
    ...if_config_rules("protocol_member", ($) =>
      repeat1(seq(field("member", $._protocol_member), $._semi))
    ),
    ...if_config_rules("accessor_requirement", accessor_requirements),
    ...if_config_rules(
      "precedence_group_attribute",
      precedence_group_attributes
    ),
    ...if_config_rules("operator_body", operator_body_items),
    ...if_config_rules("accessor", accessors),
    ...if_config_rules("observer", observers),
    // The braces of a property may hold statements, accessors or observers, and until the first of these is read, an
    // `#if` may too. So a branch is read as the braces themselves are, and `undecided` blocks are told apart by what was
    // found in them.
    ...undecided_if_config_rules(),
    ...empty_branch_rules(),
    // An `#if` around attributes belongs to the declaration below it, and so does an empty one after an attribute.
    _attributes: ($) =>
      prec.right(
        seq(
          choice($.attribute, alias($._attribute_if_config, $.if_config_block)),
          repeat(
            choice(
              $.attribute,
              alias($._attribute_if_config, $.if_config_block),
              alias($._empty_if_config, $.if_config_block),
              alias($._flat_directive, $.directive)
            )
          )
        )
      ),
    ...distinct_if_config_rules("attribute", "_attribute_if_directive", ($) =>
      repeat1(
        choice(
          $.attribute,
          alias($._attribute_if_config, $.if_config_block),
          alias($._empty_if_config, $.if_config_block)
        )
      )
    ),
    ...distinct_if_config_rules("empty", "_empty_if_directive", ($) =>
      repeat1(alias($._empty_if_config, $.if_config_block))
    ),
    ...distinct_if_config_rules(
      "call",
      "_statement_if_directive",
      ($) => $._branch_statements
    ),
    _local_statement: ($) => local_statement($, "local"),
    // The statements of a `case`, and those of an `#if` among them, may include `fallthrough`. A closure on the line after
    // that is a statement too, but one that no `_semi` precedes.
    _case_statement: ($) =>
      choice(
        local_statement($, "case"),
        seq("fallthrough", optional($.lambda_literal))
      ),
    // A statement without an `#if` block around others.
    _unconditional_local_statement: ($) =>
      choice(
        $._expression,
        $._async_before_cast,
        $.diagnostic,
        $._local_declaration,
        $._labeled_statement,
        $.control_transfer_statement,
        alias($._bare_control_transfer, $.control_transfer_statement),
        $._bare_control_transfer_and_diagnostic
      ),
    // Used at the top level and among a type's members, not in function bodies: modifier words are ordinary names
    // there (`prefix = ""`).
    _attributed_macro: ($) => seq($.modifiers, $.macro_invocation),
    _top_level_statement: ($) =>
      choice(
        $._expression,
        $._async_before_cast,
        if_config_block($, "top_level"),
        $.diagnostic,
        $._attributed_macro,
        $._global_declaration,
        $._labeled_statement,
        seq($._braced_statement_and_marker, if_config_block($, "top_level")),
        $._throw_statement
      ),
    _block: ($) => prec(PRECS.block, seq("{", optional($.statements), "}")),
    _labeled_statement: ($) =>
      seq(
        optional($.statement_label),
        choice(
          $.for_statement,
          $.while_statement,
          $.repeat_while_statement,
          $.do_statement,
          $.if_statement,
          $.guard_statement,
          $.switch_statement
        )
      ),
    // An `if` or `switch` is an expression too, but not one that a `#if` on the next line can apply to.
    _braced_statement_and_marker: ($) =>
      seq(
        optional($.statement_label),
        choice($.if_statement, $.switch_statement),
        $._postfix_if_marker
      ),
    statement_label: ($) => token(seq(LEXICAL_IDENTIFIER, ":")),
    for_statement: ($) =>
      prec(
        PRECS.loop,
        seq(
          "for",
          optional($.try_operator),
          optional($.await_operator),
          optional($._unsafe_operator),
          choice(
            field("item", alias($._binding_pattern_no_expr, $.pattern)),
            seq("case", field("item", alias($._expression_pattern, $.pattern)))
          ),
          optional($.type_annotation),
          "in",
          field("collection", $._for_statement_collection),
          before_block($),
          optional(seq($.where_clause, before_block($))),
          $._block
        )
      ),
    // Marks a `for await` loop, which has no `await_expression` to say so.
    await_operator: ($) => seq($._await_operator),
    _for_statement_collection: ($) =>
      // `repeat` prefers a closure to the loop's body, so it has its own `_pack_expansion_before_body` here.
      choice(
        $._expression,
        $._effect_before_block,
        alias($._pack_expansion_before_body, $.value_pack_expansion)
      ),
    while_statement: ($) =>
      prec(
        PRECS.loop,
        seq(
          "while",
          condition_list($, before_block($)),
          "{",
          optional($.statements),
          "}"
        )
      ),
    repeat_while_statement: ($) =>
      prec(
        PRECS.loop,
        seq(
          "repeat",
          "{",
          optional($.statements),
          "}",
          // Make sure we make it to the `while` before assuming this is a parameter pack.
          repeat($._implicit_semi),
          "while",
          field("condition", $._expression)
        )
      ),
    control_transfer_statement: ($) =>
      choice(
        prec.right(PRECS.control_transfer, $._throw_statement),
        prec.right(
          PRECS.control_transfer,
          seq(
            $._optionally_valueful_control_keyword,
            field("result", optional(whole_value($)))
          )
        ),
        // Only a label may follow these, so a line break always ends them.
        prec.right(
          PRECS.control_transfer,
          seq(
            choice("break", "continue"),
            field("result", optional($.simple_identifier))
          )
        )
      ),
    // A diagnostic starts like a macro that could be the returned value, so the keyword cannot be reduced to a statement
    // until the word after the `#` has been read.
    _bare_control_transfer_and_diagnostic: ($) =>
      seq(
        alias(
          $._optionally_valueful_control_keyword,
          $.control_transfer_statement
        ),
        $.diagnostic
      ),
    _bare_control_transfer: ($) =>
      prec(PRECS.bare_control_transfer, $._optionally_valueful_control_keyword),
    _throw_statement: ($) => seq($.throw_keyword, whole_value($)),
    throw_keyword: ($) => "throw",
    _optionally_valueful_control_keyword: ($) => choice("return", "yield"),
    discard_statement: ($) =>
      prec.right(
        PRECS.range_suffix,
        seq($._discard_operator, $.self_expression)
      ),
    _discard_operator: ($) => alias("discard", "discard"),
    ...operator_rules(whole_value, ["assignment"]),
    // `each` takes a postfix expression, as in Swift: `each x + y` is `(each x) + y`, while `each x.a(b)` covers all
    // of `x.a(b)`. Prefix operators have the same strength, so the two share a precedence.
    value_parameter_pack: ($) =>
      prec(
        PRECS.prefix_operations,
        seq(
          $._each_operator,
          choice($._expression, alias($._each_closure_call, $.call_expression))
        )
      ),
    _each_operator: ($) => alias($._each_operator_custom, "each"),
    // `each x { ... }` passes the closure to `x`, except where the `{` opens a body (`if each x { ... }`). The ordinary
    // `call_expression` cannot offer that choice, since its closures bind more loosely than `each`. This rule binds more
    // tightly, so the parser follows both readings, and the dynamic precedences pick this one when both survive.
    _each_closure_call: ($) =>
      prec(
        PRECS.prefix_operations,
        choice(
          prec.dynamic(-12, seq($._expression, closures_only_suffix($))),
          // Above the reading of `f(x) { }` as two calls.
          prec.dynamic(
            -11,
            seq(
              $._expression,
              alias($._call_suffix_arguments_and_closures, $.call_suffix)
            )
          )
        )
      ),
    // `repeat` covers everything to its right, trailing closures included. The keyword itself binds tightly enough to
    // win over a name `repeat`.
    value_pack_expansion: ($) =>
      prec.right(
        PRECS.repeat_keyword,
        seq("repeat", prec.right(PRECS.pack_expansion, $._expression))
      ),
    // In `for x in repeat each y { ... }` and in conditions, the `{` opens a body instead of a closure.
    _pack_expansion_before_body: ($) =>
      seq("repeat", choice($._expression, $._effect_before_block)),
    _pack_type_before_block: ($) =>
      seq(
        $._each_operator,
        choice(
          alias($._type_before_block, $.user_type),
          alias($._specialized_member, $.navigation_expression)
        )
      ),
    availability_condition: ($) =>
      seq(
        $._hash_symbol,
        choice("available", "unavailable"),
        "(",
        sep1Opt($._availability_argument, ","),
        ")"
      ),
    _availability_argument: ($) =>
      choice(seq($.identifier, sep1($.integer_literal, ".")), "*"),
    ////////////////////////////////
    // Declarations - https://docs.swift.org/swift-book/ReferenceManual/Declarations.html
    ////////////////////////////////
    _global_declaration: ($) =>
      choice(
        $.import_declaration,
        $.property_declaration,
        $.typealias_declaration,
        $.function_declaration,
        $.init_declaration,
        $.class_declaration,
        $.protocol_declaration,
        $.operator_declaration,
        $.precedence_group_declaration,
        $.macro_declaration
      ),
    _type_level_declaration: ($) =>
      choice(
        $.import_declaration,
        $.property_declaration,
        $.typealias_declaration,
        $.function_declaration,
        $.init_declaration,
        $.class_declaration,
        $.protocol_declaration,
        $.deinit_declaration,
        $.subscript_declaration,
        $.operator_declaration,
        $.precedence_group_declaration
      ),
    // Ahead of an `#if` around attributes, a bare `return` ends as it does ahead of any other.
    _bare_control_transfer_and_declaration: ($) =>
      seq(
        alias(
          $._optionally_valueful_control_keyword,
          $.control_transfer_statement
        ),
        $._local_declaration
      ),
    _local_declaration: ($) =>
      choice(
        alias($._local_property_declaration, $.property_declaration),
        alias($._local_typealias_declaration, $.typealias_declaration),
        alias($._local_function_declaration, $.function_declaration),
        alias($._local_class_declaration, $.class_declaration)
      ),
    _local_property_declaration: ($) =>
      seq(
        optional($._locally_permitted_modifiers),
        $._modifierless_property_declaration
      ),
    _local_typealias_declaration: ($) =>
      seq(
        optional($._locally_permitted_modifiers),
        $._modifierless_typealias_declaration
      ),
    _local_function_declaration: ($) =>
      seq(
        optional($._locally_permitted_modifiers),
        $._modifierless_function_declaration
      ),
    _local_class_declaration: ($) =>
      seq(
        optional($._locally_permitted_modifiers),
        $._modifierless_class_declaration
      ),
    import_declaration: ($) =>
      seq(
        optional($.modifiers),
        "import",
        optional($._import_kind),
        choice(
          seq(optional($.module_selector), $.identifier),
          // An operator can only be imported by name through a module selector.
          seq($.module_selector, $._referenceable_operator)
        )
      ),
    _import_kind: ($) =>
      choice(
        "typealias",
        "struct",
        "class",
        "enum",
        "protocol",
        "let",
        "var",
        "func"
      ),
    protocol_property_declaration: ($) =>
      prec.right(
        seq(
          optional($.modifiers),
          field("name", alias($._binding_kind_and_pattern, $.pattern)),
          optional($.type_annotation),
          optional($.type_constraints),
          $.protocol_property_requirements
        )
      ),
    protocol_property_requirements: ($) =>
      seq("{", optional(accessor_requirements($)), "}"),
    property_declaration: ($) =>
      seq(optional($.modifiers), $._modifierless_property_declaration),
    _modifierless_property_declaration: ($) =>
      prec.right(
        seq(
          // A line break may follow the `async` here, though not in a condition.
          optional(
            seq(
              $._async_modifier,
              optional(choice($._modifier_marker, $._unsafe_name_marker))
            )
          ),
          $.value_binding_pattern,
          sep1($._single_modifierless_property_declaration, ",")
        )
      ),
    _single_modifierless_property_declaration: ($) =>
      prec.left(
        seq(
          field("name", alias($._no_expr_pattern_already_bound, $.pattern)),
          optional($.type_annotation),
          optional($.type_constraints),
          optional(
            choice(
              $._expression_with_willset_didset,
              $._expression_without_willset_didset,
              seq(optional($._observers_marker), $.willset_didset_block),
              field("computed_value", $.computed_property)
            )
          )
        )
      ),
    // `_observers_marker` keeps the block from being read as a trailing closure that calls `willSet` and `didSet`.
    _expression_with_willset_didset: ($) =>
      seq(
        $._equal_sign,
        field("value", whole_value($)),
        $._observers_marker,
        $.willset_didset_block
      ),
    _expression_without_willset_didset: ($) =>
      seq($._equal_sign, field("value", whole_value($))),
    willset_didset_block: ($) => seq("{", $._undecided_observers, "}"),
    _observer: ($) => choice($.willset_clause, $.didset_clause),
    _accessor: ($) =>
      choice($.computed_getter, $.computed_setter, $.computed_modify),
    willset_clause: ($) =>
      seq(
        optional($.modifiers),
        "willSet",
        optional(seq("(", $.simple_identifier, ")")),
        $._block
      ),
    didset_clause: ($) =>
      seq(
        optional($.modifiers),
        "didSet",
        optional(seq("(", $.simple_identifier, ")")),
        $._block
      ),
    typealias_declaration: ($) =>
      seq(optional($.modifiers), $._modifierless_typealias_declaration),
    _modifierless_typealias_declaration: ($) =>
      seq(
        "typealias",
        field("name", alias($._type_name, $.type_identifier)),
        optional($.type_parameters),
        $._equal_sign,
        field("value", $._type),
        // `typealias RangeType<Bound> = Range<Bound> where Bound: Strideable, ...`
        optional($.type_constraints)
      ),
    function_declaration: ($) =>
      seq(
        $._bodyless_function_declaration,
        optional(field("body", $.function_body))
      ),
    _modifierless_function_declaration: ($) =>
      prec.right(
        seq(
          $._modifierless_function_declaration_no_body,
          optional(field("body", $.function_body))
        )
      ),
    _bodyless_function_declaration: ($) =>
      seq(
        optional($.modifiers),
        optional("class"), // XXX: This should be possible in non-last position, but that creates parsing ambiguity
        $._modifierless_function_declaration_no_body
      ),
    _modifierless_function_declaration_no_body: ($) =>
      prec.right(
        seq(
          $._non_constructor_function_decl,
          optional($.type_parameters),
          $._function_value_parameters,
          optional($._async_keyword),
          optional(choice($.throws_clause, $.throws)),
          optional(
            seq(
              $._arrow_operator,
              optional($.parameter_modifiers),
              field("return_type", $._possibly_implicitly_unwrapped_type)
            )
          ),
          optional($.type_constraints)
        )
      ),
    function_body: ($) => $._block,
    macro_declaration: ($) =>
      seq(
        $._macro_head,
        $.simple_identifier,
        optional($.type_parameters),
        optional($._macro_signature),
        optional(field("definition", $.macro_definition)),
        optional($.type_constraints)
      ),
    _macro_head: ($) => seq(optional($.modifiers), "macro"),
    _macro_signature: ($) =>
      seq(
        $._function_value_parameters,
        optional(seq($._arrow_operator, $._unannotated_type))
      ),
    macro_definition: ($) =>
      seq(
        $._equal_sign,
        field("body", choice($._expression, $.external_macro_definition))
      ),

    external_macro_definition: ($) =>
      seq($._hash_symbol, "externalMacro", $.value_arguments),

    class_declaration: ($) =>
      seq(optional($.modifiers), $._modifierless_class_declaration),
    _modifierless_class_declaration: ($) =>
      prec.right(
        choice(
          seq(
            choice(
              field("declaration_kind", choice("class", "struct")),
              seq(
                field("declaration_kind", "actor"),
                optional(choice($._modifier_marker, $._macro_name_marker))
              )
            ),
            field("name", alias($._type_name, $.type_identifier)),
            optional($.type_parameters),
            optional(seq(":", $._inheritance_specifiers)),
            optional($.type_constraints),
            field("body", $.class_body)
          ),
          seq(
            field("declaration_kind", "extension"),
            field("name", $._unannotated_type),
            optional($.type_parameters),
            optional(seq(":", $._inheritance_specifiers)),
            optional($.type_constraints),
            field("body", $.class_body)
          ),
          seq(
            optional(seq("indirect", optional($._modifier_marker))),
            field("declaration_kind", "enum"),
            field("name", alias($._type_name, $.type_identifier)),
            optional($.type_parameters),
            optional(seq(":", $._inheritance_specifiers)),
            optional($.type_constraints),
            field("body", $.enum_class_body)
          )
        )
      ),
    class_body: ($) => seq("{", optional($._class_member_declarations), "}"),
    _inheritance_specifiers: ($) =>
      prec.left(sep1($._annotated_inheritance_specifier, choice(",", "&"))),
    inheritance_specifier: ($) =>
      prec.left(
        field(
          "inherits_from",
          choice($.user_type, $.function_type, $.suppressed_constraint)
        )
      ),
    _annotated_inheritance_specifier: ($) =>
      seq(repeat($.attribute), $.inheritance_specifier),
    type_parameters: ($) =>
      seq(
        "<",
        sep1Opt($.type_parameter, ","),
        optional($.type_constraints),
        ">"
      ),
    type_parameter: ($) =>
      seq(
        optional($.type_parameter_modifiers),
        optional("let"),
        $._type_parameter_possibly_packed,
        optional(seq(":", $._type))
      ),
    _type_parameter_possibly_packed: ($) =>
      choice(alias($._type_name, $.type_identifier), $.type_parameter_pack),

    // No trailing comma: swiftc rejects `where A == B,`. Besides matching the compiler, this
    // keeps a newline after the comma from ending the constraint list early (the implicit
    // semicolon would otherwise terminate the member before the next constraint).
    type_constraints: ($) =>
      prec.right(seq($.where_keyword, sep1($.type_constraint, ","))),
    type_constraint: ($) =>
      choice($.inheritance_constraint, $.equality_constraint),
    inheritance_constraint: ($) =>
      seq(
        repeat($.attribute),
        field("constrained_type", $._constrained_type),
        ":",
        field("inherits_from", $._possibly_implicitly_unwrapped_type)
      ),
    equality_constraint: ($) =>
      seq(
        repeat($.attribute),
        field("constrained_type", $._constrained_type),
        $._eq_eq,
        field("must_equal", $._type)
      ),
    _constrained_type: ($) =>
      choice(
        $.identifier,
        seq(
          $._unannotated_type,
          optional(seq(".", sep1($.simple_identifier, ".")))
        )
      ),
    _class_member_separator: ($) => $._semi,
    _class_member_declarations: ($) =>
      seq(
        sep1($._class_member, $._class_member_separator),
        optional($._class_member_separator)
      ),
    _class_member: ($) =>
      choice(
        $._type_level_declaration,
        if_config_block($, "class_member"),
        $._freestanding_member
      ),
    _enum_member: ($) =>
      choice(
        $.enum_entry,
        $._type_level_declaration,
        if_config_block($, "enum_member"),
        $._freestanding_member
      ),
    _protocol_member: ($) =>
      choice(
        $._protocol_member_declaration,
        if_config_block($, "protocol_member"),
        $._freestanding_member
      ),
    // Lines that may sit among a type's members without declaring one.
    _freestanding_member: ($) =>
      choice($.diagnostic, $.macro_invocation, $._attributed_macro),
    _function_value_parameters: ($) =>
      repeat1(
        seq("(", optional(sep1Opt($._function_value_parameter, ",")), ")")
      ),
    _function_value_parameter: ($) =>
      seq(
        optional($._parameter_attributes),
        $.parameter,
        optional(seq($._equal_sign, field("default_value", $._expression)))
      ),
    // Nothing else among parameters can begin with an `#if`, so one around whole parameters is not grouped.
    _parameter_attributes: ($) =>
      repeat1(
        choice(
          $.attribute,
          alias($._attribute_if_config, $.if_config_block),
          alias($._empty_if_config, $.if_config_block),
          alias($._flat_directive, $.directive)
        )
      ),
    parameter: ($) =>
      seq(
        optional(field("external_name", $.simple_identifier)),
        field("name", $.simple_identifier),
        ":",
        optional($.parameter_modifiers),
        field("type", $._possibly_implicitly_unwrapped_type),
        optional($._three_dot_operator)
      ),
    _non_constructor_function_decl: ($) =>
      seq(
        "func",
        field("name", choice($.simple_identifier, $._referenceable_operator))
      ),
    _referenceable_operator: ($) =>
      choice(
        $.custom_operator,
        $._comparison_operator,
        $._additive_operator,
        $._multiplicative_operator,
        $._equality_operator,
        $._comparison_operator,
        $._assignment_and_operator,
        "++",
        "--",
        $.bang,
        "~",
        "|",
        "^",
        "<<",
        ">>",
        "&"
      ),
    // Hide the fact that certain symbols come from the custom scanner by aliasing them to their
    // string variants. This keeps us from having to see them in the syntax tree (which would be
    // noisy) but allows callers to refer to them as nodes by their text form like with any
    // operator.
    _equal_sign: ($) => alias($._eq_custom, "="),
    _eq_eq: ($) => alias($._eq_eq_custom, "=="),
    _dot: ($) => alias($._dot_custom, "."),
    _arrow_operator: ($) => alias($._arrow_operator_custom, "->"),
    _conjunction_operator: ($) => alias($._conjunction_operator_custom, "&&"),
    _disjunction_operator: ($) => alias($._disjunction_operator_custom, "||"),
    _nil_coalescing_operator: ($) =>
      alias($._nil_coalescing_operator_custom, "??"),
    _double_optional: ($) => alias($._double_optional_custom, "??"),
    _as: ($) => alias($._as_custom, "as"),
    _as_quest: ($) => alias($._as_quest_custom, "as?"),
    _as_bang: ($) => alias($._as_bang_custom, "as!"),
    _hash_symbol: ($) => alias($._hash_symbol_custom, "#"),
    bang: ($) => choice($._bang_custom, "!"),
    _async_keyword: ($) => alias($._async_keyword_custom, "async"),
    _async_modifier: ($) => token("async"),
    throws: ($) => choice($._throws_keyword, $._rethrows_keyword),
    throws_clause: ($) =>
      seq($._throws_keyword, "(", field("type", $._unannotated_type), ")"),
    enum_class_body: ($) =>
      seq("{", optional($._enum_member_declarations), "}"),
    _enum_member_declarations: ($) =>
      seq(
        sep1($._enum_member, $._enum_member_separator),
        optional($._enum_member_separator)
      ),
    _enum_member_separator: ($) =>
      choice($._implicit_semi, alias($._explicit_semi, ";")),
    enum_entry: ($) =>
      seq(
        optional($.modifiers),
        optional(seq("indirect", optional($._modifier_marker))),
        "case",
        sep1(
          seq(
            field("name", $.simple_identifier),
            optional($._enum_entry_suffix)
          ),
          ","
        )
      ),
    _enum_entry_suffix: ($) =>
      choice(
        field("data_contents", $.enum_type_parameters),
        seq($._equal_sign, field("raw_value", $._expression))
      ),
    enum_type_parameters: ($) =>
      seq(
        "(",
        optional(
          sep1(
            seq(
              optional(
                seq(optional($.wildcard_pattern), $.simple_identifier, ":")
              ),
              $._type,
              optional(seq($._equal_sign, $._expression))
            ),
            ","
          )
        ),
        ")"
      ),
    protocol_declaration: ($) =>
      prec.right(
        seq(
          optional($.modifiers),
          field("declaration_kind", "protocol"),
          field("name", alias($._type_name, $.type_identifier)),
          optional($.type_parameters),
          optional(seq(":", $._protocol_inheritance_specifiers)),
          optional($.type_constraints),
          field("body", $.protocol_body)
        )
      ),
    _protocol_inheritance_specifiers: ($) =>
      choice(
        $._inheritance_specifiers,
        seq(
          alias($._class_constraint, $.inheritance_specifier),
          optional(seq(",", $._inheritance_specifiers))
        )
      ),
    _class_constraint: ($) =>
      field("inherits_from", alias($._class_constraint_type, $.user_type)),
    _class_constraint_type: ($) => alias("class", $.type_identifier),
    protocol_body: ($) =>
      seq("{", optional($._protocol_member_declarations), "}"),
    _protocol_member_declarations: ($) =>
      seq(sep1($._protocol_member, $._semi), optional($._semi)),
    _protocol_member_declaration: ($) =>
      choice(
        alias(
          seq(
            $._bodyless_function_declaration,
            optional(field("body", $.function_body))
          ),
          $.protocol_function_declaration
        ),
        $.init_declaration,
        $.deinit_declaration,
        $.protocol_property_declaration,
        $.typealias_declaration,
        $.associatedtype_declaration,
        $.subscript_declaration
      ),
    init_declaration: ($) =>
      prec.right(
        seq(
          optional($.modifiers),
          optional("class"),
          field("name", "init"),
          optional(choice($._quest, $.bang)),
          optional($.type_parameters),
          $._function_value_parameters,
          optional($._async_keyword),
          optional(choice($.throws_clause, $.throws)),
          optional($.type_constraints),
          optional(field("body", $.function_body))
        )
      ),
    deinit_declaration: ($) =>
      prec.right(
        seq(optional($.modifiers), "deinit", field("body", $.function_body))
      ),
    subscript_declaration: ($) =>
      prec.right(
        seq(
          optional($.modifiers),
          "subscript",
          optional($.type_parameters),
          $._function_value_parameters,
          optional(
            seq(
              $._arrow_operator,
              optional($.parameter_modifiers),
              field("return_type", $._possibly_implicitly_unwrapped_type)
            )
          ),
          optional($.type_constraints),
          $.computed_property
        )
      ),
    computed_property: ($) =>
      seq(
        "{",
        choice(
          optional(alias($._undecided_statements, $.statements)),
          $._undecided_accessors
        ),
        "}"
      ),
    computed_getter: ($) =>
      seq(
        optional($._accessor_attributes),
        choice(
          seq($.getter_specifier, optional($._block)),
          // Without a block, `borrow` is the name of a value that an implicit getter returns.
          seq(alias($._borrow_specifier, $.getter_specifier), $._block)
        )
      ),
    computed_modify: ($) =>
      seq(
        optional($._accessor_attributes),
        choice(
          seq($.modify_specifier, optional($._block)),
          seq(alias($._mutate_specifier, $.modify_specifier), $._block)
        )
      ),
    computed_setter: ($) =>
      seq(
        optional($._accessor_attributes),
        $.setter_specifier,
        optional(seq("(", $.simple_identifier, ")")),
        optional($._block)
      ),
    _accessor_attributes: ($) => $._attributes,
    getter_specifier: ($) =>
      seq(optional($.mutation_modifier), "get", optional($._getter_effects)),
    setter_specifier: ($) => seq(optional($.mutation_modifier), "set"),
    modify_specifier: ($) => seq(optional($.mutation_modifier), "_modify"),
    // Preferred over a call of the same name.
    _borrow_specifier: ($) =>
      prec.dynamic(
        1,
        seq(
          optional($.mutation_modifier),
          choice("_read", seq(optional("yielding"), "borrow"))
        )
      ),
    _mutate_specifier: ($) =>
      prec.dynamic(
        1,
        seq(optional($.mutation_modifier), optional("yielding"), "mutate")
      ),
    _getter_effects: ($) =>
      repeat1(choice($._async_keyword, $.throws_clause, $.throws)),
    operator_declaration: ($) =>
      seq(
        choice("prefix", "infix", "postfix"),
        "operator",
        $._referenceable_operator,
        optional(seq(":", $.simple_identifier)),
        optional($.deprecated_operator_declaration_body)
      ),
    // The Swift compiler no longer accepts these, but some very old code still uses it.
    deprecated_operator_declaration_body: ($) =>
      seq("{", optional(operator_body_items($)), "}"),
    precedence_group_declaration: ($) =>
      seq(
        "precedencegroup",
        $.simple_identifier,
        "{",
        optional($.precedence_group_attributes),
        "}"
      ),
    precedence_group_attributes: ($) => precedence_group_attributes($),
    precedence_group_attribute: ($) =>
      seq(
        $.simple_identifier,
        ":",
        choice($.simple_identifier, $.boolean_literal)
      ),
    associatedtype_declaration: ($) =>
      seq(
        optional($.modifiers),
        "associatedtype",
        field("name", alias($._type_name, $.type_identifier)),
        // `associatedtype Index: Equatable, Comparable, Hashable`
        optional(seq(":", sep1(field("must_inherit", $._type), ","))),
        optional(seq($._equal_sign, field("default_value", $._type))),
        optional($.type_constraints)
      ),
    ////////////////////////////////
    // Attributes - https://docs.swift.org/swift-book/ReferenceManual/Attributes.html
    ////////////////////////////////
    attribute: ($) =>
      seq(
        "@",
        alias($._attribute_name, $.user_type),
        // attribute arguments are a mess of special cases, maybe this is good enough?
        optional(seq("(", optional(sep1Opt($._attribute_argument, ",")), ")"))
      ),
    // An attribute's name is a `user_type` whose dots are plain, immediate `.` tokens rather than the scanner's
    // `_dot`. After a name the scanner may then tell an attribute apart from a dotted name read as a type, which it
    // ends at a newline before a bracketed group that starts a statement: after an attribute, a function type,
    // closure parameters or a capture list may follow on the next line (`{ @MainActor` NEWLINE `[weak self] in`).
    _attribute_name: ($) => sep1($._simple_user_type, token.immediate(".")),
    _attribute_argument: ($) =>
      choice(
        // labeled function parameters, used in custom property wrappers
        seq($.simple_identifier, ":", $._expression),
        // Unlabeled function parameters, simple identifiers, or `*`
        $._expression,
        // References to param names (used in `@objc(foo:bar:)`)
        repeat1(seq($.simple_identifier, ":")),
        // Version restrictions (iOS 3.4.5, Swift 5.0.0)
        seq(repeat1($.simple_identifier), sep1($.integer_literal, ".")),
        // Labeled version restrictions (`@backDeployed(before: macOS 14)`)
        seq(
          $.simple_identifier,
          ":",
          repeat1($.simple_identifier),
          sep1($.integer_literal, ".")
        )
      ),
    ////////////////////////////////
    // Patterns - https://docs.swift.org/swift-book/ReferenceManual/Patterns.html
    ////////////////////////////////
    _universally_allowed_pattern: ($) =>
      choice(
        $.wildcard_pattern,
        $._tuple_pattern,
        $._type_casting_pattern,
        $._case_pattern,
        // Tells the scanner that a `.` here starts a pattern, so that no type's name has just ended.
        $._never
      ),
    _bound_identifier: ($) => field("bound_identifier", $.simple_identifier),

    _binding_pattern_no_expr: ($) =>
      seq(
        choice(
          $._universally_allowed_pattern,
          $._binding_pattern,
          $._bound_identifier
        ),
        optional($._quest)
      ),
    _no_expr_pattern_already_bound: ($) =>
      seq(
        choice($._universally_allowed_pattern, $._bound_identifier),
        optional($._quest)
      ),
    _binding_pattern_with_expr: ($) =>
      choice(
        seq(
          choice(
            $._universally_allowed_pattern,
            $._binding_pattern,
            alias($._pattern_range, $.range_expression),
            alias($._pattern_open_end_range, $.open_end_range_expression)
          ),
          optional($._quest)
        ),
        // Ties with `tuple_expression`: `(a)` may also begin an expression, as in `case (a) + b`.
        prec(PRECS.tuple, $._expression),
        seq($._expression, $._quest)
      ),
    // A range whose lower bound starts like a pattern (`.min..<0`, `(a + 1)...b`). The bound
    // is only known to be a range's once the operator appears.
    _pattern_range: ($) =>
      seq(
        field("start", $._pattern_range_start),
        field("op", $._range_operator),
        field("end", $._expression)
      ),
    _pattern_open_end_range: ($) =>
      prec.right(
        PRECS.postfix_operations,
        seq(field("start", $._pattern_range_start), $._postfix_three_dot)
      ),
    _pattern_range_start: ($) =>
      choice(
        alias($._pattern_implicit_member, $.prefix_expression),
        alias($._tuple_pattern, $.pattern)
      ),
    _pattern_implicit_member: ($) =>
      seq(field("operation", $._dot), field("target", $.simple_identifier)),
    _non_binding_pattern_with_expr: ($) =>
      seq(
        choice($._universally_allowed_pattern, $._expression),
        optional($._quest)
      ),
    _direct_or_indirect_binding: ($) =>
      seq(
        choice(
          $._binding_kind_and_pattern,
          seq("case", $._binding_pattern_no_expr),
          // `if case nil as Any? = x`
          seq("case", alias($._basic_literal, $.pattern), $._as, $._type)
        ),
        optional($.type_annotation)
      ),
    // Any expression that is no other pattern, as in `if case 1...a.b = c { }`
    _expression_pattern: ($) => prec(1, prec.dynamic(-30000, $._expression)),
    // In `if case try a = b { }` the operator does not apply to an assignment.
    ...effect_rules("_before_equal_sign", {
      effect_precedence: 1,
      unsafe_before_brace: { precedence: 1, dynamic: -20 },
      direct: ($) => [],
      types: ($) => [
        alias($._open_start_range_pattern, $.open_start_range_expression),
      ],
    }),
    _open_start_range_pattern: ($) =>
      prec.right(1, seq($._range_operator, field("end", $._expression))),
    _effect_pattern: ($) => prec.dynamic(-30000, $._effect_before_equal_sign),
    value_binding_pattern: ($) => field("mutability", choice("var", "let")),
    _possibly_async_binding_pattern_kind: ($) =>
      seq(optional($._async_modifier), $.value_binding_pattern),
    _binding_kind_and_pattern: ($) =>
      seq(
        $._possibly_async_binding_pattern_kind,
        $._no_expr_pattern_already_bound
      ),
    wildcard_pattern: ($) => "_",
    _tuple_pattern_item: ($) =>
      choice(
        seq(
          $.simple_identifier,
          seq(":", alias($._binding_pattern_with_expr, $.pattern))
        ),
        alias($._binding_pattern_with_expr, $.pattern)
      ),
    _tuple_pattern: ($) =>
      prec.dynamic(5, seq("(", sep1Opt($._tuple_pattern_item, ","), ")")),
    _case_pattern: ($) =>
      seq(
        optional("case"),
        choice(
          // XXX the type should just be _type but that creates ambiguity. `A.b` is also an expression, and any weight
          // here would make too many of them types or values.
          seq(
            $.user_type,
            $._dot,
            optional($.module_selector),
            $.simple_identifier
          ),
          prec.dynamic(
            4,
            seq(
              alias($._specialized_type, $.user_type),
              $._dot,
              optional($.module_selector),
              $.simple_identifier
            )
          ),
          // `A.b(c)` is a call wherever its arguments can be expressions, though many of them may weigh more as
          // patterns.
          prec.dynamic(
            -1000,
            seq(
              $.user_type,
              $._dot,
              optional($.module_selector),
              $.simple_identifier,
              $._tuple_pattern
            )
          ),
          // Outweighs reading `.a(b)` as a call. An expression that only starts like this, such as `.a + b`, has no
          // other reading.
          prec.dynamic(
            20,
            seq(
              $._dot,
              optional($.module_selector),
              $.simple_identifier,
              optional($._tuple_pattern)
            )
          )
        )
      ),
    _type_casting_pattern: ($) =>
      choice(
        seq("is", $._type),
        seq(alias($._binding_pattern_no_expr, $.pattern), $._as, $._type)
      ),
    _binding_pattern: ($) =>
      seq(
        seq(optional("case"), $.value_binding_pattern),
        $._no_expr_pattern_already_bound
      ),

    // ==========
    // Modifiers
    // ==========
    modifiers: ($) =>
      repeat1(
        prec.left(
          choice(
            seq($._non_local_scope_modifier, optional($._modifier_marker)),
            $._locally_permitted_modifiers
          )
        )
      ),
    _locally_permitted_modifiers: ($) =>
      repeat1(
        choice(
          $._attributes,
          seq($._locally_permitted_modifier, optional($._modifier_marker))
        )
      ),
    parameter_modifiers: ($) => repeat1($.parameter_modifier),
    _modifier: ($) =>
      choice($._non_local_scope_modifier, $._locally_permitted_modifier),
    _non_local_scope_modifier: ($) =>
      choice(
        $.member_modifier,
        $.visibility_modifier,
        $.function_modifier,
        $.mutation_modifier,
        $.property_modifier,
        $.parameter_modifier
      ),
    _locally_permitted_modifier: ($) =>
      choice(
        $.ownership_modifier,
        $.inheritance_modifier,
        $.property_behavior_modifier,
        alias($._nonisolated_unsafe_modifier, $.member_modifier)
      ),
    _nonisolated_unsafe_modifier: ($) => seq("nonisolated", "(", "unsafe", ")"),
    property_behavior_modifier: ($) => "lazy",
    type_modifiers: ($) => repeat1($.attribute),
    member_modifier: ($) =>
      choice(
        "override",
        "convenience",
        "required",
        // `nonisolated` may optionally take a parenthesized argument: `nonisolated(unsafe)`
        // (SE-0414-style escape hatch) or `nonisolated(nonsending)` (SE-0461).
        // Outranks reading `nonisolated(unsafe)` on its own line as a call
        prec.dynamic(
          2,
          seq(
            "nonisolated",
            optional(seq("(", choice("unsafe", "nonsending"), ")"))
          )
        )
      ),
    visibility_modifier: ($) =>
      seq(
        choice(
          "public",
          "private",
          "internal",
          "fileprivate",
          "open",
          "package"
        ),
        optional(seq("(", "set", ")"))
      ),
    type_parameter_modifiers: ($) => repeat1($.attribute),
    function_modifier: ($) => choice("infix", "postfix", "prefix"),
    mutation_modifier: ($) => choice("mutating", "nonmutating", "__consuming"),
    property_modifier: ($) =>
      choice("static", "dynamic", "optional", "class", "distributed"),
    inheritance_modifier: ($) => "final",
    parameter_modifier: ($) =>
      choice(
        "inout",
        "@escaping",
        "@autoclosure",
        $._parameter_ownership_modifier
      ),
    ownership_modifier: ($) =>
      choice("weak", "unowned", "unowned(safe)", "unowned(unsafe)"),
    _parameter_ownership_modifier: ($) =>
      choice(
        "borrowing",
        "consuming",
        "sending",
        "isolated",
        // The older spellings of `consuming` and `borrowing`.
        "__owned",
        "__shared"
      ),
    use_site_target: ($) =>
      seq(
        choice(
          "property",
          "get",
          "set",
          "receiver",
          "param",
          "setparam",
          "delegate"
        ),
        ":"
      ),
    _compilation_condition: ($) =>
      prec.right(
        choice(
          seq("os", "(", $.simple_identifier, ")"),
          seq("arch", "(", $.simple_identifier, ")"),
          seq(
            "swift",
            "(",
            $._comparison_operator,
            sep1($.integer_literal, "."),
            ")"
          ),
          seq(
            "compiler",
            "(",
            $._comparison_operator,
            sep1($.integer_literal, "."),
            ")"
          ),
          seq(
            "canImport",
            "(",
            sep1($.simple_identifier, "."),
            // `canImport(Module, _version: 2.0)`
            optional(
              seq(
                ",",
                $.simple_identifier,
                ":",
                choice(sep1($.integer_literal, "."), $.line_string_literal)
              )
            ),
            ")"
          ),
          seq("targetEnvironment", "(", $.simple_identifier, ")"),
          // Without parentheses these can also be custom compilation flags.
          alias("hasFeature", $.simple_identifier),
          alias("hasAttribute", $.simple_identifier),
          seq("hasFeature", "(", $.simple_identifier, ")"),
          seq("hasAttribute", "(", $.simple_identifier, ")"),
          $.boolean_literal,
          $.simple_identifier,
          seq("(", $._compilation_condition, ")"),
          seq("!", $._compilation_condition),
          seq(
            $._compilation_condition,
            $._conjunction_operator,
            $._compilation_condition
          ),
          seq(
            $._compilation_condition,
            $._disjunction_operator,
            $._compilation_condition
          )
        )
      ),
    diagnostic: ($) =>
      prec(
        PRECS.comment,
        seq(
          $._hash_symbol,
          choice(
            // Using regexes here, rather than actually validating the string literal, because complex string literals
            // cannot be used inside `token()` and we need that to ensure we get the right precedence.
            /error([^\r\n]*)/,
            /warning([^\r\n]*)/,
            /sourceLocation([^\r\n]*)/
          )
        )
      ),
    // Dumping ground for any nodes that used to exist in the grammar, but have since been removed for whatever
    // reason.
    // Neovim applies updates non-atomically to the parser and the queries. Meanwhile, `tree-sitter` rejects any query
    // that contains any unrecognized nodes. Putting those two facts together, we see that we must never remove nodes
    // that once existed.
    unused_for_backward_compatibility: ($) =>
      choice(alias("unused1", "try?"), alias("unused2", "try!")),
  },
});

function accessors($) {
  return repeat1(choice($._accessor, if_config_block($, "accessor")));
}

function observers($) {
  return repeat1(choice($._observer, if_config_block($, "observer")));
}

function accessor_requirements($) {
  return repeat1(
    choice(
      $.getter_specifier,
      $.setter_specifier,
      if_config_block($, "accessor_requirement")
    )
  );
}

function precedence_group_attributes($) {
  return repeat1(
    choice(
      $.precedence_group_attribute,
      if_config_block($, "precedence_group_attribute")
    )
  );
}

function operator_body_items($) {
  return repeat1(
    choice(
      $.simple_identifier,
      $._basic_literal,
      if_config_block($, "operator_body")
    )
  );
}

// A statement in a body whose `#if` blocks are those of `name`.
function local_statement($, name) {
  return choice(if_config_block($, name), first_local_statement($, name));
}

function first_local_statement($, name) {
  return choice(
    $._unconditional_local_statement,
    // An `if` or `switch` ends without a `_semi` ahead of an `#if` on the next line.
    seq($._braced_statement_and_marker, if_config_block($, name)),
    // So does a `return` or `yield`, while any other `#` there (`#isolation`) may begin its operand. The scanner would
    // have to emit a `_semi` before knowing which it is.
    prec(
      PRECS.bare_control_transfer,
      seq(
        alias($._bare_control_transfer, $.control_transfer_statement),
        if_config_block($, name)
      )
    ),
    $._bare_control_transfer_and_declaration
  );
}

// The statements after the first in a body.
function next_statements($, statement) {
  return repeat(seq(statement_end($), statement));
}

function statement_end($) {
  return choice(
    $._semi,
    // `while a { }` NEWLINE `{ }` is one loop whose condition ends in a closure, as Swift reads it.
    prec.dynamic(-12, $._implicit_semi_before_brace)
  );
}

function branch_statements($, statement) {
  return choice(
    seq(
      repeat1(seq(statement, statement_end($))),
      optional(alias($._bare_control_transfer, $.control_transfer_statement))
    ),
    alias($._bare_control_transfer, $.control_transfer_statement)
  );
}

// An `#if` block in the body that `name` stands for (see `if_config_rules`), or a directive of one that is not grouped.
function if_config_block($, name) {
  return choice(
    alias($[`_${name}_if_config`], $.if_config_block),
    alias($._empty_if_config, $.if_config_block),
    alias($._flat_directive, $.directive)
  );
}

function if_config_branch($, clause) {
  return field("branch", alias($[clause], $.if_config_clause));
}

// An `#if` block that has an `#if` token of its own, by which the scanner tells what its branches hold.
function distinct_if_config_rules(name, if_directive, content) {
  return {
    [`_${name}_if_config`]: ($) =>
      seq(
        if_config_branch($, `_${name}_if_clause`),
        repeat(if_config_branch($, `_${name}_else_clause`)),
        alias($._endif_directive, $.directive)
      ),
    [`_${name}_if_clause`]: ($) =>
      seq(alias($[if_directive], $.directive), optional(content($))),
    [`_${name}_else_clause`]: ($) =>
      seq(alias($._else_directive, $.directive), optional(content($))),
  };
}

// Until something is read in one of its branches, any other `#if` could be around whatever may come next. So its first
// branches, if they are empty, are the same rules in every scope.
function empty_branch_rules() {
  return {
    _leading_branches: ($) =>
      choice(
        if_config_branch($, "_leading_if_clause"),
        seq($._leading_branches, if_config_branch($, "_blank_else_clause"))
      ),
    _leading_if_clause: ($) => alias($._if_directive, $.directive),
    _blank_else_clause: ($) => alias($._else_directive, $.directive),
  };
}

// An `#if` block whose branches hold `content`, the statements or members of one kind of body. Each branch is read as
// the body itself would be. `after` is what the branches before the first with `content` may hold instead.
function if_config_rules(name, content, { after = [] } = {}) {
  const branches = `_${name}_branches`;
  return {
    [`_${name}_if_config`]: ($) =>
      seq($[branches], alias($._endif_directive, $.directive)),
    [branches]: ($) =>
      choice(
        if_config_branch($, `_${name}_if_clause`),
        seq(
          choice(
            $._leading_branches,
            $[branches],
            ...after.map((other) => $[`_${other}_branches`])
          ),
          if_config_branch($, `_${name}_else_clause`)
        ),
        seq(
          $[branches],
          choice(
            if_config_branch($, "_blank_else_clause"),
            ...after.map((other) =>
              if_config_branch($, `_${other}_else_clause`)
            )
          )
        )
      ),
    [`_${name}_if_clause`]: ($) =>
      seq(alias($._if_directive, $.directive), content($)),
    [`_${name}_else_clause`]: ($) =>
      seq(alias($._else_directive, $.directive), content($)),
  };
}

// The braces of a property may hold statements, accessors or observers. Until the first of these is read, an `#if` in
// them may too, so each of its branches is read as the braces themselves are.
function undecided_if_config_rules() {
  const block = ($, name) => alias($[`_${name}_if_config`], $.if_config_block);
  const first_statement = ($) =>
    choice(
      first_local_statement($, "local"),
      block($, "undecided_statement"),
      block($, "call")
    );
  const nested = "undecided_empty";
  return {
    // Blocks with nothing in them, which decide nothing.
    _undecided_empty_if_configs: ($) =>
      seq(
        repeat1(
          seq(
            choice(block($, "empty"), alias($._flat_directive, $.directive)),
            optional($._semi)
          )
        ),
        optional($._after_directive_marker)
      ),
    ...if_config_rules(nested, ($) => $._undecided_empty_if_configs),
    _undecided_statements: ($) =>
      choice(
        $._undecided_empty_if_configs,
        seq(
          optional($._undecided_empty_if_configs),
          first_statement($),
          next_statements($, $._local_statement),
          optional($._semi)
        )
      ),
    _undecided_branch_statements: ($) =>
      seq(
        optional($._undecided_empty_if_configs),
        choice(
          seq(first_statement($), $._semi, optional($._branch_statements)),
          alias($._bare_control_transfer, $.control_transfer_statement)
        )
      ),
    _undecided_accessors: ($) =>
      choice(
        seq(
          optional($._undecided_empty_if_configs),
          choice($._accessor, block($, "undecided_accessor")),
          optional(accessors($))
        ),
        seq(optional($._undecided_empty_if_configs), $._accessor_marker)
      ),
    _undecided_observers: ($) =>
      seq(
        optional($._undecided_empty_if_configs),
        choice(
          seq(
            choice($._observer, block($, "undecided_observer")),
            optional(observers($))
          ),
          $._accessor_marker
        )
      ),
    ...if_config_rules(
      "undecided_statement",
      ($) => $._undecided_branch_statements,
      { after: [nested] }
    ),
    ...if_config_rules("undecided_accessor", ($) => $._undecided_accessors, {
      after: [nested, "undecided_statement"],
    }),
    ...if_config_rules("undecided_observer", ($) => $._undecided_observers, {
      after: [nested],
    }),
  };
}

// The operators whose last operand is `last($)`.
function operator_rules(last, names) {
  const binary = ($, precedence, operator) =>
    prec.left(
      precedence,
      seq(
        field("lhs", $._expression),
        field("op", operator),
        field("rhs", last($))
      )
    );
  const rules = {
    multiplicative_expression: ($) =>
      binary($, PRECS.multiplication, $._multiplicative_operator),
    additive_expression: ($) => binary($, PRECS.addition, $._additive_operator),
    infix_expression: ($) =>
      binary(
        $,
        PRECS.infix_operations,
        seq(optional($._infix_operator_marker), $.custom_operator)
      ),
    // The dynamic precedence prefers the angle brackets of `a<b> { }` around generic arguments.
    comparison_expression: ($) =>
      prec.dynamic(-6, binary($, PRECS.comparison, $._comparison_operator)),
    equality_expression: ($) => binary($, PRECS.equality, $._equality_operator),
    conjunction_expression: ($) =>
      binary($, PRECS.conjunction, $._conjunction_operator),
    disjunction_expression: ($) =>
      binary($, PRECS.disjunction, $._disjunction_operator),
    // One node, three of Swift's precedence groups: `&` multiplies, `|` and `^` add, and `<<`
    // and `>>` shift, above both.
    bitwise_operation: ($) =>
      choice(
        binary($, PRECS.bitwise_shift, choice("<<", ">>")),
        binary($, PRECS.multiplication, "&"),
        binary($, PRECS.addition, choice("|", "^"))
      ),
    range_expression: ($) =>
      prec.right(
        PRECS.range,
        seq(
          field("start", $._expression),
          field("op", $._range_operator),
          field("end", last($))
        )
      ),
    // The operand is what follows the operator as a whole: `..<a == b`.
    open_start_range_expression: ($) =>
      prec.right(
        PRECS.range,
        seq(
          $._range_operator,
          optional($._unsafe_name_marker),
          prec.right(PRECS.range_suffix, field("end", last($)))
        )
      ),
    assignment: ($) =>
      prec.left(
        PRECS.assignment,
        seq(
          field("target", $.directly_assignable_expression),
          field("operator", $._assignment_and_operator),
          field("result", last($))
        )
      ),
    nil_coalescing_expression: ($) =>
      prec.right(
        PRECS.nil_coalescing,
        seq(
          field("value", $._expression),
          $._nil_coalescing_operator,
          field("if_nil", last($))
        )
      ),
    ternary_expression: ($) =>
      prec.right(
        PRECS.ternary,
        seq(
          field("condition", $._expression),
          $._quest,
          field("if_true", $._expression),
          ":",
          field("if_false", last($))
        )
      ),
  };
  return names
    ? Object.fromEntries(names.map((name) => [name, rules[name]]))
    : rules;
}

// Rules for `try`, `await` or `unsafe`, alone or as the last operand of a binary operator or a ternary (`a && try b`),
// ahead of a block. The operand is any expression. At a `{` the parser follows both readings, a trailing closure and
// the block, and only the right one parses to the end: `if try f { }` has no other body, and `if try f { 1 } { 2 }` has
// one. The trees are those of the plain rules.
function effect_rules(
  suffix,
  {
    effect_precedence = PRECS.effect_before_block,
    unsafe_before_brace,
    effect_dynamic = 1,
    direct,
    types,
  }
) {
  const last = ($) => $["_effect" + suffix];
  const operand = ($) => choice(whole_value($), last($), ...direct($));
  // The dynamic precedence prefers the reading where the operator takes everything after it, `try (f().x)` over
  // `(try f()).x`.
  const effect = (
    $,
    operator,
    { precedence, dynamic } = {
      precedence: effect_precedence,
      dynamic: effect_dynamic,
    }
  ) =>
    prec.dynamic(
      dynamic,
      prec(precedence, seq(operator, field("expr", operand($))))
    );
  const rules = {
    try_expression: ($) => effect($, $.try_operator),
    await_expression: ($) => effect($, $._await_operator),
    unsafe_expression: ($) =>
      choice(
        effect($, $._unsafe_operator),
        effect($, $._unsafe_operator_before_brace, unsafe_before_brace)
      ),
    ...operator_rules(last),
  };
  const hidden = (name) =>
    "_" + name.replace(/_(expression|operation)$/, "") + suffix;
  return {
    ["_effect" + suffix]: ($) =>
      choice(
        ...Object.keys(rules).map((name) => alias($[hidden(name)], $[name])),
        ...types($)
      ),
    ...Object.fromEntries(
      Object.entries(rules).map(([name, rule]) => [hidden(name), rule])
    ),
  };
}

function member_of(target, suffix) {
  return seq(field("target", target), field("suffix", suffix));
}

function member_name($) {
  return alias($._member_name_suffix, $.navigation_suffix);
}

function tuple_index($) {
  return alias($._tuple_index_suffix, $.navigation_suffix);
}

// Arguments, with closures after them or without.
function suffix_with_closures($, args) {
  return prec(
    PRECS.call_suffix,
    choice(args, prec.dynamic(3, seq(args, $._fn_call_lambda_arguments)))
  );
}

function constructor_of(type, suffix) {
  return seq(field("constructed_type", type), suffix);
}

// `.a.0.b<T>`, as far as the generic arguments.
function specialized_implicit_member($) {
  return seq(
    field(
      "target",
      alias($._implicit_member_value_chain, $.navigation_expression)
    ),
    $.type_arguments
  );
}

function cast($, precedence, operand_name, operand, operator) {
  const type = seq(
    operator,
    field("type", choice($._type, $._cast_type)),
    optional($._not_callable_marker)
  );
  return choice(
    prec.left(precedence, seq(field(operand_name, operand), type)),
    seq(
      field(operand_name, $._async_before_cast),
      $._implicit_semi_before_brace,
      type
    )
  );
}

function effect(operator, operand) {
  return prec.right(PRECS.effect, seq(operator, field("expr", operand)));
}

// The rules for an operand made of one of `root` and the members, calls and postfix operators after it: `name` itself,
// and one hidden rule for each kind of suffix. The one for calls, `name` with `_call` after it, is given apart, as each
// operand takes different ones.
function postfix_chain(name, root, { takes_closures = true } = {}) {
  // Without closures, the chain is preferred to the general rules for the same suffixes, and the scanner is told that a
  // brace after it is no argument.
  const end = ($) => (takes_closures ? [] : [optional($._not_callable_marker)]);
  const member = ($) => alias($[name + "_member"], $.navigation_expression);
  return {
    [name]: ($) =>
      choice(
        ...root($),
        member($),
        alias($[name + "_call"], $.call_expression),
        alias($[name + "_postfix"], $.postfix_expression),
        $[name + "_optional"]
      ),
    [name + "_optional"]: ($) =>
      prec(
        PRECS.navigation,
        seq($[name], alias($._immediate_quest, "?"), ...end($))
      ),
    [name + "_member"]: ($) =>
      prec.left(
        PRECS.navigation,
        seq(
          field("target", $[name]),
          field("suffix", $.navigation_suffix),
          ...end($)
        )
      ),
    [name + "_postfix"]: ($) =>
      prec.left(
        PRECS.navigation,
        seq(
          field("target", $[name]),
          field(
            "operation",
            takes_closures ? $._postfix_unary_operator : $.bang
          ),
          ...end($)
        )
      ),
  };
}

// A name as an expression that may come directly before a block. The scanner reads `unsafe` differently there. Inlined
// so that it adds no reduction.
function expression_name($) {
  return choice(
    $.simple_identifier,
    prec.dynamic(-9, alias($._unsafe_name_before_brace, $.simple_identifier)),
    $.scoped_identifier
  );
}

// `a` or `a.b` in `.a.b`. Inlined, like the one below, so that it adds no reduction.
function implicit_member_name($) {
  return choice(
    $.simple_identifier,
    $.scoped_identifier,
    alias($._implicit_member_chain, $.navigation_expression)
  );
}

// `a.0` or `a?` in `.a.0.b`.
function implicit_member_value($) {
  return choice(
    $.boolean_literal,
    $.nil_literal,
    $.self_expression,
    alias($._implicit_member_value_chain, $.navigation_expression),
    $._implicit_member_optional
  );
}

// An `if` or `switch` gives a value only where nothing follows it: `if a { 1 } == b { 2 }` passes a closure to `a`. The
// dynamic precedence says the same for `if f { 1 } { 2 }`.
function whole_value($) {
  return choice(
    $._expression,
    prec.dynamic(-6, $.if_statement),
    $.switch_statement
  );
}

function trailing_closures($) {
  return seq(labeled_closures($), optional($._trailing_closure_marker));
}

function labeled_closures($) {
  return sep1($.lambda_literal, seq(field("name", $.simple_identifier), ":"));
}

// The closures of a call that has no other arguments. A brace on the next line starts a new statement.
function closures_only_suffix($) {
  return seq(
    alias($._call_suffix_closures_only, $.call_suffix),
    optional($._not_callable_marker)
  );
}

function closures_only_call($, dynamic, ...callees) {
  return prec.dynamic(
    DYNAMIC_PRECS.call + dynamic,
    seq(choice(...callees), closures_only_suffix($))
  );
}

// An expression pattern with no value of its own: `if case a, b { }`, or `if case try a = b { }`, whose pattern takes
// all. Not at the end of the conditions, where a `{` would open the block rather than a closure in the pattern. The
// dynamic precedence keeps the `=` out of the pattern where it can be the binding's own.
function unbound_expression_pattern($, keyword) {
  return prec.dynamic(
    -30000,
    seq(
      keyword,
      $._expression_pattern,
      optional($._quest),
      optional($.type_annotation),
      optional($.where_clause)
    )
  );
}

function expression_pattern_binding($, value) {
  return seq(
    "case",
    choice(
      seq(
        $._expression_pattern,
        optional($._quest),
        optional($.type_annotation)
      ),
      $._effect_pattern
    ),
    $._equal_sign,
    value,
    optional($.where_clause)
  );
}

function condition_list($, end) {
  return sep1(
    seq(
      repeat(seq(field("condition", $._unbound_expression_pattern), ",")),
      choice(
        seq(field("condition", $._if_condition_sequence_item), end),
        field("condition", $._final_expression_pattern)
      )
    ),
    ","
  );
}

function key_path_root($) {
  return choice(
    seq(
      "\\",
      optional(
        choice(
          seq(optional($.module_selector), $._key_path_type_name),
          $.array_type,
          $.dictionary_type
        )
      )
    ),
    prec.dynamic(
      20,
      seq("\\", optional($.module_selector), $._generic_type_name)
    )
  );
}

function operator_prefix($, operator) {
  return seq(
    field("operation", operator),
    optional($._unsafe_name_marker),
    field("target", prefix_target($))
  );
}

function member($) {
  return choice(
    $.navigation_expression,
    alias($._key_path_value_member, $.navigation_expression)
  );
}

// Between a condition or the like and its block.
function before_block($) {
  return choice(
    $._before_block_marker,
    // The dynamic precedence is for `if f() { }` NEWLINE `{ }.a / unsafe {` NEWLINE, one condition, where `unsafe` is a
    // name.
    optional(prec.dynamic(5, $._line_end_brace_marker))
  );
}

// What a prefix operator applies to. Inlined (not a rule of its own) so that it adds no reduction.
function prefix_target($) {
  return choice($._expression, alias(choice("if", "switch"), $._expression));
}

function sep1(rule, separator) {
  return seq(rule, repeat(seq(separator, rule)));
}
function sep1Opt(rule, separator) {
  return seq(rule, repeat(seq(separator, rule)), optional(separator));
}

function tree_sitter_version_supports_emoji() {
  try {
    return (
      TREE_SITTER_CLI_VERSION_MAJOR > 0 ||
      TREE_SITTER_CLI_VERSION_MINOR > 20 ||
      TREE_SITTER_CLI_VERSION_PATCH >= 5
    );
  } catch (err) {
    if (err instanceof ReferenceError) {
      return false;
    } else {
      throw err;
    }
  }
}

function tuple_element($) {
  return seq(
    optional(seq(field("name", $.simple_identifier), ":")),
    field("value", $._expression)
  );
}

function self_member($) {
  return seq(
    alias("self", $.simple_identifier),
    optional($._not_generic_marker)
  );
}

function self_type($) {
  return seq(alias("self", $.type_identifier), optional($._not_generic_marker));
}

// The types that outweigh the same text as a value: see `_weighted_type`. As tightly as the other types, so that the
// parser follows both.
function value_unlike_type($) {
  return prec(
    PRECS.ty,
    prec.dynamic(
      3,
      field(
        "name",
        choice(
          $.function_type,
          alias($._optional_generic_type, $.optional_type)
        )
      )
    )
  );
}

// In `var a = b<C> { didSet { } }` the braces are observers, unless something follows them that continues the value.
function closures_like_observers($, suffix) {
  return prec.dynamic(
    -40,
    seq(
      $._generic_arguments_end,
      $._observers_marker,
      alias($._call_suffix_closures_only, suffix),
      optional($._not_callable_marker)
    )
  );
}

// `f(x)`, and `f(x).b<C>(y)`. Where the member's target is a name, `x.b<C>(y)` constructs a type and that reading is
// preferred.
function calls_with($, dynamic, suffix) {
  return [
    prec(
      PRECS.call_with_arguments,
      prec.dynamic(dynamic, seq($._expression, suffix))
    ),
    prec.dynamic(dynamic, seq(member($), $.type_arguments, suffix)),
  ];
}
