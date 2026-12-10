// a1edit.app: reveals, release links, and the little editor in the hero.
(() => {
  const $ = (s, r = document) => r.querySelector(s);
  const $$ = (s, r = document) => Array.from(r.querySelectorAll(s));
  const reduced = matchMedia("(prefers-reduced-motion: reduce)").matches;
  window.__a1ready = true;

  // Nav background once the page moves
  const nav = $("#nav");
  const onScroll = () => nav.classList.toggle("scrolled", scrollY > 8);
  addEventListener("scroll", onScroll, { passive: true });
  onScroll();

  // Reveal on scroll, staggered within a parent
  const io = new IntersectionObserver((entries) => {
    for (const e of entries) {
      if (!e.isIntersecting) continue;
      e.target.classList.add("in");
      io.unobserve(e.target);
    }
  }, { rootMargin: "0px 0px -8% 0px", threshold: 0.08 });
  const groups = new Map();
  for (const el of $$(".reveal")) {
    const p = el.parentElement;
    const i = groups.get(p) || 0;
    groups.set(p, i + 1);
    el.style.setProperty("--d", `${Math.min(i, 6) * 0.07}s`);
    io.observe(el);
  }

  // Count-up numbers and the speed meter
  const fmt = new Intl.NumberFormat("en-US");
  const once = (el, fn) => {
    const o = new IntersectionObserver(([e]) => { if (e.isIntersecting) { fn(); o.disconnect(); } }, { threshold: 0.5 });
    o.observe(el);
  };
  for (const b of $$("[data-count]")) {
    const to = +b.dataset.count;
    once(b, () => {
      if (reduced) return;
      const t0 = performance.now();
      const dur = 1400;
      const tick = (t) => {
        const k = Math.min(1, (t - t0) / dur);
        b.textContent = fmt.format(Math.round(to * (1 - Math.pow(1 - k, 4))));
        if (k < 1) requestAnimationFrame(tick);
      };
      requestAnimationFrame(tick);
    });
  }
  for (const m of $$(".meter")) once(m, () => m.classList.add("in"));

  // The big screenshot leans back and settles flat as it scrolls in
  const tilt = $("#tilt");
  if (tilt && !reduced) {
    let queued = false;
    const update = () => {
      queued = false;
      const r = tilt.getBoundingClientRect();
      const k = Math.max(0, Math.min(1, (innerHeight - r.top) / (innerHeight * 0.85)));
      tilt.style.transform = `rotateX(${(1 - k) * 22}deg) scale(${0.92 + k * 0.08})`;
    };
    addEventListener("scroll", () => { if (!queued) { queued = true; requestAnimationFrame(update); } }, { passive: true });
    update();
  }

  // Downloads: guess the platform, then point every button at the real file
  const ua = navigator.userAgent;
  const platform = (navigator.userAgentData && navigator.userAgentData.platform) || navigator.platform || "";
  const os = /Win/i.test(platform) || /Windows/.test(ua) ? "windows"
    : /Mac/i.test(platform) || /Mac OS X/.test(ua) ? (/iPhone|iPad/.test(ua) ? null : "mac")
    : /Linux|X11/i.test(platform + ua) && !/Android/.test(ua) ? "linux" : null;
  const osName = { windows: "Windows", mac: "macOS", linux: "Linux" };
  if (os) {
    const card = $(`.dl[data-os="${os}"]`);
    if (card) card.classList.add("mine");
    for (const l of $$("[data-primary-label]")) l.textContent = `Download for ${osName[os]}`;
  }

  fetch("/api/release").then((r) => (r.ok ? r.json() : null)).then((rel) => {
    if (!rel || !rel.assets) return;
    for (const a of $$("[data-asset]")) {
      const hit = rel.assets.find((x) => x.name.endsWith(a.dataset.asset));
      if (hit) {
        a.href = hit.url;
        a.title = `${hit.name} · ${(hit.size / 1048576).toFixed(0)} MB`;
      }
    }
    for (const t of $$("[data-release-tag]")) t.textContent = rel.tag;
    for (const n of $$("[data-release-name]")) n.textContent = rel.name;
    if (os) {
      const first = $(`.dl[data-os="${os}"] [data-asset]`);
      if (first && first.href.includes("/download/")) {
        for (const p of $$("[data-primary-download]")) p.href = first.href;
      }
    }
  }).catch(() => {});

  // Keyboard section: keys light up as they're pressed anywhere on the page
  const keyCaps = new Map();
  for (const k of $$(".krow kbd")) keyCaps.set(k.textContent.trim().toLowerCase(), k);

  // ---- The demo editor ----
  const demo = $("#demo");
  const video = $("#demoVideo");
  if (!demo || !video) return;
  const FPS = 24;
  const DUR = 12;
  const body = $("#tlBody");
  const ph = $("#playhead");
  const tc = $("#demoTc");
  const rateEl = $("#demoRate");
  const title = $("#demoTitle");
  const fade = $("#demoFade");
  const hint = $("#demoHint");
  let rate = 0; // 0 stopped, otherwise frames-per-second multiplier (negative is reverse)
  let t = 0;
  let last = 0;
  let armed = false;

  // Ruler: a tick every half second, a label every two
  const ruler = $("#tlRuler");
  for (let s = 0; s <= DUR * 2; s++) {
    const x = (s / (DUR * 2)) * 100;
    const i = document.createElement("i");
    i.style.left = `${x}%`;
    if (s % 4 === 0) {
      i.className = "major";
      if (s < DUR * 2) {
        const b = document.createElement("b");
        b.style.left = `${x}%`;
        b.textContent = `00:${String(s / 2).padStart(2, "0")}`;
        ruler.appendChild(b);
      }
    }
    ruler.appendChild(i);
  }

  // A waveform for the score, seeded so it looks the same every visit
  const wave = $("#wave");
  const drawWave = () => {
    const dpr = Math.min(2, devicePixelRatio || 1);
    const w = wave.clientWidth, h = wave.clientHeight;
    if (!w) return;
    wave.width = w * dpr; wave.height = h * dpr;
    const g = wave.getContext("2d");
    g.scale(dpr, dpr);
    let seed = 7;
    const rnd = () => ((seed = (seed * 16807) % 2147483647) / 2147483647);
    g.fillStyle = "rgba(140, 230, 180, 0.75)";
    const mid = h / 2 + 4;
    for (let x = 0; x < w; x += 2) {
      const p = x / w;
      const env = 0.35 + 0.45 * Math.abs(Math.sin(p * Math.PI * 5.2)) * (0.6 + 0.4 * Math.sin(p * 31));
      const a = Math.max(1, env * (0.5 + rnd() * 0.5) * (h / 2 - 6));
      g.fillRect(x, mid - a, 1.2, a * 2);
    }
  };
  drawWave();
  addEventListener("resize", drawWave);

  const timecode = (s) => {
    const f = Math.floor(s * FPS + 1e-6);
    const ff = f % FPS, ss = Math.floor(f / FPS) % 60, mm = Math.floor(f / FPS / 60);
    return `00:${String(mm).padStart(2, "0")}:${String(ss).padStart(2, "0")}:${String(ff).padStart(2, "0")}`;
  };

  const paint = () => {
    const p = t / DUR;
    ph.style.left = `${p * 100}%`;
    ph.setAttribute("aria-valuenow", t.toFixed(2));
    ph.setAttribute("aria-valuetext", timecode(t));
    tc.textContent = timecode(t);
    title.classList.toggle("on", t >= 1 && t < 5);
    // Dip to black around the second cut
    const d = Math.abs(t - 8);
    fade.style.opacity = d < 0.3 ? String((1 - d / 0.3) * 0.85) : "0";
  };

  const seek = (s) => {
    t = Math.max(0, Math.min(DUR - 1 / FPS, s));
    if (Math.abs(video.currentTime - t) > 0.02) {
      try { video.currentTime = t; } catch (_) {}
    }
    paint();
  };

  const setRate = (r) => {
    rate = r;
    demo.classList.toggle("playing", r !== 0);
    $("#demoPlay").setAttribute("aria-label", r ? "Pause" : "Play");
    rateEl.textContent = r === 0 ? "1×" : `${r < 0 ? "−" : ""}${Math.abs(r)}×`;
    if (r > 0) {
      video.playbackRate = r;
      if (video.currentTime >= DUR - 0.05) video.currentTime = 0;
      video.play().catch(() => {});
    } else {
      video.pause();
    }
    last = performance.now();
    if (r !== 0) requestAnimationFrame(loop);
  };

  const loop = (now) => {
    if (rate === 0) return;
    const dt = (now - last) / 1000;
    last = now;
    if (rate > 0) {
      t = video.currentTime;
      if (video.ended || t >= DUR - 0.04) { video.currentTime = 0; t = 0; video.play().catch(() => {}); }
      paint();
    } else {
      // Browsers can't play backwards, so reverse shuttle steps by seeking
      let nt = t + rate * dt;
      if (nt <= 0) { nt = 0; setRate(0); }
      seek(nt);
    }
    requestAnimationFrame(loop);
  };

  const shuttle = (dir) => {
    if (dir === 0) return setRate(0);
    const same = Math.sign(rate) === dir;
    const next = same ? Math.min(8, Math.abs(rate) * 2) : 1;
    setRate(dir * next);
  };

  const step = (n) => { setRate(0); seek(Math.round(t * FPS + n) / FPS); };

  const useHint = () => { if (!armed) { armed = true; hint.classList.add("used"); } };

  // Playhead dragging anywhere on the timeline
  const fromPointer = (e) => {
    const r = body.getBoundingClientRect();
    return ((e.clientX - r.left) / r.width) * DUR;
  };
  let dragging = false;
  let wasPlaying = 0;
  body.addEventListener("pointerdown", (e) => {
    useHint();
    dragging = true;
    wasPlaying = rate;
    if (rate) setRate(0);
    body.setPointerCapture(e.pointerId);
    seek(fromPointer(e));
    ph.focus({ preventScroll: true });
  });
  body.addEventListener("pointermove", (e) => { if (dragging) seek(fromPointer(e)); });
  const end = () => { if (dragging) { dragging = false; if (wasPlaying > 0) setRate(wasPlaying); } };
  body.addEventListener("pointerup", end);
  body.addEventListener("pointercancel", end);

  for (const b of $$(".transport-btns button")) {
    b.addEventListener("click", () => {
      useHint();
      const act = b.dataset.act;
      if (act === "play") setRate(rate ? 0 : 1);
      else if (act === "back") step(-1);
      else if (act === "fwd") step(1);
      else if (act === "start") { setRate(0); seek(0); }
      else if (act === "end") { setRate(0); seek(DUR); }
    });
  }

  // Keys work while the demo is mostly on screen. Space only once the
  // demo has been used, so it never steals page scrolling by surprise.
  let visible = false;
  new IntersectionObserver(([e]) => { visible = e.intersectionRatio > 0.45; if (!visible && rate) setRate(0); }, { threshold: [0, 0.45, 1] }).observe(demo);

  addEventListener("keydown", (e) => {
    if (e.metaKey || e.ctrlKey || e.altKey) return;
    const tag = (document.activeElement && document.activeElement.tagName) || "";
    if (/INPUT|TEXTAREA|SELECT/.test(tag)) return;
    const k = e.key.toLowerCase();
    const cap = keyCaps.get(k);
    if (cap) { cap.classList.add("hit"); setTimeout(() => cap.classList.remove("hit"), 140); }
    if (!visible) return;
    let handled = true;
    if (k === "l") shuttle(1);
    else if (k === "j") shuttle(-1);
    else if (k === "k") shuttle(0);
    else if (k === "arrowright") step(e.shiftKey ? 5 : 1);
    else if (k === "arrowleft") step(e.shiftKey ? -5 : -1);
    else if (k === "home") { setRate(0); seek(0); }
    else if (k === "end") { setRate(0); seek(DUR); }
    else if (k === " " && (armed || demo.contains(document.activeElement))) setRate(rate ? 0 : 1);
    else handled = false;
    if (handled) { useHint(); e.preventDefault(); }
  });

  video.addEventListener("loadeddata", paint);
  paint();
})();
