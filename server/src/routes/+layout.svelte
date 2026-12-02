<script>
  import Settings from '$lib/Settings.svelte';
  import RecentTrainers from '$lib/RecentTrainers.svelte';
  import { page } from '$app/state';

  let { children } = $props();
</script>

<div class="page">
  {@render children()}
  <!-- One place for every page: a row above the footer on narrow screens,
       floated into the right margin where there is one. Keyed on the code so
       moving between trainers refetches and re-excludes the one on screen. -->
  {#key page.params.code}<RecentTrainers exclude={page.params.code || ''} />{/key}
  <footer>
    TamaPoke online Pokedex &middot; a personal, non-commercial fan project.
    Sprites from the <a href="https://sprites.pmdcollab.org/">PMD SpriteCollab</a> (CC BY-NC 4.0).
    Gym badges by Stephen Griffiths, <a href="https://github.com/SteGriff/pokemon-badges">SteGriff/pokemon-badges</a>
    (CC BY 3.0), and Kalos badges by
    <a href="https://www.deviantart.com/marilltachiquin/art/Simple-Kalos-Region-Badges-Pokemon-X-Y-410369360">MarillTachiquin</a>.
    Pok&eacute;mon is &copy; Nintendo / Creatures / GAME FREAK; this site is not affiliated with them.
  </footer>
</div>

<Settings />

<style>
  :global(:root) {
    --bg: #f4f1e8;
    --card: #fffdf7;
    --ink: #2b2b2b;
    --muted: #7a7466;
    --line: #e3ddcc;
    --accent: #d9443a;
    --ok: #3f9b5b;
    --gold: #e0a800;
    color-scheme: light dark;
  }
  @media (prefers-color-scheme: dark) {
    :global(:root) {
      --bg: #17181b;
      --card: #202226;
      --ink: #ecebe6;
      --muted: #9a978e;
      --line: #33363c;
    }
  }
  :global(body) {
    margin: 0;
    background: var(--bg);
    color: var(--ink);
    font: 15px/1.45 system-ui, -apple-system, 'Segoe UI', sans-serif;
  }
  :global(a) { color: var(--accent); }
  .page {
    max-width: 1040px;
    margin: 0 auto;
    padding: 24px 16px 88px; /* room for the settings cog */
  }
  footer {
    margin-top: 48px;
    font-size: 12px;
    color: var(--muted);
    text-align: center;
  }
</style>
