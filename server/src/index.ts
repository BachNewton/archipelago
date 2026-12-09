// Serves islands' downloads: GET (or HEAD) /cargo/<sha256> answers with the file of that hash.
// A file's name is the hash of its contents, so what a name points to never changes, and
// anything may keep it forever.

interface Env {
  CARGO: R2Bucket;
}

const kFile = /^\/cargo\/([0-9a-f]{64})$/;

export default {
  async fetch(request: Request, env: Env): Promise<Response> {
    const match = kFile.exec(new URL(request.url).pathname);
    if (!match) return new Response("Not found\n", { status: 404 });
    if (request.method !== "GET" && request.method !== "HEAD") {
      return new Response("Only GET and HEAD\n", { status: 405, headers: { Allow: "GET, HEAD" } });
    }
    const key = match[1];
    const file = request.method === "GET" ? await env.CARGO.get(key) : null;
    const object = file ?? (request.method === "HEAD" ? await env.CARGO.head(key) : null);
    if (!object) return new Response("Not found\n", { status: 404 });
    const headers = new Headers({
      "Content-Type": "application/octet-stream",
      "Content-Length": String(object.size),
      "Cache-Control": "public, max-age=31536000, immutable",
      ETag: object.httpEtag,
    });
    return new Response(file ? file.body : null, { headers });
  },
};
