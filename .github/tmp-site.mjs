import https from "node:https"; import fs from "node:fs"; import { execFileSync } from "node:child_process"; import { pathToFileURL } from "node:url";
const [mode, root] = process.argv.slice(2);
fs.writeFileSync("web/package.json", '{"type":"module"}');
const { default: worker, mirror } = await import(pathToFileURL("web/updates/src/worker.js"));
const m = new Map(), c = new Map();
const FILES = {
  async get(k) { const b = m.get(k); return b && { json: async () => JSON.parse(b), body: b, size: b.length, httpEtag: '"x"' }; },
  async put(k, v) { m.set(k, Buffer.from(await new Response(v).arrayBuffer())); },
};
globalThis.caches = { default: { match: async (k) => c.get(k)?.clone(), put: async (k, r) => void c.set(k, r) } };
const env = { SOURCES: "github,r2", RELEASES_REPO: "VI-MP/VI-MP", GITHUB_TOKEN: process.env.GITHUB_TOKEN, FILES };
if (mode !== "worker") {
  await mirror(env);
  const tag = "v0.3.8", sums = `${tag}/SHA256SUMS.txt`;
  fs.writeFileSync(`${root}/s`, m.get(sums));
  execFileSync("openssl", ["pkeyutl", "-sign", "-rawin", "-inkey", `${root}/key.pem`, "-in", `${root}/s`, "-out", `${root}/sig`]);
  m.set(sums + ".sig", Buffer.from(fs.readFileSync(`${root}/sig`).toString("hex")));
  if (mode === "forged") m.set(sums, Buffer.concat([m.get(sums), Buffer.from("x")]));
  env.SOURCES = "r2";
}
https.createServer({ key: fs.readFileSync(`${root}/tls.key`), cert: fs.readFileSync(`${root}/tls.crt`) }, async (q, s) => {
  const r = await worker.fetch(new Request("https://updates.vimp.app" + q.url), env, { waitUntil() {} });
  console.log(q.method, q.url, r.status);
  s.writeHead(r.status, Object.fromEntries(r.headers)); s.end(Buffer.from(await r.arrayBuffer()));
}).listen(443, "127.0.0.1", () => console.log("ready"));
