const {buildSync} = require("../build/node_modules/esbuild");
buildSync({
  entryPoints: ["installer/page.mjs"],
  outfile: process.argv[2],
  nodePaths: ["build/node_modules"],
  bundle: true,
  format: "esm",
  platform: "browser",
  target: "es2022",
  minify: true,
  legalComments: "eof",
});
