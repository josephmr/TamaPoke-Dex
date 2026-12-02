<script>
  // "Recently viewed": up to five other trainers this browser has looked at.
  // Names and creatures come fresh from /api/v1/trainers on every mount; only
  // the codes live in localStorage (see recent.js).
  import { onMount } from 'svelte';
  import { recentCodes, forget } from '$lib/recent.js';
  import { hasArt, spriteStyle, speciesName } from '$lib/dexdata.js';
  import { settings } from '$lib/settings.svelte.js';

  let { exclude = '' } = $props();
  const SHOW = 5;

  let list = $state([]);

  onMount(async () => {
    const codes = recentCodes().filter((c) => c !== exclude).slice(0, SHOW);
    if (!codes.length) return;
    try {
      const r = await fetch(`/api/v1/trainers?codes=${codes.join(',')}`);
      if (!r.ok) return;                      // a convenience, not content: just hide
      const got = await r.json();
      const known = new Set(got.map((t) => t.code));
      forget(codes.filter((c) => !known.has(c)));
      list = got;
    } catch {}
  });
</script>

{#if list.length}
  <nav class="recent" aria-label="Recently viewed trainers">
    <span class="label">Recently viewed</span>
    <ul>
      {#each list as t (t.code)}
        <li>
          <a href="/d/{t.code}" data-sveltekit-preload-data="tap">
            <span class="mon" title={t.pet ? speciesName(t.pet.dex, settings.lang) : 'No Pokémon yet'}>
              {#if t.pet}
                {#if hasArt(t.pet.dex)}<span class="spr" style={spriteStyle(t.pet.dex, 40)}></span>{:else}<span class="noart">#{t.pet.dex}</span>{/if}
                {#if t.pet.shiny}<span class="star" title="shiny">&#9733;</span>{/if}
              {/if}
            </span>
            <span class="txt">
              <span class="name">{t.trainer || 'TRAINER'}</span>
              <span class="code">{t.code}</span>
            </span>
          </a>
        </li>
      {/each}
    </ul>
  </nav>
{/if}

<style>
  /* Never in the prime space at the top of the main column. Narrow screens:
     a wrapping row at the bottom of the page, above the footer. Wide screens:
     floated into the top-right margin, which exists from 1480px (the column
     is 1040px, leaving 220px a side for the 188px strip and its gaps). */
  .recent { margin-top: 40px; }
  .label { display: block; font-size: 12px; font-weight: 600; color: var(--muted); margin-bottom: 6px; }
  ul { list-style: none; margin: 0; padding: 0; display: flex; flex-wrap: wrap; gap: 8px; }
  @media (min-width: 1480px) {
    .recent { position: fixed; top: 24px; right: 16px; width: 188px; margin: 0; z-index: 10; }
    ul { flex-direction: column; flex-wrap: nowrap; gap: 6px; }
  }
  a {
    display: flex; align-items: center; gap: 8px;
    padding: 4px 12px 4px 4px;
    background: var(--card); border: 1px solid var(--line); border-radius: 12px;
    color: var(--ink); text-decoration: none;
  }
  a:hover { border-color: var(--muted); }
  .mon { position: relative; width: 40px; height: 40px; flex: none; display: grid; place-items: center; }
  .spr { width: 40px; height: 40px; image-rendering: pixelated; }
  .noart { font-size: 11px; color: var(--muted); }
  .star { position: absolute; right: -2px; top: -4px; color: var(--gold); font-size: 12px; }
  .txt { display: flex; flex-direction: column; line-height: 1.2; min-width: 0; }
  .name { font-weight: 600; max-width: 12ch; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .code { font: 11px ui-monospace, monospace; color: var(--muted); letter-spacing: .5px; }
</style>
