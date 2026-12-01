import { json } from '@sveltejs/kit';
import { MAX_BODY, SyncError } from './sync.js';
import { ipLimiter } from './ratelimit.js';

export function errorResponse(e) {
  if (e instanceof SyncError) return json({ error: e.message }, { status: e.status });
  console.error(e);
  return json({ error: 'internal error' }, { status: 500 });
}

export function limitIp(event) {
  let ip = 'unknown';
  try { ip = event.getClientAddress(); } catch {}
  if (!ipLimiter.take(ip)) {
    throw new SyncError(429, 'too many requests');
  }
}

// Reads at most MAX_BODY bytes of JSON; a bigger body is refused, not truncated.
export async function readJson(request) {
  const len = Number(request.headers.get('content-length') || 0);
  if (len > MAX_BODY) throw new SyncError(413, 'body too large');
  const text = await request.text();
  if (text.length > MAX_BODY) throw new SyncError(413, 'body too large');
  try {
    return JSON.parse(text);
  } catch {
    throw new SyncError(400, 'body is not JSON');
  }
}

export function publicBase(url) {
  return (process.env.PUBLIC_BASE_URL || url.origin).replace(/\/+$/, '');
}
