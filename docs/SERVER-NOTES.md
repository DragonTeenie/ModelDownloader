# Server notes (questsaber.com)

Two optional server-side fixes. The mod works without them.

1. **`assets/php/api/download_model.php`: encode the redirect URL.**
   The 302 `Location` header contains raw spaces, e.g.
   `https://questsaber.com/sabers/100481/Download/JCKIE - GalaxyFlick.whacker`.
   Running each path segment through `rawurlencode()` (keeping the `/`) gives
   `.../JCKIE%20-%20GalaxyFlick.whacker`. The download counting stays the same.

2. **`getsabers.php`, `getcyoobs.php`, `getboxes.php`: shorter caching.**
   They send `Cache-Control: public, max-age=60, stale-while-revalidate=86400`,
   so download counts and new models can be up to a day old.
   `stale-while-revalidate=300` would fix that. Keep the ETag.
