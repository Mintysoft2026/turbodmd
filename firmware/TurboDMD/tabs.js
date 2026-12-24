/* Shared by TurboDMD Colour and TurboDMD: the same file, byte for byte, in both repositories.
   A tab or a row changes only the content between the logo and the tabs, so nothing else is
   loaded or drawn again. The new page starts loading when the finger touches the link.
   Whenever anything is out of the ordinary, the link opens the usual way. */
(function () {
  if (!window.fetch || !window.DOMParser || !history.pushState) return;
  var LINKS = 'nav a,a.srow,a.back,a.slim,a.cogb,a.btn,.banner a', KEEP = 3000, WAIT = 6000;
  var timeout = window.setTimeout, timers = [], early = null, turn = 0;

  /* What a page's own scripts start must stop when that page goes. */
  ['setInterval', 'setTimeout'].forEach(function (n) {
    var start = window[n];
    window[n] = function () { var id = start.apply(window, arguments); timers.push(id); return id; };
  });

  function link(e) {
    var a = e.target.closest && e.target.closest(LINKS);
    return a && a.origin === location.origin && !a.target && !a.hasAttribute('download') ? a : null;
  }
  function load(url) {
    var p = fetch(url, { cache: 'no-store', credentials: 'same-origin' }).then(function (r) {
      if (!r.ok || !/text\/html/.test(r.headers.get('Content-Type') || '')) throw 0;
      return r.text().then(function (t) { return { url: r.url, doc: new DOMParser().parseFromString(t, 'text/html') }; });
    });
    p.catch(function () {});
    return p;
  }
  function assets(d) {
    return [].map.call(d.querySelectorAll('head script[src],head link[rel=stylesheet]'), function (e) {
      return e.getAttribute('src') || e.getAttribute('href');
    }).join();
  }
  function show(got, push) {
    var d = got.doc, main = d.querySelector('main'), nav = d.querySelector('nav');
    /* the sign-in page, a page that moves on by itself, or a board that has just been updated */
    if (!main || !nav || !document.querySelector('nav') || d.querySelector('meta[http-equiv]') || assets(d) !== assets(document)) throw 0;
    timers.forEach(function (id) { clearInterval(id); clearTimeout(id); });
    timers = [];
    if (push) history.pushState(null, '', got.url);
    document.title = d.title;
    document.body.className = d.body.className;
    var splash = document.getElementById('splash');
    if (splash) splash.parentNode.removeChild(splash);
    document.querySelector('nav').replaceWith(nav);
    document.querySelector('main').replaceWith(main);
    scrollTo(0, 0);
    [].forEach.call(main.querySelectorAll('script'), function (s) {      /* these don't run by themselves */
      var n = document.createElement('script');
      n.textContent = s.textContent;
      s.replaceWith(n);
    });
  }
  function go(url, push) {
    var mine = ++turn, over = false;
    function usual() { if (!over && mine === turn) { over = true; push ? location.assign(url) : location.reload(); } }
    var p = early && early.url === url && Date.now() - early.at < KEEP ? early.p : load(url);
    early = null;
    timeout(usual, WAIT);
    p.then(function (got) { if (!over && mine === turn) { show(got, push); over = true; } }).catch(usual);
  }

  document.addEventListener('pointerdown', function (e) {
    var a = e.isPrimary && !e.button && link(e);
    if (a) early = { url: a.href, at: Date.now(), p: load(a.href) };
  });
  document.addEventListener('click', function (e) {
    var a = link(e);
    if (!a || e.defaultPrevented || e.button || e.ctrlKey || e.metaKey || e.shiftKey || e.altKey) return;
    e.preventDefault();
    if (a.closest('nav')) {      /* the tab lights up at once */
      [].forEach.call(document.querySelectorAll('nav a'), function (t) { t.classList.toggle('on', t === a); });
    }
    go(a.href, true);
  });
  addEventListener('popstate', function () { go(location.href, false); });
})();
