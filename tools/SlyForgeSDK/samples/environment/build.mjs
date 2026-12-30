import { readFile, mkdir, writeFile } from "node:fs/promises";
import { createRequire } from "node:module";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const source = dirname(fileURLToPath(import.meta.url));
const target = resolve(process.argv[2] ?? "environment-output");
const dependencies = resolve(process.argv[3] ?? source);
const require = createRequire(import.meta.url);
const options = { paths: [dependencies] };
const { build } = require(require.resolve("esbuild", options));
const three = require.resolve("three", options);
const result = await build({
  entryPoints: [join(source, "main.js")],
  bundle: true,
  write: false,
  format: "iife",
  target: "es2022",
  minify: true,
  legalComments: "inline",
  loader: { ".glsl": "text" },
  alias: { three }
});
const license = await readFile(join(dirname(dirname(three)), "LICENSE"), "utf8");
const page = await readFile(join(source, "index.html"), "utf8");
const style = await readFile(join(source, "theme.css"), "utf8");
const script = result.outputFiles[0].text.replace(/<\/script/gi, "<\\/script");
const environment = page.replace("<!-- STYLE -->", () => "<style>" + style + "</style>")
  .replace("<!-- SCRIPT -->", () => "<script>/*\n" + license + "\n*/\n" + script + "</script>");
await mkdir(target, { recursive: true });
await writeFile(join(target, "SlyForge-Environment-Lab.html"), environment);
console.log(join(target, "SlyForge-Environment-Lab.html"));
