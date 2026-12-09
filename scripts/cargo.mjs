// Ships an island's big files: everything in islands/<slug>/downloads/ goes to Cloudflare R2 under
// the SHA-256 of its contents, and islands/<slug>/downloads.toml lists them for the app, which
// downloads them the first time the island is opened.
//
//   node scripts/cargo.mjs <slug>
//
// Files R2 already has are skipped. It refuses to take the bucket past 8 GB: R2's first 10 GB are
// free, and nothing on Cloudflare may ever cost the owner money. Uploading needs Wrangler signed in
// (`npx wrangler login` in server/).

import { createHash } from "node:crypto";
import { execFileSync } from "node:child_process";
import { createReadStream, existsSync, readdirSync, readFileSync, statSync, writeFileSync } from "node:fs";
import { dirname, join, relative, sep } from "node:path";
import { fileURLToPath } from "node:url";

const kBucket = "archipelago-assets";
const kMostBytes = 8 * 1024 ** 3;

const root = join(dirname(fileURLToPath(import.meta.url)), "..");
const slug = process.argv[2];
if (!slug) fail("Usage: node scripts/cargo.mjs <island slug>");
const island = join(root, "islands", slug);
const folder = join(island, "downloads");
if (!existsSync(folder)) fail(`islands/${slug}/downloads/ doesn't exist: put the island's big files there first.`);

// Where the app downloads from, as the full build says.
const build = JSON.parse(readFileSync(join(root, "builds", "archipelago.json"), "utf8"));
if (!build.cargo) fail('builds/archipelago.json has no "cargo" address.');

const wrangler = join(root, "server", "node_modules", "wrangler", "bin", "wrangler.js");
if (!existsSync(wrangler)) fail("Wrangler isn't installed: run `npm install` in server/.");
function runWrangler(...args) {
  return execFileSync(process.execPath, [wrangler, ...args], {
    cwd: join(root, "server"),
    encoding: "utf8",
    stdio: ["ignore", "pipe", "inherit"],
  });
}

function fail(message) {
  console.error(message);
  process.exit(1);
}

function filesIn(directory) {
  return readdirSync(directory, { withFileTypes: true }).flatMap((entry) => {
    const path = join(directory, entry.name);
    return entry.isDirectory() ? filesIn(path) : [path];
  });
}

function sha256(path) {
  return new Promise((resolve, reject) => {
    const hash = createHash("sha256");
    createReadStream(path).on("data", (chunk) => hash.update(chunk)).on("end", () => resolve(hash.digest("hex"))).on("error", reject);
  });
}

async function stored(hash) {
  const response = await fetch(`${build.cargo}/cargo/${hash}`, { method: "HEAD" });
  if (response.status === 404) return false;
  if (!response.ok) fail(`Asking ${build.cargo} for ${hash} got HTTP ${response.status}.`);
  return true;
}

// The bucket's size as Wrangler reports it, such as "31.5 MB", counting each unit as a power of
// 1024 so that a doubt errs toward more.
function bucketBytes() {
  const info = JSON.parse(runWrangler("r2", "bucket", "info", kBucket, "--json"));
  const match = /^([\d.]+)\s*([KMGT]?)i?B$/.exec(info.bucket_size.trim());
  if (!match) fail(`Wrangler gave the bucket's size as "${info.bucket_size}", which this tool can't read.`);
  return Number(match[1]) * 1024 ** " KMGT".indexOf(match[2] || " ");
}

const files = [];
for (const path of filesIn(folder).sort()) {
  const listed = relative(folder, path).split(sep).join("/");
  if (/["\\\n]/.test(listed)) fail(`"${listed}": a downloaded file's name can't hold quotes, backslashes or line breaks.`);
  files.push({ path, listed, size: statSync(path).size, hash: await sha256(path) });
}
if (files.length === 0) fail(`islands/${slug}/downloads/ is empty.`);

const missing = [];
for (const file of files) if (!(await stored(file.hash))) missing.push(file);
const adding = missing.reduce((sum, file) => sum + file.size, 0);
if (missing.length > 0) {
  const now = bucketBytes();
  if (now + adding > kMostBytes) {
    fail(`Refusing: the bucket holds ${(now / 1e9).toFixed(2)} GB, and adding ${(adding / 1e9).toFixed(2)} GB would pass 8 GB. ` +
         "Free space by deleting files no released version lists.");
  }
}
for (const file of missing) {
  console.log(`Uploading ${file.listed} (${(file.size / 1e6).toFixed(1)} MB)`);
  runWrangler("r2", "object", "put", `${kBucket}/${file.hash}`, "--file", file.path, "--remote",
              "--content-type", "application/octet-stream");
  if (!(await stored(file.hash))) fail(`${file.listed} was uploaded, but ${build.cargo} doesn't have it.`);
}

const manifest = [
  "# The files this island downloads the first time it's opened, rather than keeping in git: its",
  "# downloads/ folder as R2 holds it. Written by scripts/cargo.mjs, so don't edit it by hand.",
  ...files.flatMap((file) => ["", "[[file]]", `path = "${file.listed}"`, `sha256 = "${file.hash}"`, `size = ${file.size}`]),
  "",
].join("\n");
writeFileSync(join(island, "downloads.toml"), manifest);
console.log(`${files.length} file(s) listed in islands/${slug}/downloads.toml; ${missing.length} uploaded.`);
