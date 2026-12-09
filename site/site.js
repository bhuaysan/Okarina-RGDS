// Okarina RGDS download page: the SHA-256 copies, the nav marks the section in view. The page works without this file.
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
})();
