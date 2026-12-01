import { describe, it, expect, beforeEach } from 'vitest';
import { openDb } from '../src/lib/server/db.js';
import {
  applySync, authenticate, countBits, hasBit, normalizeCode, parseAuth, parseSnapshot,
  publicDex, relink, unionBits, newShareCode, SyncError,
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
