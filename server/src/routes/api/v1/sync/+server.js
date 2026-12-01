import { json } from '@sveltejs/kit';
import { getDb } from '$lib/server/db.js';
import { applySync, authenticate, parseAuth, parseSnapshot, SyncError } from '$lib/server/sync.js';
import { deviceLimiter } from '$lib/server/ratelimit.js';
import { errorResponse, limitIp, publicBase, readJson } from '$lib/server/http.js';

// POST /api/v1/sync -- a board uploads its Pokedex.
//   X-Device-Id: <12 hex>   Authorization: Bearer <32 hex>
// The first upload from an id registers it; every later one must carry the
// same secret. The stored dex is the union of everything ever sent.
export async function POST(event) {
  try {
    limitIp(event);
    const auth = parseAuth(event.request.headers);
    const snap = parseSnapshot(await readJson(event.request));
    const db = getDb();
    // Prove the identity BEFORE spending the per-device allowance, so a
    // stranger who knows a MAC cannot use up somebody else's.
    authenticate(db, auth);
    if (!deviceLimiter.take(auth.id))
      throw Object.assign(new SyncError(429, 'too many syncs'), { retry: deviceLimiter.retryAfter(auth.id) });
    const res = applySync(db, auth, snap);
    return json({ ...res, url: `${publicBase(event.url)}/d/${res.shareCode}` });
  } catch (e) {
    if (e instanceof SyncError && e.status === 429)
      return json({ error: e.message }, { status: 429, headers: { 'retry-after': String(e.retry || 60) } });
    return errorResponse(e);
  }
}
