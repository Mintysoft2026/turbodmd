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
  var undo = null;                                       /* what puts a page back when the colour square closes */
  function shut() {
    var u = undo;
    undo = null;
    if (u) u();
    if (leaving) leaving.forEach(function (e) { e.remove(); });
    leaving = null;
  }
  function make(tag, cls, text, click) {
    var e = document.createElement(tag);
    e.className = cls; e.textContent = text;
    if (click) e.onclick = click;
    return e;
  }
  function ask(f, leave) {
    shut();
    var b = saver(f), sheet = make('div', 'sheet ask', '');
    sheet.append(make('div', 'title', f.dataset.ask || 'Save your changes?'),
      b ? make('button', 'send', b.textContent, function () { shut(); b.click(); }) : make('button', 'send', 'Stay on this page', shut),
      make('button', 'wide', b ? 'Leave without saving' : 'Leave', function () { shut(); before = []; leave(); }));
    leaving = [make('div', 'shade', '', shut), sheet];
    document.body.append(leaving[0], sheet);
  }
  /* ---- Custom… ----
     The last choice of a colour drop-down opens one square with every colour the panel can make: all hues across, from white
     to dark; or, on a panel with red and green lights only (data-rg), red to amber to green across, from bright to dim.
     The bottom is the darkest that can still be seen on the panel: the board keeps to the same limit (visible() and colSane()).
     The colour picked is put on that choice, which then does what any other choice does.
     Where the page has a picture of the panel, the picture moves into the sheet meanwhile and shows the colour each time the
     finger lifts. Closing without "Use this colour" puts the old colour back. */
  function square(o) {
    var two = o.hasAttribute('data-rg'), was = getComputedStyle(o.closest('.csel').querySelector('.cbtn i')), own = o.children[0];
    var rgb = /^rgb\((\d+), (\d+), (\d+)\)$/.exec(was.backgroundColor), c = rgb ? [+rgb[1], +rgb[2], +rgb[3]] : [255, two ? 102 : 128, 0], x, y;
    function lit(k) { return two ? [k[0], k[1] * 0.8, 0] : k; }      /* full green is drawn at 80%, as in the pictures of the panel */
    function hex(k) { return '#' + k.map(function (v) { return (256 + Math.round(v)).toString(16).slice(1); }).join(''); }
    function within(v) { return Math.max(0, Math.min(1, v)); }
    function pure(x) {                                               /* the full colour at x, 0 to 1 each */
      if (two) return [Math.min(1, 2 - 2 * x), Math.min(1, 2 * x), 0];
      return [0, 4, 2].map(function (n) { return within(Math.abs((x * 6 + n) % 6 - 3) - 1); });
    }
    function low(p) {                                                /* how dark that colour may be: blue the least, green the most */
      if (two) return 0.6;
      for (var m = 128, l = 0; m < 255 && l < 0.06; m++) {
        l = p.reduce(function (s, v, i) { return s + [0.2126, 0.7152, 0.0722][i] * Math.pow((v * m / 2.55 + 16) / 116, 3); }, 0);
      }
      return m / 255;
    }
    function at(x, y) {                                              /* the colour at x, y */
      var p = pure(x), f = 1 - low(p);
      return p.map(function (v) {
        if (two) return v * 255 * (1 - f * y);
        return 255 * (y < 0.5 ? v + (1 - v) * (1 - 2 * y) : v * (1 - f * (2 * y - 1)));
      });
    }
    function paper() {                                               /* the square itself */
      var e = document.createElement('canvas'), n = e.width = e.height = 97, g = e.getContext('2d'), d = g.createImageData(n, n), i, k;
      for (i = 0; i < n * n; i++) {
        k = lit(at(i % n / (n - 1), Math.floor(i / n) / (n - 1)));
        d.data.set([k[0], k[1], k[2], 255], i * 4);
      }
      g.putImageData(d, 0, 0);
      return 'url(' + e.toDataURL() + ') 0 0/100% 100%';
    }
    function find() {                                                /* the place of a colour: where the ring starts */
      var r = c[0], g = c[1], b = c[2], m = Math.max(r, g, b) || 1, n = Math.min(r, g, b), d = m - n;
      if (two) { x = r >= g ? g / m / 2 : 1 - r / m / 2; y = within((1 - m / 255) / 0.4); return; }
      x = !d ? 0 : ((m === r ? (g - b) / d + 6 : m === g ? (b - r) / d + 2 : (r - g) / d + 4) % 6) / 6;
      y = m < 255 ? 0.5 + within((1 - m / 255) / (1.0001 - low(pure(x)))) / 2 : (1 - n / 255) / 2;
    }
    if (two) c = [c[0], Math.min(255, c[1] / 0.8), 0];
    if (own.style.background && getComputedStyle(own).backgroundColor === was.backgroundColor) c = [1, 3, 5].map(function (n) { return parseInt(o.dataset.v.substr(n, 2), 16); });      /* exactly as it was picked */
    find();
    shut();
    var list = o.parentNode, field = o.closest('.csel').querySelector('input[type=hidden]'), old = field.value, kept = false;
    var first = { v: o.dataset.v, c: o.dataset.c, own: own.style.background }, led = document.querySelector('main .duo') || document.querySelector('main .mled'), gap;      /* .duo: two pictures that belong together */
    function choose(b) {                                             /* as if b had been tapped in the list */
      if (b.onclick) b.onclick();
      var i = led && led.querySelector('img');                       /* no message typed yet: a word to show the colour on */
      if (i && undo) i.src = i.src.replace(/([?&]t)=(?=&)/, '$1=HELLO');
    }
    function use() {
      o.dataset.v = hex(c);
      o.dataset.c = own.style.background = hex(lit(c));
      choose(o);
    }
    o.parentNode.hidden = true;
    var sq = make('div', two ? 'csq rg' : 'csq', ''), ring = make('b', '', ''), box = make('i', '', ''), row = make('div', 'crow', '');
    var sheet = make('div', 'sheet pick', '');
    function draw() {
      ring.style.left = x * 100 + '%'; ring.style.top = y * 100 + '%';
      ring.style.background = box.style.background = hex(lit(c));
    }
    function move(e) {
      var r = sq.getBoundingClientRect();
      x = within((e.clientX - r.left) / r.width); y = within((e.clientY - r.top) / r.height);
      c = at(x, y); draw();
    }
    /* a finger held still on the square must not select the words around it, which an iPhone marks with two blue dots */
    sq.addEventListener('touchstart', function (e) { e.preventDefault(); }, { passive: false });
    sq.onpointerup = sq.onpointercancel = use;
    sq.onpointerdown = function (e) { try { sq.setPointerCapture(e.pointerId); } catch (n) {} move(e); };
    sq.onpointermove = function (e) { if (e.buttons) move(e); };
    sq.style.background = paper();
    sq.append(ring);
    row.append(box, make('button', 'send', 'Use this colour', function () {
      kept = true;
      shut();
    }));
    sheet.append(make('div', 'title', 'Custom colour'), sq, row);
    if (led) {
      gap = led.cloneNode(); gap.id = ''; gap.style.height = led.offsetHeight + 'px';                                         /* keeps its place on the page */
      led.replaceWith(gap);
      sq.before(led);
    }
    undo = function () {
      if (led) gap.replaceWith(led);
      if (kept) { use(); return; }
      o.dataset.v = first.v; o.dataset.c = first.c; own.style.background = first.own;
      [].forEach.call(list.children, function (b) { if ((b.dataset.v || b.dataset.c) === old && (b !== o || first.own)) choose(b); });
    };
    draw();
    leaving = [make('div', 'shade pick', '', shut), sheet];
    document.body.append(leaving[0], sheet);
    getSelection().removeAllRanges();
  }
  document.addEventListener('click', function (e) {
    var o = e.target.closest && e.target.closest('.cust');
    if (!o) return;
    e.preventDefault(); e.stopPropagation();
    square(o);
  }, true);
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
    if (undo) { history.pushState(null, '', here); shut(); return; }      /* the phone's own back closes the colour square */
    var f = changed();
    if (!f) { go(location.href, false); return; }
    history.pushState(null, '', here);      /* the phone's own back: stay here until it is answered */
    ask(f, function () { history.back(); });
  });

  /* ---- the iPhone's Home Screen app, back from a link to another website ----
     The iPhone can leave the page with the shorter height it had between that website's own bars, until something
     scrolls: the tabs then stand well above the bottom of the screen. Whenever the page comes back shorter than it
     has been at this width, it is laid out afresh and scrolled one dot and back, all before anything is drawn. */
  if (navigator.standalone) (function () {
    var tries = 0, wait = 0;
    function short() {
      var k = 'tall' + innerWidth, t = 0;
      try { t = +sessionStorage.getItem(k); if (innerHeight > t) sessionStorage.setItem(k, innerHeight); } catch (x) {}
      return innerHeight < t - 4;
    }
    function typing() { return /^(INPUT|TEXTAREA|SELECT)$/.test((document.activeElement || {}).tagName); }
    function nudge() {
      var h = document.documentElement, y = scrollY;
      h.style.display = 'none';
      h.offsetHeight;
      h.style.display = '';
      h.style.minHeight = innerHeight + y + 2 + 'px';      /* a page that fits has nothing to scroll */
      scrollTo(0, y + 1);
      h.offsetHeight;
      scrollTo(0, y);
      h.style.minHeight = '';
    }
    function check() {
      wait = 0;
      if (!short() || document.hidden || tries > 6) return;
      if (!typing() && !held) nudge();
      wait = timeout(check, 150 * ++tries);              /* the website's bars may still be sliding away */
    }
    function back() { clearTimeout(wait); tries = 0; check(); }
    addEventListener('pageshow', back);
    addEventListener('focus', back);
    addEventListener('resize', function () { if (!wait) back(); });
    document.addEventListener('visibilitychange', back);
  })();
})();
