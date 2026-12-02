import { describe, it, expect, beforeEach } from 'vitest';
import Database from 'better-sqlite3';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { openDb, setBits } from '../src/lib/server/db.js';
import {
  applySync, authenticate, countBits, hasBit, normalizeCode, parseAuth, parseSnapshot,
  publicDex, publicSummaries, relink, unionBits, newShareCode, SyncError,
} from '../src/lib/server/sync.js';
import { makeLimiter } from '../src/lib/server/ratelimit.js';

const ID = 'a1b2c3d4e5f6';
const SECRET = '00112233445566778899aabbccddeeff';
const OTHER = 'ffeeddccbbaa99887766554433221100';
const auth = (id = ID, secret = SECRET) => ({ id, secret });

function bits(count, set) {
  const b = Buffer.alloc(Math.ceil(count / 8));
  for (const d of set) b[(d - 1) >> 3] |= 1 << ((d - 1) & 7);
  return b.toString('base64');
}
function body(over = {}) {
  return {
    v: 1, fw: '3.14', dexCount: 809,
    caught: bits(809, [1, 4, 7]), shiny: bits(809, [4]),
    trainer: 'ASH', avatar: 2, medals: 5,
    badges: [{ easy: 3, hard: 1 }],
    pet: { dex: 4, level: 12, shiny: true, nick: 'CHAR' },
    ...over,
  };
}
const throwsStatus = (fn, status) => {
  try { fn(); } catch (e) { expect(e).toBeInstanceOf(SyncError); expect(e.status).toBe(status); return; }
  throw new Error(`expected a ${status}`);
};

let db;
beforeEach(() => { db = openDb(':memory:'); });

describe('identity', () => {
  it('registers on first sync and returns a share code', () => {
    const r = applySync(db, auth(), parseSnapshot(body()));
    expect(r.shareCode).toMatch(/^[2-9A-Z]{4}-[2-9A-Z]{4}$/);
    expect(r.caughtCount).toBe(3);
    expect(r.shinyCount).toBe(1);
  });

  it('rejects a second board claiming the same id with another secret', () => {
    applySync(db, auth(), parseSnapshot(body()));
    throwsStatus(() => applySync(db, auth(ID, OTHER), parseSnapshot(body())), 401);
  });

  it('keeps the same share code across syncs', () => {
    const a = applySync(db, auth(), parseSnapshot(body()));
    const b = applySync(db, auth(), parseSnapshot(body()));
    expect(b.shareCode).toBe(a.shareCode);
  });

  it('two devices never share a dex', () => {
    applySync(db, auth(), parseSnapshot(body()));
    applySync(db, auth('0000000000ff', OTHER), parseSnapshot(body({ caught: bits(809, [150]) })));
    const a = publicDex(db, applySync(db, auth(), parseSnapshot(body())).shareCode);
    expect(hasBit(Buffer.from(a.caught, 'base64'), 150)).toBe(false);
  });

  it('a reset secret is adopted by the next sync, and only that one', () => {
    applySync(db, auth(), parseSnapshot(body()));
    db.prepare('UPDATE devices SET secret_hash = NULL WHERE id = ?').run(ID);
    applySync(db, auth(ID, OTHER), parseSnapshot(body()));
    throwsStatus(() => applySync(db, auth(), parseSnapshot(body())), 401);
  });

  it('relink never registers, and changes the code', () => {
    throwsStatus(() => relink(db, auth()), 401);
    const a = applySync(db, auth(), parseSnapshot(body()));
    const b = relink(db, auth());
    expect(b.shareCode).not.toBe(a.shareCode);
    expect(publicDex(db, a.shareCode)).toBeNull();
    expect(publicDex(db, b.shareCode)).not.toBeNull();
  });

  it('parses auth headers and refuses malformed ones', () => {
    const h = (o) => new Headers(o);
    expect(parseAuth(h({ 'x-device-id': 'A1B2C3D4E5F6', authorization: `Bearer ${SECRET}` }))).toEqual(auth());
    throwsStatus(() => parseAuth(h({ 'x-device-id': ID })), 400);
    throwsStatus(() => parseAuth(h({ 'x-device-id': 'nothex', authorization: `Bearer ${SECRET}` })), 400);
    throwsStatus(() => parseAuth(h({ 'x-device-id': ID, authorization: 'Bearer short' })), 400);
  });
});

describe('the merge never shrinks', () => {
  it('an upload missing species keeps what was there (a WIPEd board)', () => {
    applySync(db, auth(), parseSnapshot(body()));
    const r = applySync(db, auth(), parseSnapshot(body({ caught: bits(809, []), shiny: bits(809, []) })));
    expect(r.caughtCount).toBe(3);
    expect(r.shinyCount).toBe(1);
  });

  it('adds new species', () => {
    applySync(db, auth(), parseSnapshot(body()));
    const r = applySync(db, auth(), parseSnapshot(body({ caught: bits(809, [25, 809]) })));
    expect(r.caughtCount).toBe(5);
  });

  it('widens when a newer firmware has a bigger dex, and keeps it when an older one syncs', () => {
    applySync(db, auth(), parseSnapshot(body({ dexCount: 151, caught: bits(151, [1]), shiny: bits(151, []) })));
    applySync(db, auth(), parseSnapshot(body({ dexCount: 809, caught: bits(809, [700]), shiny: bits(809, []) })));
    const r = applySync(db, auth(), parseSnapshot(body({ dexCount: 151, caught: bits(151, [2]), shiny: bits(151, []) })));
    expect(r.caughtCount).toBe(3);
    const p = publicDex(db, r.shareCode);
    expect(p.dexCount).toBe(809);
  });

  it('badges are OR-merged per region', () => {
    applySync(db, auth(), parseSnapshot(body({ badges: [{ easy: 1, hard: 0 }, { easy: 4, hard: 0 }] })));
    const r = applySync(db, auth(), parseSnapshot(body({ badges: [{ easy: 2, hard: 2 }] })));
    expect(publicDex(db, r.shareCode).badges).toEqual([{ easy: 3, hard: 2 }, { easy: 4, hard: 0 }]);
  });

  it('unionBits is a plain OR', () => {
    expect([...unionBits(Buffer.from([1, 0]), Buffer.from([2]))]).toEqual([3, 0]);
    expect([...unionBits(null, Buffer.from([5]))]).toEqual([5]);
    expect(countBits(Buffer.from([0xff, 0x01]), 9)).toBe(9);
  });
});

describe('validation', () => {
  it('refuses bitmaps of the wrong length', () => {
    throwsStatus(() => parseSnapshot(body({ caught: bits(151, [1]) })), 400);
  });
  it('refuses junk base64', () => {
    throwsStatus(() => parseSnapshot(body({ caught: '!!!' + bits(809, []).slice(3) })), 400);
  });
  it('refuses an unknown version, a silly dexCount, a pet outside the dex', () => {
    throwsStatus(() => parseSnapshot(body({ v: 2 })), 400);
    throwsStatus(() => parseSnapshot(body({ dexCount: 0 })), 400);
    throwsStatus(() => parseSnapshot(body({ dexCount: 99999 })), 400);
    throwsStatus(() => parseSnapshot(body({ pet: { dex: 900, level: 5 } })), 400);
    throwsStatus(() => parseSnapshot(body({ pet: { dex: 4, level: 101 } })), 400);
    throwsStatus(() => parseSnapshot([]), 400);
  });
  it('strips control characters and caps names', () => {
    const s = parseSnapshot(body({ trainer: 'A\u0000B<script>CDEFGHIJKLMNOP' }));
    expect(s.trainer).toBe('AB<script>C');
    expect(s.trainer.length).toBeLessThanOrEqual(11);
  });
  it('keeps the German umlauts the panel can draw', () => {
    expect(parseSnapshot(body({ trainer: 'JÜRGEN' })).trainer).toBe('JÜRGEN');
  });
  it('an egg is a null pet', () => {
    expect(parseSnapshot(body({ pet: null })).pet).toBeNull();
  });
});

describe('share codes', () => {
  it('normalise any spelling of the same code', () => {
    expect(normalizeCode('k7qm-2xra')).toBe('K7QM2XRA');
    expect(normalizeCode(' K7QM 2XRA ')).toBe('K7QM2XRA');
    expect(normalizeCode('K7QM2XR')).toBeNull();
    expect(normalizeCode('K7QM2XR0')).toBeNull(); // 0 is not in the alphabet
  });
  it('are 8 symbols from the alphabet', () => {
    for (let i = 0; i < 200; i++) expect(normalizeCode(newShareCode())).not.toBeNull();
  });
  it('the public view never exposes the id or the secret hash', () => {
    const r = applySync(db, auth(), parseSnapshot(body()));
    const p = publicDex(db, r.shareCode);
    const text = JSON.stringify(p);
    expect(text).not.toContain(ID);
    expect(p).not.toHaveProperty('secret_hash');
    expect(p).not.toHaveProperty('id');
  });
  it('an unknown or malformed code is null', () => {
    expect(publicDex(db, 'K7QM-2XRA')).toBeNull();
    expect(publicDex(db, 'nope')).toBeNull();
  });
});

describe('rate limiter', () => {
  it('allows max per window, then refuses, then resets', () => {
    const l = makeLimiter(2, 1000);
    expect(l.take('a', 0)).toBe(true);
    expect(l.take('a', 1)).toBe(true);
    expect(l.take('a', 2)).toBe(false);
    expect(l.take('b', 2)).toBe(true);
    expect(l.take('a', 1000)).toBe(true);
  });
});

describe('authenticate alone', () => {
  it('can be told not to register', () => {
    throwsStatus(() => authenticate(db, auth(), { allowRegister: false }), 401);
    expect(authenticate(db, auth()).created).toBe(true);
    expect(authenticate(db, auth()).created).toBe(false);
  });
});

describe('timeline', () => {
  const events = (id = ID) =>
    db.prepare('SELECT dex, kind, at, baseline FROM dex_events WHERE device_id = ? ORDER BY kind, dex').all(id);
  const fresh = (id = ID) => events(id).filter((e) => !e.baseline);

  it('the first sync is a baseline, not a date', () => {
    applySync(db, auth(), parseSnapshot(body()), { now: 1000 });
    const e = events();
    expect(e.map((x) => [x.dex, x.kind])).toEqual([[1, 0], [4, 0], [7, 0], [4, 1]]);
    expect(e.every((x) => x.baseline === 1 && x.at === 1000)).toBe(true);
  });

  it('a later sync records exactly what it added, at the sync time', () => {
    applySync(db, auth(), parseSnapshot(body()), { now: 1000 });
    applySync(db, auth(), parseSnapshot(body({ caught: bits(809, [1, 4, 7, 25]) })), { now: 2000 });
    expect(fresh()).toEqual([{ dex: 25, kind: 0, at: 2000, baseline: 0 }]);
  });

  it('repeating a sync adds nothing, and the first date is kept', () => {
    applySync(db, auth(), parseSnapshot(body()), { now: 1000 });
    applySync(db, auth(), parseSnapshot(body({ caught: bits(809, [25]) })), { now: 2000 });
    applySync(db, auth(), parseSnapshot(body({ caught: bits(809, [25]) })), { now: 3000 });
    expect(fresh()).toEqual([{ dex: 25, kind: 0, at: 2000, baseline: 0 }]);
  });

  it('a stale upload missing bits adds nothing', () => {
    applySync(db, auth(), parseSnapshot(body()), { now: 1000 });
    applySync(db, auth(), parseSnapshot(body({ caught: bits(809, []), shiny: bits(809, []) })), { now: 2000 });
    expect(fresh()).toEqual([]);
    expect(events()).toHaveLength(4);
  });

  it('a first shiny is its own event, even for a species already registered', () => {
    applySync(db, auth(), parseSnapshot(body()), { now: 1000 });
    applySync(db, auth(), parseSnapshot(body({ shiny: bits(809, [4, 7]) })), { now: 2000 });
    expect(fresh()).toEqual([{ dex: 7, kind: 1, at: 2000, baseline: 0 }]);
  });

  it('a widened dex records the new high species', () => {
    applySync(db, auth(), parseSnapshot(body({ dexCount: 151, caught: bits(151, [1]), shiny: bits(151, []) })), { now: 1000 });
    applySync(db, auth(), parseSnapshot(body({ dexCount: 809, caught: bits(809, [1, 700]), shiny: bits(809, []) })), { now: 2000 });
    expect(fresh()).toEqual([{ dex: 700, kind: 0, at: 2000, baseline: 0 }]);
  });

  it('two devices keep separate timelines', () => {
    const OTHER_ID = '0000000000ff';
    applySync(db, auth(), parseSnapshot(body()), { now: 1000 });
    applySync(db, auth(OTHER_ID, OTHER), parseSnapshot(body()), { now: 1000 });
    applySync(db, auth(OTHER_ID, OTHER), parseSnapshot(body({ caught: bits(809, [150]) })), { now: 2000 });
    expect(fresh()).toEqual([]);
    expect(fresh(OTHER_ID).map((e) => e.dex)).toEqual([150]);
  });

  it('the public view lists events newest first, as tuples with no id', () => {
    applySync(db, auth(), parseSnapshot(body()), { now: 1000 });
    applySync(db, auth(), parseSnapshot(body({ caught: bits(809, [25]) })), { now: 2000 });
    const r = applySync(db, auth(), parseSnapshot(body({ caught: bits(809, [26]), shiny: bits(809, [26]) })), { now: 3000 });
    const p = publicDex(db, r.shareCode);
    expect(p.events.slice(0, 3)).toEqual([[26, 0, 3000, 0], [26, 1, 3000, 0], [25, 0, 2000, 0]]);
    expect(p.events).toHaveLength(7);
    expect(JSON.stringify(p.events)).not.toContain(ID);
  });

  it('deleting a device deletes its timeline', () => {
    applySync(db, auth(), parseSnapshot(body()));
    db.prepare('DELETE FROM devices WHERE id = ?').run(ID);
    expect(events()).toEqual([]);
  });

  it('setBits lists set bits, or only the new ones', () => {
    expect(setBits(Buffer.from([0b101, 0x80]), 16)).toEqual([1, 3, 16]);
    expect(setBits(Buffer.from([0b101, 0x80]), 15)).toEqual([1, 3]);
    expect(setBits(Buffer.from([0b111]), 8, Buffer.from([0b001]))).toEqual([2, 3]);
  });
});

describe('migration', () => {
  it('backfills a baseline for devices that existed before the timeline, once', () => {
    const dir = mkdtempSync(join(tmpdir(), 'tpdex-'));
    const path = join(dir, 'old.db');
    try {
      // the schema as first released, at user_version 0, with one device in it
      const old = new Database(path);
      old.exec(`
        CREATE TABLE devices (id TEXT PRIMARY KEY, secret_hash BLOB, share_code TEXT NOT NULL UNIQUE,
          trainer TEXT NOT NULL DEFAULT '', avatar INTEGER NOT NULL DEFAULT 0, fw TEXT NOT NULL DEFAULT '',
          medals INTEGER NOT NULL DEFAULT 0, badges_json TEXT NOT NULL DEFAULT '[]', pet_json TEXT,
          created_at INTEGER NOT NULL, last_sync_at INTEGER);
        CREATE TABLE dex (device_id TEXT PRIMARY KEY REFERENCES devices(id) ON DELETE CASCADE,
          caught BLOB NOT NULL, shiny BLOB NOT NULL, dex_count INTEGER NOT NULL);`);
      old.prepare(`INSERT INTO devices (id, share_code, created_at, last_sync_at) VALUES (?, 'K7QM2XRA', 10, 500)`).run(ID);
      old.prepare('INSERT INTO dex VALUES (?, ?, ?, 809)').run(ID,
        Buffer.from(bits(809, [1, 4, 7]), 'base64'), Buffer.from(bits(809, [4]), 'base64'));
      expect(old.pragma('user_version', { simple: true })).toBe(0);
      old.close();

      let m = openDb(path);
      const rows = () => m.prepare('SELECT dex, kind, at, baseline FROM dex_events ORDER BY kind, dex').all();
      expect(rows()).toEqual([
        { dex: 1, kind: 0, at: 500, baseline: 1 }, { dex: 4, kind: 0, at: 500, baseline: 1 },
        { dex: 7, kind: 0, at: 500, baseline: 1 }, { dex: 4, kind: 1, at: 500, baseline: 1 },
      ]);
      expect(m.pragma('user_version', { simple: true })).toBe(1);
      m.close();

      m = openDb(path); // opening again must not run it twice
      expect(rows()).toHaveLength(4);

      // and the next real sync after the migration is dated, not a baseline
      applySync(m, auth(), parseSnapshot(body({ caught: bits(809, [1, 4, 7, 25]) })), { now: 900 });
      expect(rows().filter((r) => !r.baseline)).toEqual([{ dex: 25, kind: 0, at: 900, baseline: 0 }]);
      m.close();
    } finally {
      rmSync(dir, { recursive: true, force: true });
    }
  });
});

describe('summaries (recently viewed)', () => {
  // n devices, each with its own trainer and creature; returns their codes
  const seed = (n) => Array.from({ length: n }, (_, i) => {
    const id = 'a1b2c3d4e5' + (16 + i).toString(16);
    return applySync(db, auth(id), parseSnapshot(body({ trainer: 'T' + i, pet: { dex: 10 + i, level: 5, shiny: i === 1, nick: '' } }))).shareCode;
  });

  it('answer in the order asked, skipping unknown, malformed and repeated codes', () => {
    const [a, b, c] = seed(3);
    const r = publicSummaries(db, [c, 'K7QM-2XRA', 'nope', a, c.toLowerCase(), b]);
    expect(r.map((x) => x.code)).toEqual([c, a, b]);
    expect(r.map((x) => x.trainer)).toEqual(['T2', 'T0', 'T1']);
    expect(r[2].pet).toEqual({ dex: 11, shiny: true });
  });
  it('answer at most six', () => {
    const codes = seed(8);
    expect(publicSummaries(db, codes)).toHaveLength(6);
  });
  it('show the creature and name as of the latest sync', () => {
    const [a] = seed(1);
    expect(publicSummaries(db, [a])[0].pet.dex).toBe(10);
    applySync(db, auth('a1b2c3d4e510'), parseSnapshot(body({ trainer: 'RED', pet: { dex: 25, level: 9, shiny: false, nick: '' } })));
    expect(publicSummaries(db, [a])[0]).toEqual({ code: a, trainer: 'RED', pet: { dex: 25, shiny: false } });
  });
  it('an egg is a null pet', () => {
    const a = applySync(db, auth(), parseSnapshot(body({ pet: null }))).shareCode;
    expect(publicSummaries(db, [a])[0].pet).toBeNull();
  });
  it('never expose the id, the hash or anything but name and creature', () => {
    const [a] = seed(1);
    const r = publicSummaries(db, [a]);
    expect(JSON.stringify(r)).not.toContain('a1b2c3d4e510');
    expect(Object.keys(r[0]).sort()).toEqual(['code', 'pet', 'trainer']);
    expect(Object.keys(r[0].pet).sort()).toEqual(['dex', 'shiny']);
  });
  it('a relinked code drops out and the new one answers', () => {
    const [a] = seed(1);
    const fresh = relink(db, auth('a1b2c3d4e510')).shareCode;
    expect(publicSummaries(db, [a])).toEqual([]);
    expect(publicSummaries(db, [fresh])[0].trainer).toBe('T0');
  });
  it('nothing asked, nothing answered', () => {
    expect(publicSummaries(db, [])).toEqual([]);
    expect(publicSummaries(db, undefined)).toEqual([]);
  });
});
