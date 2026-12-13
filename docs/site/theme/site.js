// Theme toggle, navigation drawer and client-side search. Works from file:// (no fetch).
(function () {
  "use strict";
  var doc = document.documentElement;
  var root = doc.getAttribute("data-root") || "";

  var themeButton = document.querySelector(".theme-toggle");
  if (themeButton) {
    themeButton.addEventListener("click", function () {
      var next = doc.dataset.theme === "dark" ? "light" : "dark";
      doc.dataset.theme = next;
      try { localStorage.setItem("theme", next); } catch (e) { /* storage may be blocked on file:// */ }
    });
  }

  var navButton = document.querySelector(".nav-toggle");
  if (navButton) {
    navButton.addEventListener("click", function () { document.body.classList.toggle("nav-open"); });
  }
  var current = document.querySelector(".sidebar a.current");
  if (current && current.scrollIntoView) {
    current.scrollIntoView({ block: "center" });
    window.scrollTo(0, 0);
  }

  var input = document.getElementById("search");
  var list = document.getElementById("search-results");
  var index = window.SEARCH_INDEX || [];
  if (!input || !list) { return; }
  var active = -1;
  var shown = [];

  function score(entry, terms, query) {
    var title = entry.t.toLowerCase();
    var plain = title.replace(/^.*::/, "");
    var text = title + " " + (entry.d || "").toLowerCase();
    var total = 0;
    for (var i = 0; i < terms.length; i++) {
      if (text.indexOf(terms[i]) < 0) { return 0; }
    }
    if (title === query || plain === query) { total += 100; }
    else if (plain.indexOf(query) === 0 || title.indexOf(query) === 0) { total += 60; }
    else if (title.indexOf(query) >= 0) { total += 30; }
    else { total += 5; }
    if (entry.k === "class" || entry.k === "struct" || entry.k === "module") { total += 8; }
    total -= Math.min(title.length, 60) / 20;
    return total;
  }

  function render() {
    list.innerHTML = "";
    if (!shown.length) {
      var empty = document.createElement("li");
      empty.className = "r-empty";
      empty.textContent = "No results";
      list.appendChild(empty);
      return;
    }
    shown.forEach(function (entry, i) {
      var item = document.createElement("li");
      if (i === active) { item.className = "active"; }
      var link = document.createElement("a");
      link.href = root + entry.u;
      var kind = document.createElement("span");
      kind.className = "r-kind";
      kind.textContent = entry.k;
      var title = document.createElement("span");
      title.className = "r-title";
      title.textContent = entry.t;
      link.appendChild(kind);
      link.appendChild(title);
      if (entry.d) {
        var desc = document.createElement("span");
        desc.className = "r-desc";
        desc.textContent = entry.d;
        link.appendChild(desc);
      }
      item.appendChild(link);
      list.appendChild(item);
    });
  }

  function search() {
    var query = input.value.trim().toLowerCase();
    if (!query) { list.hidden = true; return; }
    var terms = query.split(/\s+/);
    var scored = [];
    for (var i = 0; i < index.length; i++) {
      var s = score(index[i], terms, query);
      if (s > 0) { scored.push([s, index[i]]); }
    }
    scored.sort(function (a, b) { return b[0] - a[0]; });
    shown = scored.slice(0, 40).map(function (pair) { return pair[1]; });
    active = shown.length ? 0 : -1;
    render();
    list.hidden = false;
  }

  input.addEventListener("input", search);
  input.addEventListener("focus", function () { if (input.value.trim()) { search(); } });
  input.addEventListener("keydown", function (event) {
    if (event.key === "ArrowDown" || event.key === "ArrowUp") {
      if (!shown.length) { return; }
      event.preventDefault();
      active = (active + (event.key === "ArrowDown" ? 1 : shown.length - 1)) % shown.length;
      render();
      var item = list.children[active];
      if (item && item.scrollIntoView) { item.scrollIntoView({ block: "nearest" }); }
    } else if (event.key === "Enter") {
      if (active >= 0 && shown[active]) { window.location.href = root + shown[active].u; }
    } else if (event.key === "Escape") {
      list.hidden = true;
      input.blur();
    }
  });
  document.addEventListener("keydown", function (event) {
    var tag = (event.target.tagName || "").toLowerCase();
    if (event.key === "/" && tag !== "input" && tag !== "textarea") {
      event.preventDefault();
      input.focus();
      input.select();
    }
  });
  document.addEventListener("click", function (event) {
    if (!event.target.closest || !event.target.closest(".search")) { list.hidden = true; }
  });
})();
