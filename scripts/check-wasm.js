// Usage: node check-wasm.js RUNTIME_DIR WASM_FILE
//
// Parses with a Wasm build of the grammar, using the `web-tree-sitter` installed in RUNTIME_DIR.
const { createRequire } = require("module");
const path = require("path");

const [runtimeDir, wasmFile] = process.argv.slice(2);
const requireRuntime = createRequire(path.resolve(runtimeDir, "index.js"));
const { Language, Parser } = requireRuntime("web-tree-sitter");

// V8 optimizes the module in the background once it is hot, and a failure there kills the process after the parse has
// already succeeded.
const OPTIMIZATION_WAIT_MS = 15000;

async function main() {
  await Parser.init();
  const parser = new Parser();
  parser.setLanguage(await Language.load(wasmFile));

  const source = 'func f(x: Int) -> String { return "\\(x + g())" }\n';
  const tree = parser.parse(source.repeat(1000));
  if (tree.rootNode.hasError) {
    throw new Error("Unexpected syntax error in the parsed source");
  }

  await new Promise((resolve) => setTimeout(resolve, OPTIMIZATION_WAIT_MS));
  console.log(`${wasmFile} works on Node ${process.version}`);
}

main().catch((error) => {
  console.error(error);
  process.exit(1);
});
