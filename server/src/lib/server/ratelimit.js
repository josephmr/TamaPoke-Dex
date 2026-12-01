// In-memory fixed-window limiter. One process serves the whole site (SQLite,
// one container), so memory is the right place; a restart simply forgets.
export function makeLimiter(max, windowMs) {
  const hits = new Map();
  return {
    // true if allowed; false if `key` has used its `max` in this window
    take(key, now = Date.now()) {
      const h = hits.get(key);
      if (!h || now - h.start >= windowMs) {
        hits.set(key, { start: now, n: 1 });
        if (hits.size > 10000) {
          for (const [k, v] of hits) if (now - v.start >= windowMs) hits.delete(k);
        }
        return true;
      }
      if (h.n >= max) return false;
      h.n++;
      return true;
    },
    retryAfter(key, now = Date.now()) {
      const h = hits.get(key);
      return h ? Math.max(1, Math.ceil((h.start + windowMs - now) / 1000)) : 1;
    },
  };
}

// Per device, applied AFTER authentication, so a stranger who knows a MAC
// cannot use up somebody else's allowance.
export const deviceLimiter = makeLimiter(4, 60_000);
// Per client address, before anything else: caps how fast new devices can be
// registered and how hard the endpoint can be hammered.
export const ipLimiter = makeLimiter(30, 60_000);
