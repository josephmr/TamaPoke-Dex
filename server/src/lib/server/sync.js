// The sync rules, with no HTTP in them: validation, identity and the merge.
// Routes call these; the tests call them directly against an in-memory DB.
import { createHash, randomBytes, timingSafeEqual } from 'node:crypto';
import { setBits, EV_CAUGHT, EV_SHINY } from './db.js';

// Share codes avoid characters that read alike on a screen or a phone keyboard
// (0/O, 1/I/L). 31 symbols ^ 8 = ~8.5e11, far past guessing range for a page
// that only shows a Pokedex.
const CODE_ALPHABET = '23456789ABCDEFGHJKMNPQRSTUVWXYZ';
export const CODE_LEN = 8;

export const MAX_BODY = 4096;
export const MAX_DEX = 2048; // well past any real dex; bounds the bitmap size
const ID_RE = /^[0-9a-f]{12}$/; // eFuse MAC, lower-case hex
const SECRET_RE = /^[0-9a-f]{32}$/; // 128-bit device secret, hex

export class SyncError extends Error {
  constructor(status, message) {
    super(message);
    this.status = status;
  }
}

export function newShareCode() {
  const bytes = randomBytes(CODE_LEN);
  let s = '';
  // 256 % 31 != 0, so reject the top of the range to keep it uniform
  for (let i = 0; s.length < CODE_LEN; i++) {
    if (i >= bytes.length) return newShareCode();
    if (bytes[i] < 248) s += CODE_ALPHABET[bytes[i] % 31];
  }
  return s;
}

// "k7qm-2xra", "K7QM2XRA" and "k7qm 2xra" are all the same code.
export function normalizeCode(raw) {
  if (typeof raw !== 'string') return null;
  const c = raw.toUpperCase().replace(/[\s-]/g, '');
  if (c.length !== CODE_LEN) return null;
  for (const ch of c) if (!CODE_ALPHABET.includes(ch)) return null;
  return c;
}

export function formatCode(code) {
  return `${code.slice(0, 4)}-${code.slice(4)}`;
}

function hashSecret(secretHex) {
  return createHash('sha256').update(Buffer.from(secretHex, 'hex')).digest();
}

// Reads the two auth headers. Throws 400/401-shaped errors, never leaks which
// half was wrong beyond "malformed" vs "rejected".
export function parseAuth(headers) {
  const id = (headers.get('x-device-id') || '').toLowerCase();
  const auth = headers.get('authorization') || '';
  const m = /^Bearer ([0-9a-fA-F]{32})$/.exec(auth);
  if (!ID_RE.test(id) || !m) throw new SyncError(400, 'missing or malformed device credentials');
  const secret = m[1].toLowerCase();
  if (!SECRET_RE.test(secret)) throw new SyncError(400, 'malformed secret');
  return { id, secret };
}

function bitmapFromB64(b64, bytes, field) {
  if (typeof b64 !== 'string') throw new SyncError(400, `${field} missing`);
  const buf = Buffer.from(b64, 'base64');
  // Buffer.from() silently skips junk, so re-encode to catch it
  if (buf.length !== bytes || buf.toString('base64') !== b64)
    throw new SyncError(400, `${field} must be ${bytes} bytes of base64`);
  return buf;
}

function cleanText(s, max) {
  if (s == null) return '';
  if (typeof s !== 'string') throw new SyncError(400, 'text field must be a string');
  // the panel only ever draws printable ASCII plus the German umlaut glyphs;
  // anything else here is junk, not a name
  return s.replace(/[^\x20-\x7eÄÖÜäöüß]/g, '').slice(0, max);
}

function intIn(v, lo, hi, field) {
  if (!Number.isInteger(v) || v < lo || v > hi) throw new SyncError(400, `${field} out of range`);
  return v;
}

// Validates a parsed body and returns the normalised snapshot.
export function parseSnapshot(body, dexCountMax = MAX_DEX) {
  if (!body || typeof body !== 'object' || Array.isArray(body)) throw new SyncError(400, 'body must be a JSON object');
  if (body.v !== 1) throw new SyncError(400, 'unsupported payload version');
  const dexCount = intIn(body.dexCount, 1, dexCountMax, 'dexCount');
  const bytes = Math.ceil(dexCount / 8);
  const caught = bitmapFromB64(body.caught, bytes, 'caught');
  const shiny = bitmapFromB64(body.shiny, bytes, 'shiny');

  const badges = [];
  if (body.badges != null) {
    if (!Array.isArray(body.badges) || body.badges.length > 16) throw new SyncError(400, 'badges malformed');
    for (const b of body.badges) {
      if (!b || typeof b !== 'object') throw new SyncError(400, 'badges malformed');
      badges.push({ easy: intIn(b.easy, 0, 0xffff, 'badge mask'), hard: intIn(b.hard, 0, 0xffff, 'badge mask') });
    }
  }

  let pet = null;
  if (body.pet != null) {
    const p = body.pet;
    if (typeof p !== 'object') throw new SyncError(400, 'pet malformed');
    pet = {
      dex: intIn(p.dex, 1, dexCount, 'pet.dex'),
      level: intIn(p.level, 1, 100, 'pet.level'),
      shiny: !!p.shiny,
      nick: cleanText(p.nick, 11),
    };
  }

  return {
    fw: cleanText(body.fw, 16),
    dexCount,
    caught,
    shiny,
    trainer: cleanText(body.trainer, 11),
    avatar: body.avatar == null ? 0 : intIn(body.avatar, 0, 255, 'avatar'),
    medals: body.medals == null ? 0 : intIn(body.medals, 0, 0xffffffff, 'medals'),
    badges,
    pet,
  };
}

// Bitwise OR of two bitmaps of possibly different length. A Pokedex only ever
// gains entries, so this is the whole merge: a stale or out-of-order upload, or
// one from a board that was WIPEd, can never take anything away.
export function unionBits(a, b) {
  const out = Buffer.alloc(Math.max(a ? a.length : 0, b.length));
  if (a) a.copy(out);
  for (let i = 0; i < b.length; i++) out[i] |= b[i];
  return out;
}

export function countBits(buf, limit) {
  let n = 0;
  for (let d = 1; d <= limit; d++) if (buf[(d - 1) >> 3] & (1 << ((d - 1) & 7))) n++;
  return n;
}

export function hasBit(buf, d) {
  return !!(buf && (d - 1) >> 3 < buf.length && buf[(d - 1) >> 3] & (1 << ((d - 1) & 7)));
}

function uniqueCode(db) {
  const taken = db.prepare('SELECT 1 FROM devices WHERE share_code = ?');
  for (let i = 0; i < 20; i++) {
    const c = newShareCode();
    if (!taken.get(c)) return c;
  }
  throw new SyncError(500, 'could not allocate a share code');
}

// Looks the device up and checks its secret. An unknown id is registered on
// the spot (trust on first use) unless `allowRegister` is false. Returns the
// device row and whether it was just created.
export function authenticate(db, { id, secret }, { allowRegister = true, now = Date.now() } = {}) {
  const row = db.prepare('SELECT * FROM devices WHERE id = ?').get(id);
  const h = hashSecret(secret);
  if (!row) {
    if (!allowRegister) throw new SyncError(401, 'unknown device');
    const code = uniqueCode(db);
    db.prepare(
      `INSERT INTO devices (id, secret_hash, share_code, created_at) VALUES (?, ?, ?, ?)`
    ).run(id, h, code, now);
    return { row: db.prepare('SELECT * FROM devices WHERE id = ?').get(id), created: true };
  }
  if (!row.secret_hash || row.secret_hash.length !== h.length || !timingSafeEqual(row.secret_hash, h)) {
    // A secret_hash of NULL is a device an admin reset: the next secret it
    // presents is adopted, exactly like a first registration.
    if (row.secret_hash == null) {
      db.prepare('UPDATE devices SET secret_hash = ? WHERE id = ?').run(h, id);
      return { row: db.prepare('SELECT * FROM devices WHERE id = ?').get(id), created: false };
    }
    throw new SyncError(401, 'device secret rejected');
  }
  return { row, created: false };
}

// Applies one snapshot. Returns what the device is told back.
export function applySync(db, auth, snap, { now = Date.now() } = {}) {
  return db.transaction(() => {
    const { row } = authenticate(db, auth, { now });
    const prev = db.prepare('SELECT * FROM dex WHERE device_id = ?').get(auth.id);
    const caught = unionBits(prev && prev.caught, snap.caught);
    const shiny = unionBits(prev && prev.shiny, snap.shiny);
    const dexCount = Math.max(prev ? prev.dex_count : 0, snap.dexCount);
    db.prepare(
      `INSERT INTO dex (device_id, caught, shiny, dex_count) VALUES (?, ?, ?, ?)
       ON CONFLICT(device_id) DO UPDATE SET caught = excluded.caught, shiny = excluded.shiny,
         dex_count = excluded.dex_count`
    ).run(auth.id, caught, shiny, dexCount);
    // The timeline: whatever this merge ADDED. The first upload a device ever
    // makes holds everything caught before it synced, so it is a baseline,
    // not a date.
    const ins = db.prepare(
      'INSERT OR IGNORE INTO dex_events (device_id, dex, kind, at, baseline) VALUES (?, ?, ?, ?, ?)'
    );
    const baseline = prev ? 0 : 1;
    for (const d of setBits(caught, dexCount, prev && prev.caught)) ins.run(auth.id, d, EV_CAUGHT, now, baseline);
    for (const d of setBits(shiny, dexCount, prev && prev.shiny)) ins.run(auth.id, d, EV_SHINY, now, baseline);
    // Badges are also only ever won, so they are OR'd per region too.
    let badges = [];
    try { badges = JSON.parse(row.badges_json || '[]'); } catch { badges = []; }
    for (let i = 0; i < snap.badges.length; i++) {
      const o = badges[i] || { easy: 0, hard: 0 };
      badges[i] = { easy: o.easy | snap.badges[i].easy, hard: o.hard | snap.badges[i].hard };
    }
    db.prepare(
      `UPDATE devices SET trainer = ?, avatar = ?, fw = ?, medals = ?, badges_json = ?,
         pet_json = ?, last_sync_at = ? WHERE id = ?`
    ).run(snap.trainer, snap.avatar, snap.fw, snap.medals, JSON.stringify(badges),
      snap.pet ? JSON.stringify(snap.pet) : null, now, auth.id);
    return {
      shareCode: formatCode(row.share_code),
      caughtCount: countBits(caught, dexCount),
      shinyCount: countBits(shiny, dexCount),
    };
  })();
}

// A fresh share code for an existing device. The old link stops working.
export function relink(db, auth) {
  return db.transaction(() => {
    authenticate(db, auth, { allowRegister: false });
    const code = uniqueCode(db);
    db.prepare('UPDATE devices SET share_code = ? WHERE id = ?').run(code, auth.id);
    return { shareCode: formatCode(code) };
  })();
}

// Everything the public page needs, by share code. Never returns the id or hash.
export function publicDex(db, rawCode) {
  const code = normalizeCode(rawCode);
  if (!code) return null;
  const row = db.prepare(
    `SELECT d.id, d.trainer, d.avatar, d.medals, d.badges_json, d.pet_json, d.last_sync_at, d.created_at,
            x.caught, x.shiny, x.dex_count
       FROM devices d LEFT JOIN dex x ON x.device_id = d.id WHERE d.share_code = ?`
  ).get(code);
  if (!row) return null;
  let badges = [], pet = null;
  try { badges = JSON.parse(row.badges_json || '[]'); } catch {}
  try { pet = row.pet_json ? JSON.parse(row.pet_json) : null; } catch {}
  // [dex, kind, at, baseline], newest first
  const events = db.prepare(
    `SELECT dex, kind, at, baseline FROM dex_events WHERE device_id = ?
      ORDER BY at DESC, kind, dex`
  ).raw().all(row.id);
  return {
    code: formatCode(code),
    trainer: row.trainer || '',
    avatar: row.avatar || 0,
    medals: row.medals || 0,
    badges,
    pet,
    lastSyncAt: row.last_sync_at,
    createdAt: row.created_at,
    dexCount: row.dex_count || 0,
    caught: row.caught ? Buffer.from(row.caught).toString('base64') : '',
    shiny: row.shiny ? Buffer.from(row.shiny).toString('base64') : '',
    events,
  };
}

export const MAX_SUMMARIES = 6;

// Name and current creature for a handful of share codes: the "recently
// viewed" strip. The browser stores only the codes and asks here every time,
// so a trainer who renamed or hatched something new shows as they are now.
// Unknown codes (deleted, or relinked to a new code) are simply left out, in
// the order asked. Never the id or hash, like publicDex().
export function publicSummaries(db, rawCodes) {
  const codes = [];
  for (const raw of rawCodes || []) {
    const c = normalizeCode(raw);
    if (c && !codes.includes(c)) codes.push(c);
    if (codes.length === MAX_SUMMARIES) break;
  }
  if (!codes.length) return [];
  const rows = db.prepare(
    `SELECT share_code, trainer, pet_json FROM devices
      WHERE share_code IN (${codes.map(() => '?').join(',')})`
  ).all(...codes);
  const byCode = new Map(rows.map((r) => [r.share_code, r]));
  const out = [];
  for (const c of codes) {
    const r = byCode.get(c);
    if (!r) continue;
    let pet = null;
    try {
      const p = r.pet_json ? JSON.parse(r.pet_json) : null;
      if (p && Number.isInteger(p.dex)) pet = { dex: p.dex, shiny: !!p.shiny };
    } catch {}
    out.push({ code: formatCode(c), trainer: r.trainer || '', pet });
  }
  return out;
}
