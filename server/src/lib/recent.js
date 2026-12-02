// The share codes this browser has viewed, newest first, in localStorage.
//
// ONLY the codes are kept. A trainer's name and creature change whenever their
// board syncs, so RecentTrainers asks the server for them every time instead of
// trusting a copy saved here.
import { browser } from '$app/environment';

const KEY = 'tamapoke.recent';
// One more than the strip shows, so a trainer's own page still has five others.
export const KEEP = 6;
const CODE_RE = /^[2-9A-HJKMNP-Z]{4}-[2-9A-HJKMNP-Z]{4}$/;

function read() {
  if (!browser) return [];
  try {
    const raw = JSON.parse(localStorage.getItem(KEY) || '[]');
    if (!Array.isArray(raw)) return [];
    // a hand-edited or stale entry must not break the page
    return [...new Set(raw.filter((c) => typeof c === 'string' && CODE_RE.test(c)))].slice(0, KEEP);
  } catch {
    return [];
  }
}

function write(codes) {
  if (!browser) return;
  try {
    localStorage.setItem(KEY, JSON.stringify(codes.slice(0, KEEP)));
  } catch {}
}

export function recentCodes() {
  return read();
}

export function recordView(code) {
  if (!CODE_RE.test(code)) return;
  write([code, ...read().filter((c) => c !== code)]);
}

// Drops codes the server no longer knows (deleted, or relinked to a new code).
export function forget(codes) {
  if (!codes.length) return;
  write(read().filter((c) => !codes.includes(c)));
}
