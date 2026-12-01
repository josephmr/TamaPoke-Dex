import { error, redirect } from '@sveltejs/kit';
import { getDb } from '$lib/server/db.js';
import { normalizeCode, formatCode, publicDex } from '$lib/server/sync.js';

export function load({ params, setHeaders }) {
  const code = normalizeCode(params.code);
  if (!code) error(404, 'No Pokedex has that code.');
  // one canonical URL per code, so shared links all look the same
  if (params.code !== formatCode(code)) redirect(301, `/d/${formatCode(code)}`);
  const dex = publicDex(getDb(), code);
  if (!dex) error(404, 'No Pokedex has that code.');
  setHeaders({ 'cache-control': 'public, max-age=60' });
  return { dex };
}
