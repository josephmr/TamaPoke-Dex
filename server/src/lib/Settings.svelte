<script>
  // The floating settings cog, bottom right of every page. The panel opens out
  // of the cog; new settings go inside it as more .row entries.
  import { onMount, tick } from 'svelte';
  import { scale } from 'svelte/transition';
  import { settings, LANGS, loadSettings, saveSettings } from '$lib/settings.svelte.js';

  let open = $state(false);
  let root;
  let cog;
  let first;

  onMount(loadSettings);

  async function toggle() {
    open = !open;
    if (open) {
      await tick();
      first?.focus();
    }
  }

  function close(refocus) {
    if (!open) return;
    open = false;
    if (refocus) cog?.focus();
  }

  function onPointerDown(e) {
    if (open && root && !root.contains(e.target)) close(false);
  }

  function onKeyDown(e) {
    if (e.key === 'Escape') close(true);
  }
</script>

<svelte:window onpointerdown={onPointerDown} onkeydown={onKeyDown} />

<div class="settings" bind:this={root}>
  {#if open}
    <div class="panel" id="settings-panel" role="dialog" aria-label="Settings"
      transition:scale={{ duration: 140, start: 0.85, opacity: 0 }}>
      <h2>Settings</h2>
      <label class="row">
        <span>Pokémon names</span>
        <select bind:this={first} bind:value={settings.lang} onchange={saveSettings}>
          {#each LANGS as [k, name]}
            <option value={k}>{name}</option>
          {/each}
        </select>
      </label>
    </div>
  {/if}
  <button class="cog" class:open bind:this={cog} onclick={toggle}
    aria-label="Settings" aria-expanded={open} aria-controls="settings-panel">
    <svg viewBox="0 0 24 24" width="22" height="22" aria-hidden="true">
      <circle cx="12" cy="12" r="9" fill="none" stroke="currentColor" stroke-width="3.2"
        stroke-dasharray="3.534 3.534" />
      <circle cx="12" cy="12" r="6" fill="none" stroke="currentColor" stroke-width="3" />
    </svg>
  </button>
</div>

<style>
  .settings {
    position: fixed;
    right: 18px;
    bottom: 18px;
    z-index: 20;
  }
  .cog {
    width: 46px;
    height: 46px;
    border-radius: 50%;
    border: 1px solid var(--line);
    background: var(--card);
    color: var(--muted);
    display: grid;
    place-items: center;
    padding: 0;
    cursor: pointer;
    box-shadow: 0 2px 10px rgb(0 0 0 / 0.12);
    transition: color 0.15s, transform 0.25s;
  }
  .cog:hover,
  .cog.open { color: var(--ink); }
  .cog.open { transform: rotate(60deg); }
  .cog:focus-visible { outline: 2px solid var(--accent); outline-offset: 2px; }

  .panel {
    position: absolute;
    right: 0;
    bottom: calc(100% + 10px);
    transform-origin: bottom right;
    width: 240px;
    max-width: calc(100vw - 36px);
    box-sizing: border-box;
    background: var(--card);
    border: 1px solid var(--line);
    border-radius: 14px;
    padding: 14px 16px 16px;
    box-shadow: 0 8px 28px rgb(0 0 0 / 0.18);
  }
  h2 {
    margin: 0 0 10px;
    font-size: 13px;
    font-weight: 600;
    color: var(--muted);
    text-transform: uppercase;
    letter-spacing: 0.06em;
  }
  .row {
    display: grid;
    gap: 5px;
    font-size: 14px;
  }
  select {
    font: inherit;
    padding: 7px 10px;
    border-radius: 8px;
    border: 1px solid var(--line);
    background: var(--bg);
    color: var(--ink);
  }

  @media (prefers-reduced-motion: reduce) {
    .cog { transition: none; }
  }
</style>
