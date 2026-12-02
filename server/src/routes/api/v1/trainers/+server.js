import { json } from '@sveltejs/kit';
import { getDb } from '$lib/server/db.js';
import { publicSummaries } from '$lib/server/sync.js';
import { errorResponse, limitIp } from '$lib/server/http.js';

// GET /api/v1/trainers?codes=K7QM-2XRA,ABCD-EFGH -- name and current creature
// per known code, for the "recently viewed" strip. Unknown codes are omitted.
export function GET(event) {
  try {
    limitIp(event);
    const raw = (event.url.searchParams.get('codes') || '').slice(0, 200).split(',');
    return json(publicSummaries(getDb(), raw), { headers: { 'cache-control': 'public, max-age=60' } });
  } catch (e) {
    return errorResponse(e);
  }
}
