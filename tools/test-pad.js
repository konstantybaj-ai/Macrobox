// Load the real editor in a DOM and press the on-screen pad for real.
//
//   npm install jsdom
//   node tools/test-pad.js firmware/data/index.html
//
// The logic-only suite (tools/test-editor.js) needs no dependencies; this one
// drives the actual page, which is how the "pad records nothing until you tap
// Record" bug was found.
const fs = require('fs');
const path = require('path');

let JSDOM;
try {
  ({ JSDOM } = require('jsdom'));
} catch (e) {
  console.error('\n  jsdom is not installed. Run:\n\n    npm install jsdom\n');
  process.exit(2);
}

const file = process.argv[2];
const html = fs.readFileSync(file, 'utf8');

const dom = new JSDOM(html, {
  runScripts: 'dangerously',
  pretendToBeVisual: true,
  url: 'http://192.168.4.1/',
  beforeParse(w) {
    w.fetch = () => Promise.reject(new Error('offline in test'));
    w.WebSocket = function(){ this.close = () => {}; };
    w.performance = w.performance || { now: () => Date.now() };
    // jsdom has no PointerEvent and no pointer capture
    if (!w.PointerEvent) w.PointerEvent = w.MouseEvent;
    w.Element.prototype.setPointerCapture = w.Element.prototype.setPointerCapture
      || function(){};
    w.Element.prototype.releasePointerCapture =
      w.Element.prototype.releasePointerCapture || function(){};
  },
});

const w = dom.window;
const d = w.document;

let pass = 0, fail = 0;
const check = (name, cond, extra) => {
  if (cond) { pass++; console.log('  ok   ' + name); }
  else { fail++; console.log('  FAIL ' + name + (extra ? '\n       ' + extra : '')); }
};

function fire(el, type, extra = {}) {
  // clientX/clientY are read-only accessors, so they must go through the
  // constructor; pointerId is not part of MouseEvent at all.
  const ev = new w.MouseEvent(type, {
    bubbles: true, cancelable: true,
    clientX: extra.clientX || 0,
    clientY: extra.clientY || 0,
  });
  Object.defineProperty(ev, 'pointerId', { value: 1 });
  el.dispatchEvent(ev);
}

setTimeout(() => {
  console.log('\n== page loaded ==');

  const pads = d.querySelectorAll('.pb[data-b]');
  check('pad buttons exist', pads.length > 0, 'found ' + pads.length);

  const recbtn = d.getElementById('recbtn');
  check('record button exists', !!recbtn);

  const A = d.querySelector('.pb[data-b="A"]');
  check('A button exists', !!A);
  if (!A) { done(); return; }

  // ---- the real user flow: switch to Record tab, press the pad, that's it --
  console.log('\n== press pad WITHOUT tapping Record first ==');
  w.eval('setView("rec")');

  fire(A, 'pointerdown');
  fire(A, 'pointerup');

  const auto = w.eval('R.on');
  check('recording armed itself on first press', auto === true,
        'R.on = ' + auto);
  check('that press was captured',
        w.eval('R.events.filter(e => e.b === "A").length') >= 2,
        w.eval('JSON.stringify(R.events)'));

  console.log('\n== continue recording ==');
  fire(A, 'pointerdown');
  fire(A, 'pointerup');

  const stick = d.querySelector('.jsbase[data-s="L"]');
  check('left stick base exists', !!stick);
  if (stick) {
    stick.getBoundingClientRect = () => ({left:0, top:0, width:132, height:132});
    fire(stick, 'pointerdown', {clientX:132, clientY:66});   // hard right
    fire(stick, 'pointerup',   {clientX:132, clientY:66});
  }

  // Reach into the page's own state
  const R = w.eval('typeof R !== "undefined" ? R : null');
  check('recorder state reachable', !!R);
  if (R) {
    console.log('       events captured: ' + R.events.length);
    console.log('       ' + JSON.stringify(R.events));
    check('button press was captured',
          R.events.some(e => e.kind === 'down' && e.b === 'A'),
          JSON.stringify(R.events));
    check('stick move was captured',
          R.events.some(e => e.kind === 'stick' && e.x > 0),
          JSON.stringify(R.events));
  }

  // ---- stop and build ------------------------------------------------------
  recbtn.onclick ? recbtn.onclick() : recbtn.click();
  const res = w.eval('typeof R !== "undefined" && R.result ? JSON.stringify(R.result) : "null"');
  console.log('\n== after stop ==\n       ' + res);
  check('blocks produced', res !== 'null' && res !== '{"buttons":[],"sticks":[]}', res);

  done();
}, 300);

function done(){
  console.log('\n' + pass + ' passed, ' + fail + ' failed\n');
  process.exit(fail ? 1 : 0);
}
