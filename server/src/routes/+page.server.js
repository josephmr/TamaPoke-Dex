import { redirect } from '@sveltejs/kit';
import { normalizeCode, formatCode } from '$lib/server/sync.js';

// The landing page's "view a Pokedex" box is a plain GET form: ?code=...
export function load({ url }) {
  const raw = url.searchParams.get('code');
  if (raw == null) return { bad: false };
  const code = normalizeCode(raw);
  if (code) redirect(303, `/d/${formatCode(code)}`);
  return { bad: true, tried: raw.slice(0, 20) };
}
