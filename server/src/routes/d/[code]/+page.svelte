<script>
  import { page } from '$app/state';
  import { DEX, speciesName, hasArt, spriteStyle, bitsFromB64, has, popcount16 } from '$lib/dexdata.js';

  let { data } = $props();
  const d = $derived(data.dex);
  const caught = $derived(bitsFromB64(d.caught));
  const shiny = $derived(bitsFromB64(d.shiny));

  let lang = $state('en');
  let filter = $state('all'); // all | caught | missing | shiny

  // Only what this site's data knows: a board on a newer firmware may have a
  // bigger dex than dex.json describes, and those entries are simply not drawn.
  const regions = $derived(
    DEX.regions.map((r) => {
      let n = 0, s = 0;
      for (let x = r.lo; x <= r.hi; x++) {
        if (has(caught, x)) n++;
        if (has(shiny, x)) s++;
      }
      return { ...r, caught: n, shiny: s, total: r.hi - r.lo + 1 };
    })
  );
  const total = $derived(regions.reduce((a, r) => a + r.caught, 0));
  const totalShiny = $derived(regions.reduce((a, r) => a + r.shiny, 0));

  function show(x) {
    const c = has(caught, x);
    if (filter === 'caught') return c;
    if (filter === 'missing') return !c;
    if (filter === 'shiny') return has(shiny, x);
    return true;
  }

  function ago(ms) {
    if (!ms) return 'never';
    const s = Math.max(0, (Date.now() - ms) / 1000);
    if (s < 90) return 'just now';
    if (s < 5400) return `${Math.round(s / 60)} min ago`;
    if (s < 129600) return `${Math.round(s / 3600)} h ago`;
    return `${Math.round(s / 86400)} days ago`;
  }

  const title = $derived(`${d.trainer || 'A trainer'}'s Pokedex: ${total}/${DEX.dexCount}`);

  let copied = $state(false);
  async function share() {
    const url = page.url.href;
    try {
      if (navigator.share) await navigator.share({ title, url });
      else {
        await navigator.clipboard.writeText(url);
        copied = true;
        setTimeout(() => (copied = false), 1500);
      }
    } catch {}
  }
</script>

<svelte:head>
  <title>{title}</title>
  <meta property="og:title" content={title} />
  <meta property="og:description"
    content={`${total} of ${DEX.dexCount} registered${totalShiny ? `, ${totalShiny} shiny` : ''}. Raised on a TamaPoke.`} />
  <meta property="og:type" content="website" />
  <meta name="robots" content="noindex" />
</svelte:head>

<header class="card">
  <div class="who">
    {#if d.pet}
      <div class="partner" title={speciesName(d.pet.dex, lang)}>
        <div class="spr" style={spriteStyle(d.pet.dex, 80)}></div>
      </div>
    {/if}
    <div>
      <h1>{d.trainer || 'TRAINER'}</h1>
      {#if d.pet}
        <p class="sub">
          With {d.pet.nick || speciesName(d.pet.dex, lang)}{#if d.pet.nick && d.pet.nick !== speciesName(d.pet.dex, lang)}
            &nbsp;the {speciesName(d.pet.dex, lang)}{/if}, level {d.pet.level}{#if d.pet.shiny}&nbsp;<span class="star" title="shiny">&#9733;</span>{/if}
        </p>
      {:else}
        <p class="sub">Waiting on an egg</p>
      {/if}
      <p class="meta">Code <b>{d.code}</b> &middot; synced {ago(d.lastSyncAt)}</p>
    </div>
  </div>
  <div class="totals">
    <div><span class="big">{total}</span><span class="of">/ {DEX.dexCount}</span><br />registered</div>
    <div><span class="big gold">{totalShiny}</span><br />shiny</div>
    <div><span class="big">{d.medals}</span><br />medals</div>
  </div>
  <div class="actions">
    <button onclick={share}>{copied ? 'Link copied' : 'Share'}</button>
    <div class="seg" role="group" aria-label="Names">
      {#each ['en', 'de', 'fr'] as l}
        <button class:on={lang === l} onclick={() => (lang = l)}>{l.toUpperCase()}</button>
      {/each}
    </div>
  </div>
</header>

{#if d.badges.some((b) => b && (b.easy || b.hard))}
  <section class="card badges">
    <h2>Badges</h2>
    <div class="ladders">
      {#each DEX.ladders as lad, i}
        {@const b = d.badges[i] || { easy: 0, hard: 0 }}
        <div class="ladder">
          <span class="rname">{lad.region}</span>
          <span class="pips">
            {#each lad.leaders as L, k}
              {@const won = (b.easy >> k) & 1}
              {@const hard = (b.hard >> k) & 1}
              <span class="pip" class:won class:hard class:gap={k === DEX.gyms}
                title={`${L.name} (${L.title})${hard ? ' - hard' : won ? '' : ' - not yet'}`}></span>
            {/each}
          </span>
          <span class="cnt">{popcount16(b.easy)}/{lad.leaders.length}</span>
        </div>
      {/each}
    </div>
  </section>
{/if}

<nav class="filters">
  {#each [['all', 'All'], ['caught', 'Registered'], ['missing', 'Missing'], ['shiny', 'Shiny']] as [k, label]}
    <button class:on={filter === k} onclick={() => (filter = k)}>{label}</button>
  {/each}
</nav>

{#each regions as r}
  <section class="region">
    <h2>
      {r.name}
      <span class="rc">{r.caught}/{r.total}{#if r.shiny}&nbsp;&middot; {r.shiny}&#9733;{/if}</span>
      <span class="bar"><span style={`width:${(100 * r.caught) / r.total}%`}></span></span>
    </h2>
    <div class="grid">
      {#each { length: r.hi - r.lo + 1 } as _, k}
        {@const x = r.lo + k}
        {#if show(x)}
          {@const c = has(caught, x)}
          {@const s = has(shiny, x)}
          <div class="cell" class:caught={c} class:shiny={s}
            title={c ? `#${x} ${speciesName(x, lang)}${s ? ' (shiny)' : ''}` : `#${x} ???`}>
            {#if hasArt(x)}
              <div class="spr" style={spriteStyle(x, 56)}></div>
            {:else}
              <div class="noart">#{x}</div>
            {/if}
            <span class="num">{x}</span>
            {#if s}<span class="star">&#9733;</span>{/if}
          </div>
        {/if}
      {/each}
    </div>
  </section>
{/each}

<style>
  .card {
    background: var(--card);
    border: 1px solid var(--line);
    border-radius: 16px;
    padding: 18px 20px;
    margin-bottom: 16px;
  }
  header { display: grid; grid-template-columns: 1fr auto; gap: 16px; align-items: center; }
  .who { display: flex; gap: 16px; align-items: center; }
  .partner {
    width: 88px; height: 88px; border-radius: 50%;
    background: var(--bg); display: grid; place-items: center; flex: none;
  }
  h1 { margin: 0; font-size: 26px; letter-spacing: 1px; }
  .sub { margin: 2px 0; }
  .meta { margin: 0; color: var(--muted); font-size: 13px; }
  .totals { display: flex; gap: 22px; text-align: center; color: var(--muted); font-size: 12px; }
  .big { font-size: 28px; font-weight: 700; color: var(--ink); }
  .big.gold { color: var(--gold); }
  .of { color: var(--muted); margin-left: 2px; }
  .actions { grid-column: 1 / -1; display: flex; gap: 10px; flex-wrap: wrap; }
  button {
    font: 600 14px system-ui, sans-serif;
    padding: 7px 14px;
    border-radius: 999px;
    border: 1px solid var(--line);
    background: var(--bg);
    color: var(--ink);
    cursor: pointer;
  }
  button.on { background: var(--ink); color: var(--bg); border-color: var(--ink); }
  .seg { display: flex; gap: 4px; }

  .badges h2 { margin: 0 0 10px; font-size: 16px; }
  .ladders { display: grid; gap: 6px; }
  .ladder { display: grid; grid-template-columns: 80px 1fr auto; gap: 10px; align-items: center; font-size: 13px; }
  .rname { font-weight: 600; }
  .pips { display: flex; gap: 5px; flex-wrap: wrap; }
  .pip { width: 14px; height: 14px; border-radius: 50%; border: 2px solid var(--line); box-sizing: border-box; }
  .pip.gap { margin-left: 8px; }
  .pip.won { background: var(--ok); border-color: var(--ok); }
  .pip.hard { box-shadow: 0 0 0 2px var(--gold); }
  .cnt { color: var(--muted); }

  .filters { display: flex; gap: 6px; margin: 22px 0 6px; flex-wrap: wrap; }
  .region h2 { display: flex; align-items: center; gap: 10px; font-size: 17px; margin: 22px 0 10px; }
  .rc { font-weight: 400; color: var(--muted); font-size: 14px; }
  .bar { flex: 1; height: 6px; background: var(--line); border-radius: 3px; overflow: hidden; max-width: 260px; }
  .bar span { display: block; height: 100%; background: var(--ok); }
  .grid { display: grid; grid-template-columns: repeat(auto-fill, minmax(64px, 1fr)); gap: 6px; }
  .cell {
    position: relative; height: 68px; border-radius: 10px;
    background: var(--card); border: 1px solid var(--line);
    display: grid; place-items: center;
  }
  .cell .spr { width: 56px; height: 56px; image-rendering: pixelated; filter: brightness(0); opacity: 0.18; }
  .cell.caught .spr { filter: none; opacity: 1; }
  .partner .spr { width: 80px; height: 80px; image-rendering: pixelated; }
  .cell.shiny { border-color: var(--gold); }
  .num { position: absolute; left: 5px; bottom: 2px; font-size: 10px; color: var(--muted); }
  .cell .star { position: absolute; right: 5px; top: 2px; }
  .star { color: var(--gold); }
  .noart { font-size: 12px; color: var(--muted); }
  .cell:not(.caught) .noart { opacity: 0.4; }

  @media (max-width: 640px) {
    header { grid-template-columns: 1fr; }
    .totals { justify-content: space-around; }
  }
</style>
