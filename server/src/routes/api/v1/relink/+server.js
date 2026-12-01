import { json } from '@sveltejs/kit';
import { getDb } from '$lib/server/db.js';
import { parseAuth, relink, SyncError } from '$lib/server/sync.js';
import { deviceLimiter } from '$lib/server/ratelimit.js';
import { errorResponse, limitIp, publicBase } from '$lib/server/http.js';

// POST /api/v1/relink -- issue a new share code; the old link stops working.
// Same credentials as /sync. Never registers a device.
export async function POST(event) {
  try {
    limitIp(event);
    const auth = parseAuth(event.request.headers);
    const db = getDb();
    const res = relink(db, auth);
    deviceLimiter.take(auth.id);
    return json({ ...res, url: `${publicBase(event.url)}/d/${res.shareCode}` });
  } catch (e) {
    if (e instanceof SyncError && e.status === 429)
      return json({ error: e.message }, { status: 429, headers: { 'retry-after': '60' } });
    return errorResponse(e);
  }
}
