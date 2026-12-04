(function () {
  "use strict";

  var path = location.pathname.replace(/\\/g, "/");
  var here = path.slice(path.lastIndexOf("/") + 1) || "index.html";

  document.querySelectorAll(".side a, .bar nav a").forEach(function (a) {
    var href = (a.getAttribute("href") || "").split("#")[0];
    var tail = href.slice(href.lastIndexOf("/") + 1);
    if (tail && tail === here) a.classList.add("on");
  });

  document.querySelectorAll("pre").forEach(function (pre) {
    var btn = document.createElement("button");
    btn.className = "copy";
    btn.type = "button";
    btn.textContent = "copy";
    btn.addEventListener("click", function () {
      var text = pre.querySelector("code");
      var body = text ? text.innerText : pre.innerText;
      if (navigator.clipboard) {
        navigator.clipboard.writeText(body).then(function () {
          btn.textContent = "copied";
          setTimeout(function () { btn.textContent = "copy"; }, 1400);
        });
      }
    });
    pre.appendChild(btn);
  });

  var box = document.getElementById("fn-search");
  if (box) {
    var entries = Array.prototype.slice.call(document.querySelectorAll("[data-fn]"));
    var groups = Array.prototype.slice.call(document.querySelectorAll("[data-group]"));
    var empty = document.getElementById("fn-empty");

    var filter = function () {
      var q = box.value.trim().toLowerCase();
      var shown = 0;
      entries.forEach(function (el) {
        var hay = el.getAttribute("data-fn") + " " + el.textContent.toLowerCase();
        var hit = !q || hay.indexOf(q) !== -1;
        el.style.display = hit ? "" : "none";
        if (hit) shown++;
      });
      groups.forEach(function (g) {
        var any = Array.prototype.some.call(g.querySelectorAll("[data-fn]"), function (el) {
          return el.style.display !== "none";
        });
        g.style.display = any ? "" : "none";
      });
      if (empty) empty.style.display = shown ? "none" : "";
      var hash = q ? "#q=" + encodeURIComponent(q) : "";
      if (history.replaceState) history.replaceState(null, "", location.pathname + hash);
    };

    box.addEventListener("input", filter);
    if (location.hash.indexOf("#q=") === 0) {
      box.value = decodeURIComponent(location.hash.slice(3));
      filter();
    }
    document.addEventListener("keydown", function (e) {
      if (e.key === "/" && document.activeElement !== box) {
        e.preventDefault();
        box.focus();
      }
    });
  }
})();
