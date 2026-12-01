<script>
  let { data } = $props();
</script>

<svelte:head>
  <title>TamaPoke online Pokedex</title>
  <meta name="description" content="See the Pokedex a TamaPoke board has filled, and share it." />
</svelte:head>

<main>
  <h1>TamaPoke online Pokedex</h1>
  <p class="lede">
    Every TamaPoke board can publish the Pokedex it has filled. Open
    <b>SETTINGS &rarr; ONLINE</b> on the board to see its share code and QR code,
    or type <code>NETINFO</code> on its serial console.
  </p>

  <form method="GET" class="lookup">
    <label for="code">Share code</label>
    <div class="row">
      <input id="code" name="code" placeholder="K7QM-2XRA" autocomplete="off" autocapitalize="characters"
        spellcheck="false" maxlength="12" required />
      <button type="submit">View</button>
    </div>
    {#if data.bad}
      <p class="err">"{data.tried}" is not a share code. Codes are 8 letters and digits, like K7QM-2XRA.</p>
    {/if}
  </form>

  <section class="how">
    <h2>Setting a board up</h2>
    <ol>
      <li>Open the TamaPoke installer page and connect the board over USB.</li>
      <li>Under <b>Connect to Wi-Fi</b>, enter your network name and password.</li>
      <li>Press <b>Sync now</b>. The page shows the board's share link.</li>
    </ol>
    <p>After that the board syncs by itself, a little after a new species joins its
      Pokedex. It only uses Wi-Fi while sending, and never while a LAN battle is on.</p>
  </section>
</main>

<style>
  main { max-width: 560px; margin: 8vh auto 0; }
  h1 { font-size: 28px; margin: 0 0 8px; }
  .lede { color: var(--muted); }
  .lookup {
    margin: 28px 0;
    padding: 20px;
    background: var(--card);
    border: 1px solid var(--line);
    border-radius: 14px;
  }
  label { display: block; font-weight: 600; margin-bottom: 8px; }
  .row { display: flex; gap: 8px; }
  input {
    flex: 1;
    font: 600 20px/1 ui-monospace, monospace;
    letter-spacing: 2px;
    text-transform: uppercase;
    padding: 10px 12px;
    border-radius: 10px;
    border: 1px solid var(--line);
    background: var(--bg);
    color: var(--ink);
  }
  button {
    font: 600 16px system-ui, sans-serif;
    padding: 0 20px;
    border: 0;
    border-radius: 10px;
    background: var(--accent);
    color: #fff;
    cursor: pointer;
  }
  .err { color: var(--accent); margin: 10px 0 0; }
  .how h2 { font-size: 17px; }
  .how { color: var(--muted); }
</style>
