/* Shared by TurboDMD Colour and TurboDMD: the same file, byte for byte, in both repositories.
   A tab or a row changes only the content between the logo and the tabs, so nothing else is
   loaded or drawn again. The new page starts loading when the finger touches the link.
   An ON/OFF button changes the moment it is touched, and the board is told behind the scenes when the
   finger lifts.
   Save (button.sv) is grey while the page says what the board has, and coloured as soon as anything differs.
   Save, Send and the other buttons dim when touched and stay dim until the board has answered; the page
   stays where it is meanwhile, and changes only to what the board says.
   Leaving a page whose changes are not saved asks first, and Save is answered with "Saved".
   Whenever anything is out of the ordinary, the link opens the usual way. */
(function () {
  if (!window.fetch || !window.DOMParser || !history.pushState) return;
  var LINKS = 'nav a,a.srow,a.back,a.slim,a.cogb,a.btn,.banner a', KEEP = 3000, WAIT = 6000;
  var timeout = window.setTimeout, timers = [], early = null, turn = 0;
  var asked = {}, sending = null, held = null, swap = null, lifted = 0, from = 0;
  var here = location.href, before = null, leaving = null, pressed = null;
  /* Forms that sign in or out, move the board to another network or start it again open their answer the usual way (so does a form with data-whole). */
  var WHOLE = /^\/(login|logout|setup|wifi|updates|revert|settings\/(password|panel))(\/|$)/, LONG = 20000;

  document.documentElement.classList.add('js');          /* only with this script is Save grey to begin with */

  /* What a page's own scripts start must stop when that page goes. */
  ['setInterval', 'setTimeout'].forEach(function (n) {
    var start = window[n];
    window[n] = function () { var id = start.apply(window, arguments); timers.push(id); return id; };
  });

  function link(e) {
    var a = e.target.closest && e.target.closest(LINKS);
    return a && a.origin === location.origin && !a.target && !a.hasAttribute('download') ? a : null;
  }
  function read(r) {
    if (!r.ok || !/text\/html/.test(r.headers.get('Content-Type') || '')) throw 0;
    return r.text().then(function (t) { return { url: r.url, doc: new DOMParser().parseFromString(t, 'text/html') }; });
  }
  function load(url) {
    /* a page is asked for only after the board knows about every button pressed before it */
    function get() { return fetch(url, { cache: 'no-store', credentials: 'same-origin' }).then(read); }
    var p = sending ? sending.then(get) : get();
    p.catch(function () {});
    return p;
  }
  function assets(d) {
    return [].map.call(d.querySelectorAll('head script[src],head link[rel=stylesheet]'), function (e) {
      return e.getAttribute('src') || e.getAttribute('href');
    }).join();
  }
  function show(got, push, stay) {
    var d = got.doc, main = d.querySelector('main'), nav = d.querySelector('nav');
    /* the sign-in page, a page that moves on by itself, or a board that has just been updated */
    if (!main || !nav || !document.querySelector('nav') || d.querySelector('meta[http-equiv]') || assets(d) !== assets(document)) throw 0;
    timers.forEach(function (id) { clearInterval(id); clearTimeout(id); });
    timers = [];
    held = swap = before = null;
    shut();
    if (push) history.pushState(null, '', got.url);
    here = location.href;
    document.title = d.title;
    document.body.className = d.body.className;
    var splash = document.getElementById('splash');
    if (splash) splash.parentNode.removeChild(splash);
    document.querySelector('nav').replaceWith(nav);
    document.querySelector('main').replaceWith(main);
    if (!stay) scrollTo(0, 0);
    [].forEach.call(main.querySelectorAll('script'), function (s) {      /* these don't run by themselves */
      var n = document.createElement('script');
      n.textContent = s.textContent;
      s.replaceWith(n);
    });
    note();
  }
  function go(url, push) {
    var mine = ++turn, over = false;
    function usual() { if (!over && mine === turn) { over = true; push ? location.assign(url) : location.reload(); } }
    var p = early && early.url === url && Date.now() - early.at < KEEP ? early.p : load(url);
    early = null;
    timeout(usual, WAIT);
    p.then(function (got) { if (!over && mine === turn) { show(got, push); over = true; } }).catch(usual);
  }

  /* ---- ON/OFF buttons ----
     The board is told which way the button now stands, not just "change", so quick presses can't end up
     the wrong way round. One message at a time; of several presses on one button only the last is sent.
     A button with type=button belongs to a form that is sent later (Display a message): it only sets the
     hidden field in front of it. */
  function button(e) {
    var b = e.target.closest && e.target.closest('button.oo');
    return b && !b.disabled && b.form ? b : null;
  }
  function flip(b) {
    var on = !b.classList.contains('on');
    b.classList.toggle('on', on);
    b.classList.toggle('off', !on);
    b.textContent = on ? 'ON' : 'OFF';
  }
  function post(m) {
    return fetch(m.url, { method: 'POST', body: m.body, cache: 'no-store', credentials: 'same-origin', keepalive: true,
      headers: { 'Content-Type': 'application/x-www-form-urlencoded' } });
  }
  function next() { for (var k in asked) { var m = asked[k]; delete asked[k]; return m; } }
  function tell(b) {
    var on = b.classList.contains('on') ? '1' : '0', q = new URLSearchParams();
    if (b.type === 'button') { b.previousElementSibling.value = on; return; }
    [].forEach.call(b.form.querySelectorAll('input[name]'), function (i) { q.append(i.name, i.value); });
    q.append('on', on);
    queue(b.form.getAttribute('action'), q.get('k'), q);
  }
  function queue(url, k, q) {
    var key = url + ' ' + k;
    delete asked[key];
    asked[key] = { url: url, body: q.toString() };
    swap = null;
    from = turn;
    if (!sending) send();
  }
  function send() {
    var late, own;
    function all(got) {
      var m = next();
      return m ? post(m).then(read).then(all) : got;
    }
    function done() { clearTimeout(late); if (sending === own) sending = null; }
    own = sending = new Promise(function (ok, no) {
      late = timeout(no, 2 * WAIT);      /* no answer at all */
      all().then(ok, no);
    }).then(function (got) {
      done();
      if (from === turn) { swap = got; settle(); }
    }, function () {                     /* the page as the board has it */
      done(); asked = {};
      if (from === turn) location.reload();
    });
  }
  /* The board's answer can change more than the button: other rows, the squares, a message. It is shown
     once nothing is being pressed, and not at all when the page already says the same or holds changes that
     are not saved yet. */
  function settle() {
    if (!swap || held) return;
    var got = swap, here = location.href, main = got.doc.querySelector('main');
    swap = null;
    if (changed()) return;
    if (main && got.url === here && main.innerHTML === document.querySelector('main').innerHTML) return;
    try {
      var same = got.url.split('?')[0] === here.split('?')[0];
      show(got, !same, same);
      if (same) { history.replaceState(null, '', got.url); here = location.href; }
    } catch (x) { location.reload(); }
  }
  function lift(e) {
    if (!held || !e.isPrimary) return;
    var b = held, r = b.getBoundingClientRect(), x = e.clientX, y = e.clientY, near = 24;
    held = null; lifted = Date.now();
    /* a scroll, or a finger that slid off the button, was not a press: nothing is sent */
    if (e.type === 'pointercancel' || x < r.left - near || x > r.right + near || y < r.top - near || y > r.bottom + near) flip(b);
    else tell(b);
    settle();
  }
  document.addEventListener('pointerup', lift);
  document.addEventListener('pointercancel', lift);
  document.addEventListener('submit', function (e) {
    var b = e.target.querySelector('button.oo');
    if (!b || b.type === 'button' || e.defaultPrevented) return;
    e.preventDefault();
    if (!held && Date.now() - lifted > 700) { flip(b); tell(b); }      /* the keyboard; a finger was dealt with when it touched */
  });

  /* ---- Save, Send and the other forms ----
     Sent behind the scenes, after any ON/OFF pressed before. Nothing on the page claims that it worked until
     the board has said so; without an answer everything stays as it was typed, to be tried again. */
  document.addEventListener('submit', function (e) {     /* a grey Save: there is nothing to save */
    var f = e.target, b = saver(f);
    if (!b || !b.classList.contains('sv') || (e.submitter && e.submitter !== b) || !before) return;
    paint();
    if (!b.classList.contains('chg')) e.preventDefault();
  });
  function rest(b) { if (b) b.classList.remove('prs'); }
  document.addEventListener('submit', function (e) {
    var f = e.target, main = document.querySelector('main'), url = f.getAttribute('action') || location.href;
    if (e.defaultPrevented || !('submitter' in e) || !window.URLSearchParams || f.getAttribute('method') !== 'post' ||
        f.enctype === 'multipart/form-data' || f.hasAttribute('data-whole') || !main || !main.contains(f) ||
        !document.querySelector('nav') || WHOLE.test(new URL(url, location.href).pathname)) return;
    e.preventDefault();
    if (f.dataset.busy) return;                          /* pressed twice */
    var b = e.submitter || pressed, q = new URLSearchParams(), mine = ++turn, was = before, own, late;
    var save = b && b === saver(f) && b.textContent === 'Save';
    new FormData(f).forEach(function (v, k) { q.append(k, String(v).replace(/\r?\n/g, '\r\n')); });
    if (e.submitter && e.submitter.name) q.append(e.submitter.name, e.submitter.value);
    f.dataset.busy = 1;
    if (b) b.classList.add('prs');
    before = swap = early = null;
    function waiting() { for (var k in asked) return true; }
    function free() {
      clearTimeout(late);
      delete f.dataset.busy;
      rest(b);
      if (sending !== own) return;
      sending = null;
      if (waiting()) { from = turn; send(); }            /* an ON/OFF pressed meanwhile: its answer is the newer page */
    }
    own = sending = Promise.resolve(sending).then(function () {
      return new Promise(function (ok, no) {
        late = timeout(no, LONG);
        post({ url: url, body: q.toString() }).then(function (r) {
          return r.text().then(function (t) { ok({ r: r, url: r.url, text: t, html: /text\/html/.test(r.headers.get('Content-Type') || '') }); });
        }).catch(no);
      });
    }).then(function (got) {
      var newer = waiting(), r = got.r;
      free();
      if (r.status === 401) { location.assign('/login'); return; }
      if (mine !== turn || newer) { if (save && r.redirected && r.ok) say('Saved'); return; }
      try {
        if (!r.ok || !got.html) throw 0;
        got.doc = new DOMParser().parseFromString(got.text, 'text/html');
        var same = got.url.split('?')[0] === location.href.split('?')[0];
        show(got, !same, same);
        if (same) { history.replaceState(null, '', got.url); here = location.href; }
        if (save && !r.redirected) { before.forEach(function (o) { o.was = null; }); paint(); }      /* the board refused it: still not saved */
        if (save && r.redirected && !document.querySelector('.undo:not(.saved)')) say('Saved');
      } catch (x) {                                      /* a page that stands by itself */
        if (r.ok && r.redirected) location.assign(got.url);
        else { document.open(); document.write(got.text); document.close(); }
      }
    }, function () {
      free();
      if (mine === turn) before = was;
      say('No answer from the board. Try again.', 5000);
    });
  });
  addEventListener('pagehide', function () { for (var m; (m = next());) post(m).catch(function () {}); });

  /* ---- changes that are not saved ----
     A form is compared with how it stood when the page appeared, after its own script has set it up.
     It is asked about only if its button says Save (or Change board password, or Link), or if it has data-ask: a
     message, which would be lost but must not be sent by leaving the page. */
  function forms() {
    return [].filter.call(document.querySelectorAll('main form'), function (f) { return f.dataset.ask || saver(f); });
  }
  function saver(f) {
    return [].filter.call(f.querySelectorAll('button.send,.savebar button'), function (b) {
      return b.type === 'submit' && b.form === f && /^(Save|Change board password|Link)$/.test(b.textContent);
    })[0];
  }
  function stands(f) { return new URLSearchParams(new FormData(f)).toString(); }
  function note() {
    if (!before) before = forms().map(function (f) { return { f: f, was: stands(f) }; });
    paint();
  }
  function differs(b) { return document.contains(b.f) && stands(b.f) !== b.was; }
  function paint() {
    (before || []).forEach(function (b) {
      var s = saver(b.f);
      if (s && s.classList.contains('sv')) s.classList.toggle('chg', differs(b));
    });
  }
  /* A page's own script may set a field without the browser saying so: every tap is looked at as well, once it has done its work. */
  ['input', 'change', 'click', 'keyup'].forEach(function (n) { document.addEventListener(n, function () { timeout(paint, 0); }); });
  document.addEventListener('DOMContentLoaded', note);
  function changed() {
    return (before || []).filter(function (b) {
      if (!differs(b)) return false;
      var t = b.f.dataset.ask && b.f.querySelector('textarea');
      return !t || t.value.trim() !== '';
    }).map(function (b) { return b.f; })[0];
  }
  function shut() {
    if (leaving) leaving.forEach(function (e) { e.remove(); });
    leaving = null;
  }
  function ask(f, leave) {
    function make(tag, cls, text, click) {
      var e = document.createElement(tag);
      e.className = cls; e.textContent = text;
      if (click) e.onclick = click;
      return e;
    }
    shut();
    var b = saver(f), sheet = make('div', 'sheet ask', '');
    sheet.append(make('div', 'title', f.dataset.ask || 'Save your changes?'),
      b ? make('button', 'send', b.textContent, function () { shut(); b.click(); }) : make('button', 'send', 'Stay on this page', shut),
      make('button', 'wide', b ? 'Leave without saving' : 'Leave', function () { shut(); before = []; leave(); }));
    leaving = [make('div', 'shade', '', shut), sheet];
    document.body.append(leaving[0], sheet);
  }
  /* ---- "Saved" ----
     The board answers Save by sending the browser on to another page; a page that says what was wrong
     comes back as it is. So only a page the browser was sent on to says "Saved", for two seconds. */
  document.addEventListener('submit', function (e) {
    var b = saver(e.target);
    if (e.defaultPrevented || !b || b.textContent !== 'Save' || (e.submitter && e.submitter !== b)) return;
    try { sessionStorage.setItem('saved', Date.now()); } catch (x) {}
  });
  document.addEventListener('DOMContentLoaded', function () {
    var at = 0, nav = performance.getEntriesByType && performance.getEntriesByType('navigation')[0];
    try { at = +sessionStorage.getItem('saved'); sessionStorage.removeItem('saved'); } catch (x) {}
    if (!at || Date.now() - at > 15000 || !nav || nav.type !== 'navigate' || !nav.redirectCount ||
        !document.querySelector('nav') || document.querySelector('meta[http-equiv],.undo')) return;
    say('Saved');
  });
  function say(what, ms) {
    var s = document.querySelector('.saved');
    if (s) s.remove();
    s = document.createElement('div');
    s.className = 'undo saved';
    s.setAttribute('role', 'status');
    s.appendChild(document.createElement('b')).textContent = what;
    document.body.append(s);
    timeout(function () { s.remove(); }, ms || 2000);
  }

  /* every other button dims while it is touched */
  function up() { if (pressed && !(pressed.form && pressed.form.dataset.busy)) rest(pressed); pressed = null; }
  document.addEventListener('pointerup', up);
  document.addEventListener('pointercancel', up);
  document.addEventListener('pointerdown', function (e) {
    var b = e.isPrimary && !e.button && button(e);
    if (b) { held = b; flip(b); return; }
    up();
    pressed = e.isPrimary && !e.button && e.target.closest && e.target.closest('button:not(.oo):not(:disabled),a.btn') || null;
    if (pressed) pressed.classList.add('prs');
    var a = e.isPrimary && !e.button && link(e);
    if (a) early = { url: a.href, at: Date.now(), p: load(a.href) };
  });
  document.addEventListener('click', function (e) {
    var o = button(e);      /* the keyboard on a button that doesn't send */
    if (o && o.type === 'button' && !held && Date.now() - lifted > 700) { flip(o); tell(o); }
    var any = e.target.closest && e.target.closest('a[href]'), a = link(e), f;
    if (!any || e.defaultPrevented || e.button || e.ctrlKey || e.metaKey || e.shiftKey || e.altKey) return;
    if (!any.target && !any.hasAttribute('download') && (f = changed())) {
      e.preventDefault();
      ask(f, function () { any.click(); });
      return;
    }
    if (!a) return;
    e.preventDefault();
    if (a.closest('nav')) {      /* the tab lights up at once */
      [].forEach.call(document.querySelectorAll('nav a'), function (t) { t.classList.toggle('on', t === a); });
    }
    go(a.href, true);
  });
  addEventListener('popstate', function () {
    var f = changed();
    if (!f) { go(location.href, false); return; }
    history.pushState(null, '', here);      /* the phone's own back: stay here until it is answered */
    ask(f, function () { history.back(); });
  });
})();
