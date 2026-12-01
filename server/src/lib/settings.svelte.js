// Viewer preferences, shared by every page and kept in localStorage.
//
// Add a future setting in three places: DEFAULTS, a check in clean(), and a
// control in Settings.svelte. The server never writes this state; pages render
// with DEFAULTS and the browser applies the stored values after it loads.
import { browser } from '$app/environment';

const KEY = 'tamapoke.settings';

// The languages dex.json carries species names for.
export const LANGS = [
  ['en', 'English'],
  ['de', 'Deutsch'],
  ['fr', 'Français']
];

const DEFAULTS = { lang: 'en' };

export const settings = $state({ ...DEFAULTS });

// Keep only known keys with valid values, so a stale or hand-edited entry
// cannot put the page in a state it cannot draw.
function clean(raw) {
  const out = {};
  if (raw && typeof raw === 'object') {
    if (LANGS.some(([k]) => k === raw.lang)) out.lang = raw.lang;
  }
  return out;
}

export function loadSettings() {
  if (!browser) return;
  try {
    Object.assign(settings, clean(JSON.parse(localStorage.getItem(KEY) || 'null')));
  } catch {}
}

export function saveSettings() {
  if (!browser) return;
  try {
    localStorage.setItem(KEY, JSON.stringify(settings));
  } catch {}
}
