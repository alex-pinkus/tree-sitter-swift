{
  "variables": {
    # A checkout of the repository generates the parser as part of the build. An installed package already has
    # `src/parser.c`, and npm hoists `tree-sitter-cli` out of reach of the paths below, so it only compiles.
    "needs_generate": "<!(node -p \"const fs = require('fs'); !fs.existsSync('src/parser.c') || fs.existsSync('node_modules/tree-sitter-cli')\")",
  },
  "targets": [
    {
      "target_name": "tree_sitter_swift_binding",
      "dependencies": [
        "<!(node -p \"require('node-addon-api').targets\"):node_addon_api_except",
      ],
      "include_dirs": [
        "src",
      ],
      "sources": [
        "bindings/node/binding.cc",
        "src/parser.c",
        # NOTE: if your language has an external scanner, add it here.
        "src/scanner.c",
      ],
      "cflags_c": [
        "-std=c11",
      ],
      "conditions": [
        ["needs_generate=='true'", {
          "actions": [
              {
    	      "action_name": "wait_for_tree_sitter",
    	      "action": ["node", "scripts/wait-for-tree-sitter.js"],
    	      "inputs": [],
    	      "outputs": ["node_modules/tree-sitter-cli"]
    	  },
              {
    	      "action_name": "generate_header_files",
    	      "inputs": [
    	          "grammar.js",
    		  "node_modules/tree-sitter-cli"
    	      ],
    	      "outputs": [
    	          "src/grammar.json",
    		  "src/node-types.json",
    		  "src/parser.c",
    		  "src/tree_sitter",
    	      ],
    	      "action": ["node", "scripts/generate-parser.js"],
    	  }
          ]
        }]
      ]
    }
  ]
}
