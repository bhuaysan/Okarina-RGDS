// Okarina RGDS download page: the SHA-256 copies, the nav marks the section in view, the forest moves and its fireflies fly. The page works without this file.
(() => {
  for (const button of document.querySelectorAll("[data-copy]")) {
    button.addEventListener("click", async () => {
      const target = document.querySelector(button.dataset.copy);
      if (!target) return;
      try {
        await navigator.clipboard.writeText(target.textContent.trim());
        button.textContent = "Copied";
      } catch {
        const range = document.createRange();
        range.selectNodeContents(target);
        getSelection().removeAllRanges();
        getSelection().addRange(range);
        button.textContent = "Selected";
      }
      setTimeout(() => { button.textContent = "Copy"; }, 1800);
    });
  }

  const top = document.querySelector(".top");
  const links = [...document.querySelectorAll(".top nav a")];
  const sections = links.map((a) => document.querySelector(a.getAttribute("href"))).filter(Boolean);
  const mark = () => {
    top.classList.toggle("scrolled", scrollY > 8);
    let current = sections[0];
    for (const s of sections) if (s.getBoundingClientRect().top < innerHeight * 0.35) current = s;
    if (current && current.id === "main") current = sections[0];
    for (const a of links) a.toggleAttribute("aria-current", a.getAttribute("href") === `#${current.id}`);
    for (const a of links) if (a.hasAttribute("aria-current")) a.setAttribute("aria-current", "true");
  };
  addEventListener("scroll", mark, { passive: true });
  mark();

  // A link to one question (the hero's "Is this legal?") opens that question.
  const openTarget = () => {
    const t = location.hash && document.getElementById(location.hash.slice(1));
    if (t && t.tagName === "DETAILS") t.open = true;
  };
  addEventListener("hashchange", openTarget);
  openTarget();

  // The forest: --p is how far down the page is scrolled (0 at the top, 1 at the bottom); style.css
  // moves each layer through its own travel by it. With reduced motion the forest stands still.
  const forest = document.querySelector(".forest");
  if (!forest) return;
  const still = matchMedia("(prefers-reduced-motion: reduce)").matches;
  if (!still) {
    let queued = false;
    const move = () => {
      queued = false;
      const room = document.documentElement.scrollHeight - innerHeight;
      forest.style.setProperty("--p", room > 0 ? Math.min(1, Math.max(0, scrollY / room)).toFixed(4) : "0");
    };
    const ask = () => { if (!queued) { queued = true; requestAnimationFrame(move); } };
    addEventListener("scroll", ask, { passive: true });
    addEventListener("resize", ask);
    move();
  }

  // Fireflies, the same ones on every visit: far ones small and higher up among the distant trunks,
  // near ones larger and low over the clearing. Each gets one of the five loops in style.css (w0–w4).
  let seed = 5;
  const rand = () => {
    seed = (seed + 0x6d2b79f5) | 0;
    let t = Math.imul(seed ^ (seed >>> 15), 1 | seed);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
  const addFlies = (group, count, far) => {
    if (!group) return;
    for (let i = 0; i < count; i++) {
      const fly = document.createElement("div");
      fly.className = "fly";
      fly.style.left = `${(4 + rand() * 88).toFixed(1)}%`;
      fly.style.top = `${(far ? 30 + rand() * 40 : 48 + rand() * 42).toFixed(1)}%`;
      fly.style.setProperty("--path", `w${Math.floor(rand() * 5)}`);
      fly.style.setProperty("--dur", `${(far ? 26 + rand() * 22 : 18 + rand() * 16).toFixed(1)}s`);
      fly.style.setProperty("--delay", `${(-rand() * 40).toFixed(1)}s`);
      const light = document.createElement("div");
      light.className = "fly-light";
      light.style.setProperty("--size", `${far ? 3 : rand() < 0.5 ? 4 : 5}px`);
      light.style.setProperty("--blink", `${(3 + rand() * 5).toFixed(1)}s`);
      light.style.setProperty("--blink-delay", `${(-rand() * 8).toFixed(1)}s`);
      fly.append(light);
      group.append(fly);
    }
  };
  addFlies(forest.querySelector(".flies-back"), 13, true);
  addFlies(forest.querySelector(".flies-front"), 9, false);
})();
