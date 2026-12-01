#!/usr/bin/env node
// Maintenance for the dex database. Run inside the container:
//   docker exec -it <container> node scripts/admin.js <command> [args]
//
//   list                    every device: id, code, trainer, caught, timeline
//                           entries since its first sync, last sync
//   reset-secret <id|code>  forget the device secret; the NEXT sync adopts a new
//                           one (for a board whose NVS was erased and lost it)
//   rotate-code <id|code>   issue a new share code; the old link stops working
//   delete <id|code>        remove the device and its dex
import { openDb } from '../src/lib/server/db.js';
import { countBits, formatCode, newShareCode, normalizeCode } from '../src/lib/server/sync.js';

const db = openDb(process.env.DATABASE_PATH || './data/tamapoke.db');
const [cmd, arg] = process.argv.slice(2);

function find(key) {
  if (!key) die('missing <id|code>');
  const id = key.toLowerCase();
  let row = db.prepare('SELECT * FROM devices WHERE id = ?').get(id);
  if (!row) {
    const code = normalizeCode(key);
    if (code) row = db.prepare('SELECT * FROM devices WHERE share_code = ?').get(code);
  }
  if (!row) die(`no device matches "${key}"`);
  return row;
}

function die(msg) {
  console.error(msg);
  process.exit(1);
}

switch (cmd) {
  case 'list': {
    const rows = db.prepare(
      `SELECT d.id, d.share_code, d.trainer, d.fw, d.last_sync_at, x.caught, x.dex_count,
              (SELECT COUNT(*) FROM dex_events e WHERE e.device_id = d.id AND e.baseline = 0) AS fresh
         FROM devices d LEFT JOIN dex x ON x.device_id = d.id ORDER BY d.last_sync_at DESC`
    ).all();
    for (const r of rows) {
      const n = r.caught ? countBits(r.caught, r.dex_count) : 0;
      const when = r.last_sync_at ? new Date(r.last_sync_at).toISOString() : 'never';
      console.log(`${r.id}  ${formatCode(r.share_code)}  ${(r.trainer || '-').padEnd(11)}  ${String(n).padStart(4)}  +${String(r.fresh).padEnd(4)}  fw ${r.fw || '?'}  ${when}`);
    }
    console.log(`${rows.length} device(s)`);
    break;
  }
  case 'reset-secret': {
    const row = find(arg);
    db.prepare('UPDATE devices SET secret_hash = NULL WHERE id = ?').run(row.id);
    console.log(`${row.id}: secret cleared; the next sync from any board with this id adopts its secret`);
    break;
  }
  case 'rotate-code': {
    const row = find(arg);
    let code;
    do code = newShareCode();
    while (db.prepare('SELECT 1 FROM devices WHERE share_code = ?').get(code));
    db.prepare('UPDATE devices SET share_code = ? WHERE id = ?').run(code, row.id);
    console.log(`${row.id}: ${formatCode(row.share_code)} -> ${formatCode(code)}`);
    break;
  }
  case 'delete': {
    const row = find(arg);
    db.prepare('DELETE FROM devices WHERE id = ?').run(row.id);
    console.log(`${row.id}: deleted`);
    break;
  }
  default:
    die('usage: admin.js list | reset-secret <id|code> | rotate-code <id|code> | delete <id|code>');
}
