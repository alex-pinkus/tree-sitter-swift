package tree_sitter_swift

// #cgo CFLAGS: -std=c11 -fPIC
// #include "src/parser.c"
// // parser.c and scanner.c share this translation unit, and each defines its own TOKEN_COUNT.
// #undef TOKEN_COUNT
// #include "src/scanner.c"
import "C"

import "unsafe"

// Get the tree-sitter Language for this grammar.
func Language() unsafe.Pointer {
	return unsafe.Pointer(C.tree_sitter_swift())
}
