<script>
  import { onMount } from 'svelte';
  import { page } from '$app/state';
  import { goto } from '$app/navigation';
  import { settings } from '$lib/settings.svelte.js';
  import { DEX, speciesName, hasArt, spriteStyle, bitsFromB64, has, badgeArt, badgeStyle } from '$lib/dexdata.js';

  let { data } = $props();
  const d = $derived(data.dex);
  const caught = $derived(bitsFromB64(d.caught));
  const shiny = $derived(bitsFromB64(d.shiny));

  const lang = $derived(settings.lang);
  let filter = $state('all'); // all | caught | missing | shiny

  // The badge strip: only what has been EARNED, grouped by region. Bits 0..gyms-1
  // are the gym badges; the last leader is the champion, shown as a trophy.
  // A badge won only on hard still counts as earned, with the halo.
  const badgeGroups = $derived(
    DEX.ladders
      .map((lad, r) => {
        const b = d.badges[r] || { easy: 0, hard: 0 };
        const won = b.easy | b.hard;
        const items = [];
        for (let k = 0; k < DEX.gyms && k < lad.leaders.length; k++)
          if ((won >> k) & 1) items.push({ k, L: lad.leaders[k], hard: !!((b.hard >> k) & 1) });
        const c = lad.leaders.length - 1;
        const champ = c >= DEX.gyms && (won >> c) & 1 ? { L: lad.leaders[c], hard: !!((b.hard >> c) & 1) } : null;
        return { r, region: lad.region, art: badgeArt(r), items, champ };
      })
      .filter((g) => g.items.length || g.champ)
  );

  // ?view=timeline, so the timeline can be linked to directly
  const view = $derived(page.url.searchParams.get('view') === 'timeline' ? 'timeline' : 'dex');
  function setView(v) {
    const u = new URL(page.url);
    if (v === 'timeline') u.searchParams.set('view', 'timeline');
    else u.searchParams.delete('view');
    goto(u, { replaceState: true, noScroll: true, keepFocus: true });
  }

  // The timeline. Events are [dex, kind (0 registered, 1 shiny), at ms, baseline],
  // newest first. `at` is when the SERVER first saw it, not when it was caught.
  // Baseline events were already there at the first sync, so their real date is
  // unknown and they are shown as one group rather than spread over days.
  const events = $derived((d.events || []).filter((e) => e[0] >= 1 && e[0] <= DEX.dexCount));
  // one entry per species per sync: a species registered shiny is one line
  function entries(list) {
    const out = [];
    const byKey = new Map();
    for (const [x, kind, at] of list) {
      const k = `${at}:${x}`;
      let e = byKey.get(k);
      if (!e) {
        e = { x, at, reg: false, shiny: false };
        byKey.set(k, e);
        out.push(e);
      }
      if (kind === 0) e.reg = true;
      else e.shiny = true;
    }
    return out;
  }
  const dated = $derived(entries(events.filter((e) => !e[3])));
  const baseline = $derived(entries(events.filter((e) => e[3])).sort((a, b) => a.x - b.x));
  const baselineAt = $derived(events.reduce((m, e) => (e[3] && e[2] > m ? e[2] : m), 0));

  // Days and times are the VIEWER's, so they are only worked out in the
  // browser: on the server they would come out in the server's time zone.
  let mounted = $state(false);
  onMount(() => (mounted = true));
  const dayFmt = { weekday: 'short', day: 'numeric', month: 'short', year: 'numeric' };
  function dayLabel(ms) {
    const day = new Date(ms).setHours(0, 0, 0, 0);
    const today = new Date().setHours(0, 0, 0, 0);
    if (day === today) return 'Today';
    // a day apart, allowing for a DST change in between
    if (Math.round((today - day) / 86400000) === 1) return 'Yesterday';
    return new Date(ms).toLocaleDateString(undefined, dayFmt);
  }
  const days = $derived.by(() => {
    if (!mounted) return [];
    const out = [];
    for (const e of dated) {
      const label = dayLabel(e.at);
      if (!out.length || out[out.length - 1].label !== label) out.push({ label, items: [] });
      out[out.length - 1].items.push(e);
    }
    return out;
  });
  const clock = (ms) => new Date(ms).toLocaleTimeString(undefined, { hour: '2-digit', minute: '2-digit' });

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
      {#if dated.length}
        <p class="meta">
          Latest: <a href="?view=timeline" onclick={(e) => { e.preventDefault(); setView('timeline'); }}
            >{speciesName(dated[0].x, lang)}{#if dated[0].shiny && !dated[0].reg}&nbsp;(shiny){/if}</a>, {ago(dated[0].at)}
        </p>
      {/if}
    </div>
  </div>
  <div class="totals">
    <div><span class="big">{total}</span><span class="of">/ {DEX.dexCount}</span><br />registered</div>
    <div><span class="big gold">{totalShiny}</span><br />shiny</div>
    <div><span class="big">{d.medals}</span><br />medals</div>
  </div>
  {#if badgeGroups.length}
    <div class="badgestrip" aria-label="Badges">
      {#each badgeGroups as g}
        <span class="bgroup" role="group" aria-label={g.region}>
          <span class="bregion">{g.region}</span>
          {#each g.items as it}
            {@const tip = `${it.L.name} · ${it.L.title} (${g.region})${it.hard ? ' · hard' : ''}`}
            {#if g.art}
              <span class="badge" class:hard={it.hard} title={tip} role="img" aria-label={tip}
                style={badgeStyle(g.r, it.k)}></span>
            {:else}
              <span class="badge disc" class:hard={it.hard} title={tip} role="img" aria-label={tip}>
                <span style={`background:${DEX.typeColors[it.L.type] || '#888'}`}></span>
              </span>
            {/if}
          {/each}
          {#if g.champ}
            {@const tip = `Beat the ${g.region} champion (${g.champ.L.name})${g.champ.hard ? ' · hard' : ''}`}
            <span class="badge champ" class:hard={g.champ.hard} title={tip} role="img" aria-label={tip}>&#127942;</span>
          {/if}
        </span>
      {/each}
    </div>
  {/if}
  <div class="actions">
    <button onclick={share}>{copied ? 'Link copied' : 'Share'}</button>
  </div>
</header>


<div class="toolbar">
  <div class="tabs" role="tablist" aria-label="View">
    {#each [['dex', 'Pokédex'], ['timeline', 'Timeline']] as [k, label]}
      <button role="tab" class="tab" class:on={view === k} aria-selected={view === k}
        onclick={() => setView(k)}>{label}</button>
    {/each}
  </div>
  {#if view === 'dex'}
    <label class="show">
      Show
      <select bind:value={filter}>
        <option value="all">All ({DEX.dexCount})</option>
        <option value="caught">Registered ({total})</option>
        <option value="missing">Missing ({DEX.dexCount - total})</option>
        <option value="shiny">Shiny ({totalShiny})</option>
      </select>
    </label>
  {/if}
</div>

{#if view === 'timeline'}
  <section class="timeline">
    {#if !mounted}
      <p class="hint">Loading the timeline&hellip;</p>
    {:else}
      {#if !dated.length}
        <p class="hint">Nothing new since the first sync. New species show up here after the board syncs.</p>
      {/if}
      {#each days as day}
        <h2 class="day">{day.label}</h2>
        <ol class="events">
          {#each day.items as e}
            <li class="ev">
              <div class="evspr">
                {#if hasArt(e.x)}<div class="spr" style={spriteStyle(e.x, 48)}></div>{:else}<span class="noart">#{e.x}</span>{/if}
              </div>
              <div class="evtext">
                <span class="evname">{speciesName(e.x, lang)}</span>
                <span class="evnum">#{e.x}</span>
                {#if e.reg}
                  <span class="tag">registered</span>
                  {#if e.shiny}<span class="tag shinytag">&#9733; shiny</span>{/if}
                {:else}
                  <span class="tag shinytag">&#9733; first shiny</span>
                {/if}
              </div>
              <time class="evtime" datetime={new Date(e.at).toISOString()}
                title="When the board synced it, not the moment it was caught">{clock(e.at)}</time>
            </li>
          {/each}
        </ol>
      {/each}
      {#if baseline.length}
        <details class="card base">
          <summary>
            Registered by {new Date(baselineAt).toLocaleDateString(undefined, dayFmt)}
            <span class="rc">&middot; {baseline.length} species, before the timeline began</span>
          </summary>
          <div class="grid">
            {#each baseline as e}
              <div class="cell caught" class:shiny={e.shiny}
                title={`#${e.x} ${speciesName(e.x, lang)}${e.shiny ? ' (shiny)' : ''}`}>
                {#if hasArt(e.x)}<div class="spr" style={spriteStyle(e.x, 56)}></div>{:else}<div class="noart">#{e.x}</div>{/if}
                <span class="num">{e.x}</span>
                {#if e.shiny}<span class="star">&#9733;</span>{/if}
              </div>
            {/each}
          </div>
        </details>
      {/if}
    {/if}
  </section>
{:else}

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
{/if}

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

  /* earned badges: the board's own 32px art, a region per group */
  .badgestrip { grid-column: 1 / -1; display: flex; flex-wrap: wrap; gap: 8px; }
  /* one tinted box per region, named, so the grouping reads as grouping */
  .bgroup {
    display: flex; flex-wrap: wrap; align-items: center; gap: 6px;
    background: var(--bg); border: 1px solid var(--line); border-radius: 12px;
    padding: 5px 10px 5px 8px;
  }
  .bregion {
    font-size: 11px; font-weight: 700; letter-spacing: 0.06em; color: var(--muted);
    margin-right: 2px;
  }
  .badge {
    width: 32px; height: 32px; flex: none; border-radius: 50%;
    image-rendering: pixelated; display: grid; place-items: center;
  }
  /* beaten on hard: a gold ring, as the board draws concentric gold circles */
  .badge.hard { box-shadow: 0 0 0 2px var(--card), 0 0 0 4px var(--gold); }
  .badge.disc span { width: 24px; height: 24px; border-radius: 50%; border: 1px solid var(--ink); box-sizing: border-box; }
  .badge.champ { font-size: 22px; line-height: 1; }

  /* the view tabs and, on the Pokedex view, the filter: one line */
  .toolbar {
    display: flex; align-items: flex-end; justify-content: space-between; gap: 12px;
    margin: 24px 0 4px; border-bottom: 1px solid var(--line);
  }
  .tabs { display: flex; gap: 4px; }
  button.tab {
    border: 0; border-radius: 0; background: none; color: var(--muted);
    padding: 8px 12px 10px; margin-bottom: -1px; font-size: 15px;
    border-bottom: 3px solid transparent;
  }
  button.tab:hover { color: var(--ink); }
  button.tab.on { color: var(--ink); background: none; border-bottom-color: var(--accent); }
  .show { display: flex; align-items: center; gap: 8px; font-size: 13px; color: var(--muted); padding-bottom: 7px; }
  .show select {
    font: 600 13px system-ui, sans-serif; color: var(--ink); background: var(--card);
    border: 1px solid var(--line); border-radius: 8px; padding: 5px 8px; cursor: pointer;
  }

  .timeline { margin-top: 8px; }
  .hint { color: var(--muted); margin: 18px 0; }
  .day { font-size: 16px; margin: 22px 0 8px; }
  .events { list-style: none; margin: 0; padding: 0; display: grid; gap: 6px; }
  .ev {
    display: grid; grid-template-columns: 56px 1fr auto; gap: 12px; align-items: center;
    background: var(--card); border: 1px solid var(--line); border-radius: 12px; padding: 6px 14px 6px 6px;
  }
  .evspr { width: 56px; height: 56px; display: grid; place-items: center; }
  .evspr .spr { width: 48px; height: 48px; image-rendering: pixelated; }
  .evtext { display: flex; flex-wrap: wrap; align-items: baseline; gap: 4px 10px; }
  .evname { font-weight: 600; }
  .evnum, .evtime { color: var(--muted); font-size: 13px; }
  .tag { font-size: 12px; color: var(--muted); }
  .shinytag { color: var(--gold); font-weight: 600; }
  .base { margin-top: 22px; }
  .base summary { cursor: pointer; font-weight: 600; }
  .base .grid { margin-top: 14px; }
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
