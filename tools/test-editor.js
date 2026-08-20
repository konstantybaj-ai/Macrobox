// Extract the editor's script and exercise the Python <-> blocks round trip.
const fs   = require('fs');
const path = require('path');

const file = process.argv[2];
const html = fs.readFileSync(file, 'utf8');
const m = html.match(/<script>([\s\S]*?)<\/script>/);
if (!m) { console.error('no <script> found'); process.exit(1); }

// Everything before the "Wire up" banner is pure definitions - no DOM touched
// at load time - so it can be evaluated straight into this scope.
let js = m[1].split('//  Wire up')[0];

// Minimal browser surface. Only what the script touches while it is being
// evaluated - the render/DOM functions are defined here but never called.
global.document    = { getElementById: () => null, querySelectorAll: () => [] };
global.performance = { now: () => 0 };
global.navigator   = {};
global.localStorage = { getItem: () => null, setItem: () => {} };
global.window      = { isSecureContext: false, addEventListener: () => {} };
global.location    = { search: '', hostname: '192.168.4.1' };

const ctx = {};
const fn = new Function('global', js + `
  return { tracksToPy, pyToTracks, DIRS, BUTTONS, timelineToBlocks };
`);
let api;
try { api = fn(global); }
catch (e) { console.error('SCRIPT FAILED TO PARSE:\n' + e.stack); process.exit(1); }

const { tracksToPy, pyToTracks } = api;

let pass = 0, fail = 0;
function check(name, cond, extra){
  if (cond) { pass++; console.log('  ok   ' + name); }
  else { fail++; console.log('  FAIL ' + name + (extra ? '\n       ' + extra : '')); }
}

// ---------------------------------------------------------------- round trip
const original = [
  [
    {t:'press', b:'A', hold:80, gap:40},
    {t:'press', b:'B', hold:250, gap:40},
    {t:'wait', ms:500},
    {t:'hold', b:'ZL'},
    {t:'release', b:'ZL'},
    {t:'release', b:''},
    {t:'stick', s:'L', dir:'up-right', x:71, y:71, ms:1000},
    {t:'stick', s:'R', x:-100, y:50, ms:800},
    {t:'repeat', n:5, c:[
      {t:'press', b:'X', hold:80, gap:40},
      {t:'loop', c:[
        {t:'press', b:'Y', hold:80, gap:40},
        {t:'wait', ms:100},
      ]},
      {t:'wait', ms:250},
    ]},
    {t:'press', b:'HOME', hold:80, gap:40},
    {t:'key', k:'a', hold:40, gap:40},
    {t:'key', k:'ctrl+shift+s', hold:60, gap:40},
    {t:'key_down', k:'shift'},
    {t:'key_up', k:'shift'},
    {t:'key_up', k:''},
    {t:'type', t2:'hello world', hold:25, gap:25},
    {t:'mouse_move', x:250, y:-40, ms:400},
    {t:'mouse_click', b:'right', hold:40, gap:40},
    {t:'mouse_scroll', n:-3, steps:5},
  ],
  [
    {t:'loop', c:[
      {t:'stick', s:'L', dir:'left', x:-100, y:0, ms:1000},
    ]},
  ],
];

console.log('\n== round trip: blocks -> python -> blocks ==');
const py = tracksToPy(original);
const back = pyToTracks(py);
if (back.error) {
  fail++;
  console.log('  FAIL parse error: ' + back.error);
  console.log('--- generated python ---\n' + py);
} else {
  const a = JSON.stringify(original), b = JSON.stringify(back.tracks);
  check('identical after round trip', a === b);
  if (a !== b) {
    console.log('--- python ---\n' + py);
    console.log('--- expected ---\n' + a);
    console.log('--- got ---\n' + b);
  }
}

// ---------------------------------------------------------- hand written code
console.log('\n== hand written python ==');
const hand = `
# a pokemon grind
while True:
    press("A", hold=100)
    wait(500)
    for _ in range(3):
        press("B")

# ===== Track 2 =====
while True:
    stick("L", "down", ms=2000)
`;
const h = pyToTracks(hand);
check('parses without error', !h.error, h.error);
if (!h.error){
  check('two tracks', h.tracks.length === 2, 'got ' + h.tracks.length);
  check('track 1 is one loop', h.tracks[0].length === 1 && h.tracks[0][0].t === 'loop');
  const body = h.tracks[0][0].c || [];
  check('loop has 3 children', body.length === 3, 'got ' + body.length);
  check('nested repeat present', body[2] && body[2].t === 'repeat' && body[2].n === 3);
  check('nested repeat child', body[2] && body[2].c.length === 1 && body[2].c[0].b === 'B');
  check('track 2 stick dir', h.tracks[1][0].c[0].dir === 'down');
}

// ------------------------------------------------------------ trailing comment
console.log('\n== comments ==');
const c1 = pyToTracks('press("A")  # tap it\nwait(10)#no space\n');
check('trailing comment with space', !c1.error, c1.error);
check('trailing comment without space', !c1.error && c1.tracks[0].length === 2,
      c1.error || ('blocks: ' + JSON.stringify(c1.tracks[0])));

// ----------------------------------------------------------------- bad input
console.log('\n== keyboard and mouse from hand written python ==');
const km = pyToTracks([
  'key("ctrl+c")',
  'type("git status")',
  'key("enter")',
  'mouse_move(x=-120, y=60, ms=250)',
  'mouse_click("left")',
  'mouse_scroll(-2, steps=4)',
].join('\n'));
check('parses', !km.error, km.error);
if (!km.error){
  const b = km.tracks[0];
  check('six blocks', b.length === 6, 'got ' + b.length);
  check('key with modifier', b[0].t === 'key' && b[0].k === 'ctrl+c');
  check('type text kept', b[1].t === 'type' && b[1].t2 === 'git status');
  check('mouse move kwargs', b[3].t === 'mouse_move' && b[3].x === -120 && b[3].y === 60);
  check('mouse click button', b[4].t === 'mouse_click' && b[4].b === 'left');
  check('scroll positional + steps',
        b[5].t === 'mouse_scroll' && b[5].n === -2 && b[5].steps === 4,
        JSON.stringify(b[5]));
}

console.log('\n== errors are reported ==');
check('unknown command', !!pyToTracks('jump("A")').error);
check('bad mouse button', !!pyToTracks('mouse_click("sideways")').error);
check('type without quotes', !!pyToTracks('type(hello)').error);
check('unknown button',  !!pyToTracks('press("Q")').error);
check('unknown direction', !!pyToTracks('stick("L", "sideways")').error);
check('garbage line',    !!pyToTracks('this is not python').error);

// ------------------------------------------------------------------ recorder
console.log('\n== recorder timeline -> blocks ==');
const { timelineToBlocks } = api;
const evs = [
  {t:1000, kind:'down', b:'A'},
  {t:1100, kind:'up',   b:'A'},
  {t:1600, kind:'down', b:'B'},
  {t:1650, kind:'down', b:'X'},   // chord: overlapping presses
  {t:1700, kind:'up',   b:'B'},
  {t:1800, kind:'up',   b:'X'},
];
const rec = timelineToBlocks(evs, ['down','up']);
check('first tap collapses to press', rec[0] && rec[0].t === 'press' &&
      rec[0].b === 'A' && rec[0].hold === 100,
      JSON.stringify(rec[0]));
check('gap becomes wait', rec[1] && rec[1].t === 'wait' && rec[1].ms === 500,
      JSON.stringify(rec[1]));
check('chord kept as hold/release', rec.some(b => b.t === 'hold' && b.b === 'B'),
      JSON.stringify(rec));

// A recording must never end with a button still held - that would jam it down
// on the console forever.
function noneStuck(blocks){
  const held = [];
  for (const b of blocks){
    if (b.t === 'hold') held.push(b.b);
    else if (b.t === 'release'){
      if (!b.b) held.length = 0;
      else { const i = held.lastIndexOf(b.b); if (i >= 0) held.splice(i, 1); }
    }
  }
  return held.length === 0;
}
check('no stuck buttons in normal recording', noneStuck(rec), JSON.stringify(rec));

const dangling = timelineToBlocks([
  {t:0,   kind:'down', b:'ZL'},
  {t:200, kind:'down', b:'A'},
  {t:300, kind:'up',   b:'A'},
  // ZL is never released - recording stopped while it was held
], ['down','up']);
check('dangling hold gets a release', noneStuck(dangling), JSON.stringify(dangling));

// ---------------------------------------------- button names match firmware
// The editor offers a list of button names; the firmware parses them. A name
// in one and not the other is a program that silently fails to compile.
console.log('\n== button names match controller.h ==');
const hdr = path.join(path.dirname(file), '..', 'src', 'controller.h');
if (!fs.existsSync(hdr)) {
  check('controller.h found', false, hdr);
} else {
  const c  = fs.readFileSync(hdr, 'utf8');
  const fw = [];
  const re = /PAD_(\w+)\s*=\s*1UL\s*<<\s*\d+/g;
  let m;
  while ((m = re.exec(c)) !== null) fw.push(m[1]);

  check('firmware defines buttons', fw.length > 10, 'found ' + fw.length);
  const missing = fw.filter(n => !api.BUTTONS.includes(n));
  check('editor offers every firmware button', missing.length === 0,
        'missing: ' + missing.join(', '));
}

console.log('\n' + pass + ' passed, ' + fail + ' failed\n');
process.exit(fail ? 1 : 0);
