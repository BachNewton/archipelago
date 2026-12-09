# Server

The Cloudflare Worker `archipelago`, at https://archipelago.shipwright-studios.workers.dev,
in TypeScript. It serves islands' downloads from the R2 bucket `archipelago-assets`: `GET` or
`HEAD /cargo/<sha256>`. It's where finding players, turn-based games and saves will go too.

- Deploy with `npm run deploy` here (after `npm install`); `npm run check` type-checks it.
  Wrangler must be signed in to the owner's account (`npx wrangler login`).
- The bucket stays private: the Worker is the only way in, which is what keeps R2 inside its
  free amounts (see the root `CLAUDE.md`). Never give it an r2.dev address or a custom domain.
- A stored file is named by the hash of its contents, so it never changes; old ones stay for
  copies of the app that still list them.
