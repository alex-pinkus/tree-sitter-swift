//! This crate provides Swift language support for the [tree-sitter][] parsing library.
//!
//! Typically, you will use the [language][language func] function to add this language to a
//! tree-sitter [Parser][], and then use the parser to parse some code:
//!
//! ```
//! let code = r#"
//! "#;
//! let mut parser = tree_sitter::Parser::new();
//! let language = tree_sitter_swift::LANGUAGE;
//! parser
//!     .set_language(&language.into())
//!     .expect("Error loading Swift parser");
//! let tree = parser.parse(code, None).unwrap();
//! assert!(!tree.root_node().has_error());
//! ```
//!
//! [Language]: https://docs.rs/tree-sitter/*/tree_sitter/struct.Language.html
//! [language func]: fn.language.html
//! [Parser]: https://docs.rs/tree-sitter/*/tree_sitter/struct.Parser.html
//! [tree-sitter]: https://tree-sitter.github.io/

use tree_sitter_language::LanguageFn;

extern "C" {
    fn tree_sitter_swift() -> *const ();
}

/// The tree-sitter [`LanguageFn`] for this grammar.
pub const LANGUAGE: LanguageFn = unsafe { LanguageFn::from_raw(tree_sitter_swift) };

/// The content of the [`node-types.json`][] file for this grammar.
///
/// [`node-types.json`]: https://tree-sitter.github.io/tree-sitter/using-parsers#static-node-types
pub const NODE_TYPES: &str = include_str!("../../src/node-types.json");

pub const HIGHLIGHTS_QUERY: &str = include_str!("../../queries/highlights.scm");
pub const INJECTIONS_QUERY: &str = include_str!("../../queries/injections.scm");
pub const LOCALS_QUERY: &str = include_str!("../../queries/locals.scm");
pub const TAGS_QUERY: &str = include_str!("../../queries/tags.scm");

#[cfg(test)]
mod tests {
    #[test]
    fn test_can_load_grammar() {
        let mut parser = tree_sitter::Parser::new();
        parser
            .set_language(&super::LANGUAGE.into())
            .expect("Error loading Swift parser");
    }

    #[test]
    fn test_can_parse_basic_file() {
        let mut parser = tree_sitter::Parser::new();
        parser
            .set_language(&super::LANGUAGE.into())
            .expect("Error loading Swift parser");

        let tree = parser
            .parse("_ = \"Hello!\"\n", None)
            .expect("Unable to parse!");

        assert_eq!(
            "(source_file (assignment target: (directly_assignable_expression (simple_identifier)) result: (line_string_literal text: (line_str_text))))",
            tree.root_node().to_sexp(),
        );
    }

    #[test]
    fn test_tags_members_in_nested_if_configs() {
        let code = r#"
class Network {
  #if DEBUG
  func log() {
    #if VERBOSE
    func format() {}
    #endif
  }
  #if os(macOS)
  var port = 1
  init() {}
  #if arch(arm64)
  func connect() {}
  deinit {}
  subscript(index: Int) -> Int { index }
  #endif
  #else
  func fallback() {}
  #endif
  #endif
}

protocol Transport {
  #if DEBUG
  #if VERBOSE
  func trace()
  #endif
  #endif
}
"#;
        let language = super::LANGUAGE.into();
        let mut parser = tree_sitter::Parser::new();
        parser
            .set_language(&language)
            .expect("Error loading Swift parser");
        let tree = parser.parse(code, None).expect("Unable to parse!");
        assert!(!tree.root_node().has_error());

        let query = tree_sitter::Query::new(&language, super::TAGS_QUERY).expect("Invalid query");
        let mut cursor = tree_sitter::QueryCursor::new();
        let mut methods = Vec::new();
        let mut properties = Vec::new();
        for found in cursor.matches(&query, tree.root_node(), code.as_bytes()) {
            let mut name = "";
            let mut kind = "";
            for capture in found.captures {
                match query.capture_names()[capture.index as usize] {
                    "name" => name = &code[capture.node.byte_range()],
                    definition => kind = definition,
                }
            }
            match kind {
                "definition.method" => methods.push(name),
                "definition.property" => properties.push(name),
                _ => {}
            }
        }
        methods.sort_unstable();
        properties.dedup();

        assert_eq!(
            vec!["connect", "deinit", "fallback", "index", "init", "log", "trace"],
            methods,
        );
        assert_eq!(vec!["port"], properties);
    }
}
