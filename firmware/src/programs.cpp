#include "programs.h"
#include <SPIFFS.h>
#include <ArduinoJson.h>

Instr     gInstr[MAX_INSTR];
ProgramVM gVM;

// =============================================================================
//  button name <-> bit
// =============================================================================
struct NameBit { const char* n; uint32_t b; };
static const NameBit kNames[] = {
    { "A", PAD_A },   { "B", PAD_B },   { "X", PAD_X },   { "Y", PAD_Y },
    { "L", PAD_L },   { "R", PAD_R },   { "ZL", PAD_ZL }, { "ZR", PAD_ZR },
    { "PLUS", PAD_PLUS },     { "+", PAD_PLUS },
    { "MINUS", PAD_MINUS },   { "-", PAD_MINUS },
    { "HOME", PAD_HOME },     { "CAPTURE", PAD_CAPTURE },
    { "LSTICK", PAD_LSTICK }, { "RSTICK", PAD_RSTICK },
    { "UP", PAD_UP },   { "DOWN", PAD_DOWN },
    { "LEFT", PAD_LEFT }, { "RIGHT", PAD_RIGHT },
};

uint32_t padBitFromName(const char* name)
{
    if (!name || !*name) return 0;
    for (const auto& e : kNames) {
        if (strcasecmp(name, e.n) == 0) return e.b;
    }
    return 0;
}

const char* padNameFromBit(uint32_t bit)
{
    for (const auto& e : kNames) if (e.b == bit) return e.n;
    return "?";
}

// A block may name several buttons at once ("A+B", "ZL+X") - handy for combos.
static uint32_t parseMask(const char* spec)
{
    if (!spec) return 0;
    uint32_t mask = 0;
    char buf[48];
    strncpy(buf, spec, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = 0;

    char* save = nullptr;
    for (char* tok = strtok_r(buf, "+, ", &save); tok; tok = strtok_r(nullptr, "+, ", &save)) {
        // "+"/"-" collide with the separator, so handle the bare cases first
        if (!*tok) continue;
        mask |= padBitFromName(tok);
    }
    // "+" and "-" as literal button names survive only if they were the whole
    // string, because strtok would have eaten them as separators.
    if (mask == 0) mask = padBitFromName(spec);
    return mask;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }


// =============================================================================
//  Keyboard: names and characters -> HID usage codes
// =============================================================================
//  These are USB HID Keyboard/Keypad page (0x07) usage IDs. They are positions
//  on the keyboard, not characters: 0x04 is "the key where A sits on a US
//  layout". If the PC is set to a different layout, that key produces whatever
//  that layout says - a Polish or German keyboard will differ for some symbols.
// -----------------------------------------------------------------------------
struct KeyName { const char* n; uint8_t usage; };
static const KeyName kKeys[] = {
    { "enter", 0x28 }, { "return", 0x28 }, { "esc", 0x29 }, { "escape", 0x29 },
    { "backspace", 0x2A }, { "tab", 0x2B }, { "space", 0x2C },
    { "minus", 0x2D }, { "equal", 0x2E }, { "capslock", 0x39 },
    { "f1", 0x3A }, { "f2", 0x3B }, { "f3", 0x3C }, { "f4", 0x3D },
    { "f5", 0x3E }, { "f6", 0x3F }, { "f7", 0x40 }, { "f8", 0x41 },
    { "f9", 0x42 }, { "f10", 0x43 }, { "f11", 0x44 }, { "f12", 0x45 },
    { "printscreen", 0x46 }, { "insert", 0x49 }, { "home", 0x4A },
    { "pageup", 0x4B }, { "delete", 0x4C }, { "end", 0x4D }, { "pagedown", 0x4E },
    { "right", 0x4F }, { "left", 0x50 }, { "down", 0x51 }, { "up", 0x52 },
};

uint8_t keyUsageFromName(const char* name)
{
    if (!name || !*name) return 0;

    // Single printable character: let the character table decide.
    if (name[1] == '\0') {
        bool shift;
        return keyUsageFromChar(name[0], shift);
    }
    for (const auto& k : kKeys) if (!strcasecmp(name, k.n)) return k.usage;
    return 0;
}

uint8_t keyModFromName(const char* name)
{
    if (!name) return 0;
    if (!strcasecmp(name, "ctrl")  || !strcasecmp(name, "control")) return KMOD_CTRL;
    if (!strcasecmp(name, "shift"))                                 return KMOD_SHIFT;
    if (!strcasecmp(name, "alt"))                                   return KMOD_ALT;
    if (!strcasecmp(name, "gui")   || !strcasecmp(name, "win")
     || !strcasecmp(name, "cmd")   || !strcasecmp(name, "meta"))    return KMOD_GUI;
    return 0;
}

uint8_t keyUsageFromChar(char c, bool& needShift)
{
    needShift = false;
    if (c >= 'a' && c <= 'z') return (uint8_t)(0x04 + (c - 'a'));
    if (c >= 'A' && c <= 'Z') { needShift = true; return (uint8_t)(0x04 + (c - 'A')); }
    if (c >= '1' && c <= '9') return (uint8_t)(0x1E + (c - '1'));
    if (c == '0') return 0x27;

    switch (c) {
        case ' ':  return 0x2C;
        case '\n': return 0x28;
        case '\t': return 0x2B;
        case '-':  return 0x2D;
        case '=':  return 0x2E;
        case '[':  return 0x2F;
        case ']':  return 0x30;
        case '\\': return 0x31;
        case ';':  return 0x33;
        case '\'': return 0x34;
        case '`':  return 0x35;
        case ',':  return 0x36;
        case '.':  return 0x37;
        case '/':  return 0x38;
        // shifted pairs
        case '!':  needShift = true; return 0x1E;
        case '@':  needShift = true; return 0x1F;
        case '#':  needShift = true; return 0x20;
        case '$':  needShift = true; return 0x21;
        case '%':  needShift = true; return 0x22;
        case '^':  needShift = true; return 0x23;
        case '&':  needShift = true; return 0x24;
        case '*':  needShift = true; return 0x25;
        case '(':  needShift = true; return 0x26;
        case ')':  needShift = true; return 0x27;
        case '_':  needShift = true; return 0x2D;
        case '+':  needShift = true; return 0x2E;
        case '{':  needShift = true; return 0x2F;
        case '}':  needShift = true; return 0x30;
        case '|':  needShift = true; return 0x31;
        case ':':  needShift = true; return 0x33;
        case '"':  needShift = true; return 0x34;
        case '~':  needShift = true; return 0x35;
        case '<':  needShift = true; return 0x36;
        case '>':  needShift = true; return 0x37;
        case '?':  needShift = true; return 0x38;
    }
    return 0;
}

// "ctrl+shift+a" -> mods and one usage code.
static bool parseKeySpec(const char* spec, uint8_t& mods, uint8_t& usage)
{
    mods = 0; usage = 0;
    if (!spec || !*spec) return false;

    char buf[64];
    strncpy(buf, spec, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = 0;

    char* save = nullptr;
    for (char* tok = strtok_r(buf, "+ ", &save); tok; tok = strtok_r(nullptr, "+ ", &save)) {
        if (!*tok) continue;
        uint8_t m = keyModFromName(tok);
        if (m) { mods |= m; continue; }
        uint8_t u = keyUsageFromName(tok);
        if (u) usage = u;
        else return false;
    }
    // "ctrl" alone is a valid thing to hold
    return usage != 0 || mods != 0;
}


// =============================================================================
//  Storage
// =============================================================================
namespace Programs {

static ProgramMeta gMeta[MAX_SLOTS];

static String slotPath(int slot) { return String("/p/") + slot + ".json"; }

static void refreshMeta(int slot)
{
    gMeta[slot] = ProgramMeta{};
    File f = SPIFFS.open(slotPath(slot), "r");
    if (!f) return;

    // Only pull out the name here; the block list can be large and we do not
    // want ten programs resident in RAM just to draw a menu.
    JsonDocument doc;
    JsonDocument filter;
    filter["name"] = true;
    DeserializationError err =
        deserializeJson(doc, f, DeserializationOption::Filter(filter));
    f.close();
    if (err) return;

    const char* n = doc["name"] | "";
    strncpy(gMeta[slot].name, (*n ? n : "unnamed"), sizeof(gMeta[slot].name) - 1);
    gMeta[slot].used = true;
}

bool begin()
{
    // SPIFFS rather than LittleFS, and not by preference: LittleFS is not
    // available when Arduino is built as an ESP-IDF component, which is what
    // the tbeam-bt environment has to do to get the Bluetooth HID device role.
    // Using SPIFFS in both environments keeps one code path and one filesystem
    // image, so the two builds stay interchangeable on the same board.
    //
    // SPIFFS has no real directories - "/p/3.json" is just a flat filename that
    // happens to contain slashes. That is fine here, and it is why there is no
    // mkdir call.
    if (!SPIFFS.begin(true)) {           // true = format on first boot
        Serial.println("[fs] SPIFFS mount FAILED");
        return false;
    }

    int used = 0;
    for (int i = 0; i < MAX_SLOTS; i++) {
        refreshMeta(i);
        if (gMeta[i].used) used++;
    }
    Serial.printf("[fs] mounted, %d/%d slots used, %u KB free\n",
                  used, MAX_SLOTS,
                  (unsigned)((SPIFFS.totalBytes() - SPIFFS.usedBytes()) / 1024));
    return true;
}

const ProgramMeta& meta(int slot)
{
    static ProgramMeta empty;
    if (slot < 0 || slot >= MAX_SLOTS) return empty;
    return gMeta[slot];
}

int slotCount()
{
    int n = 0;
    for (int i = 0; i < MAX_SLOTS; i++) if (gMeta[i].used) n++;
    return n;
}

int nextUsedSlot(int from, int dir)
{
    for (int step = 1; step <= MAX_SLOTS; step++) {
        int s = (from + dir * step) % MAX_SLOTS;
        if (s < 0) s += MAX_SLOTS;
        if (gMeta[s].used) return s;
    }
    return from;
}

bool save(int slot, const String& json, String& errOut)
{
    if (slot < 0 || slot >= MAX_SLOTS) { errOut = "bad slot"; return false; }

    // Validate before we overwrite anything - a half-written slot that fails to
    // parse later is much more annoying than a rejected upload now.
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, json);
    if (err) { errOut = String("json: ") + err.c_str(); return false; }
    if (!doc["blocks"].is<JsonArray>() && !doc["tracks"].is<JsonArray>()) {
        errOut = "missing blocks[] or tracks[]";
        return false;
    }

    File f = SPIFFS.open(slotPath(slot), "w");
    if (!f) { errOut = "cannot open slot for write"; return false; }
    size_t written = f.print(json);
    f.close();

    if (written != json.length()) {
        SPIFFS.remove(slotPath(slot));
        errOut = "filesystem full";
        return false;
    }
    refreshMeta(slot);
    return true;
}

String load(int slot)
{
    if (slot < 0 || slot >= MAX_SLOTS) return String();
    File f = SPIFFS.open(slotPath(slot), "r");
    if (!f) return String();
    String s = f.readString();
    f.close();
    return s;
}

bool erase(int slot)
{
    if (slot < 0 || slot >= MAX_SLOTS) return false;
    SPIFFS.remove(slotPath(slot));
    gMeta[slot] = ProgramMeta{};
    return true;
}

// -----------------------------------------------------------------------------
//  Flatten nested blocks -> linear instructions
// -----------------------------------------------------------------------------
//  The flattener writes through gEmitDst rather than straight into gInstr, so
//  that validating an upload can use a scratch buffer. Without that, saving a
//  program from the phone while another one is running would rewrite the
//  instruction array underneath the VM mid-execution.
// -----------------------------------------------------------------------------
static Instr* gEmitDst = gInstr;

static bool emit(int& n, const Instr& in, String& err)
{
    if (n >= MAX_INSTR) { err = "program too long"; return false; }
    gEmitDst[n++] = in;
    return true;
}

static bool flatten(JsonArrayConst blocks, int& n, int depth, String& err)
{
    if (depth > MAX_LOOP_DEPTH) { err = "loops nested too deep"; return false; }

    for (JsonObjectConst b : blocks) {
        const char* t = b["t"] | "";

        if (!strcmp(t, "press") || !strcmp(t, "button")) {
            Instr in; in.op = OP_PRESS;
            in.mask = parseMask(b["b"] | "");
            in.a    = clampi(b["hold"] | DEFAULT_PRESS_MS, 10, 30000);
            in.b    = clampi(b["gap"]  | DEFAULT_GAP_MS,    0, 30000);
            if (!in.mask) { err = String("unknown button: ") + (b["b"] | "?"); return false; }
            if (!emit(n, in, err)) return false;

        } else if (!strcmp(t, "down") || !strcmp(t, "hold")) {
            Instr in; in.op = OP_DOWN;
            in.mask = parseMask(b["b"] | "");
            if (!in.mask) { err = "hold: unknown button"; return false; }
            if (!emit(n, in, err)) return false;

        } else if (!strcmp(t, "up") || !strcmp(t, "release")) {
            Instr in; in.op = OP_UP;
            in.mask = parseMask(b["b"] | "");    // empty mask = release all
            if (!emit(n, in, err)) return false;

        } else if (!strcmp(t, "wait") || !strcmp(t, "delay")) {
            Instr in; in.op = OP_WAIT;
            in.a = clampi(b["ms"] | (b["delay"] | 500), 0, 30000);
            if (!emit(n, in, err)) return false;

        } else if (!strcmp(t, "stick")) {
            Instr in;
            const char* s = b["s"] | "L";
            in.arg = (s[0] == 'R' || s[0] == 'r') ? 1 : 0;
            in.a   = clampi(b["x"] | 0, -100, 100);
            in.b   = clampi(b["y"] | 0, -100, 100);
            in.c   = clampi(b["ms"] | 0, 0, 30000);
            in.op  = in.c > 0 ? OP_STICK : OP_STICK_SET;
            if (!emit(n, in, err)) return false;

        // ---- keyboard --------------------------------------------------------
        } else if (!strcmp(t, "key")) {
            Instr in; in.op = OP_KEY;
            uint8_t mods, usage;
            if (!parseKeySpec(b["k"] | "", mods, usage)) {
                err = String("unknown key: ") + (b["k"] | "?"); return false;
            }
            in.arg  = usage;
            in.mask = mods;
            in.a    = clampi(b["hold"] | 40, 5, 30000);
            in.b    = clampi(b["gap"]  | 40, 0, 30000);
            if (!emit(n, in, err)) return false;

        } else if (!strcmp(t, "key_down")) {
            Instr in; in.op = OP_KEY_DOWN;
            uint8_t mods, usage;
            if (!parseKeySpec(b["k"] | "", mods, usage)) {
                err = "key_down: unknown key"; return false;
            }
            in.arg = usage; in.mask = mods;
            if (!emit(n, in, err)) return false;

        } else if (!strcmp(t, "key_up")) {
            Instr in; in.op = OP_KEY_UP;
            uint8_t mods = 0, usage = 0;
            const char* spec = b["k"] | "";
            if (*spec && !parseKeySpec(spec, mods, usage)) {
                err = "key_up: unknown key"; return false;
            }
            in.arg = usage; in.mask = mods;     // both zero = release everything
            if (!emit(n, in, err)) return false;

        } else if (!strcmp(t, "type")) {
            // Expanded here rather than stored as a string: the VM has no
            // string storage, and this way typing costs nothing at run time.
            const char* txt = b["t2"] | (b["text"] | "");
            int hold = clampi(b["hold"] | 25, 5, 1000);
            int gap  = clampi(b["gap"]  | 25, 0, 1000);
            for (const char* p = txt; *p; ++p) {
                bool shift = false;
                uint8_t usage = keyUsageFromChar(*p, shift);
                if (!usage) continue;               // skip anything unmappable
                Instr in; in.op = OP_KEY;
                in.arg  = usage;
                in.mask = shift ? KMOD_SHIFT : 0;
                in.a = (int16_t)hold; in.b = (int16_t)gap;
                if (!emit(n, in, err)) return false;
            }

        // ---- mouse -----------------------------------------------------------
        } else if (!strcmp(t, "mouse_move")) {
            Instr in; in.op = OP_MOUSE_MOVE;
            in.a = clampi(b["x"] | 0, -20000, 20000);
            in.b = clampi(b["y"] | 0, -20000, 20000);
            in.c = clampi(b["ms"] | 200, 0, 30000);
            if (!emit(n, in, err)) return false;

        } else if (!strcmp(t, "mouse_click") || !strcmp(t, "mouse_down")
                                             || !strcmp(t, "mouse_up")) {
            const char* which = b["b"] | "left";
            uint8_t m = 0;
            if      (!strcasecmp(which, "left"))   m = MBTN_LEFT;
            else if (!strcasecmp(which, "right"))  m = MBTN_RIGHT;
            else if (!strcasecmp(which, "middle")) m = MBTN_MIDDLE;
            else if (!strcasecmp(which, "all"))    m = 0;
            else { err = String("unknown mouse button: ") + which; return false; }

            Instr in;
            in.arg = m;
            if (!strcmp(t, "mouse_click")) {
                in.op = OP_MOUSE_CLICK;
                in.a  = clampi(b["hold"] | 40, 5, 30000);
                in.b  = clampi(b["gap"]  | 40, 0, 30000);
                if (!m) in.arg = MBTN_LEFT;
            } else if (!strcmp(t, "mouse_down")) {
                in.op = OP_MOUSE_DOWN;
                if (!m) in.arg = MBTN_LEFT;
            } else {
                in.op = OP_MOUSE_UP;
            }
            if (!emit(n, in, err)) return false;

        } else if (!strcmp(t, "mouse_scroll")) {
            Instr in; in.op = OP_MOUSE_SCROLL;
            in.a = clampi(b["n"] | 1, -127, 127);
            in.b = clampi(b["steps"] | 1, 1, 500);
            if (!emit(n, in, err)) return false;

        } else if (!strcmp(t, "repeat") || !strcmp(t, "loop")) {
            bool forever = !strcmp(t, "loop") || (b["n"] | 0) <= 0;
            int  count   = forever ? 0 : clampi(b["n"] | 2, 1, 10000);

            int head = n;
            Instr rep; rep.op = OP_REPEAT; rep.a = (int16_t)count;
            if (!emit(n, rep, err)) return false;

            // Shorthand: {"t":"repeat","n":5,"b":"A"} with no children means
            // "press A five times" - the phone editor emits this a lot.
            if (b["c"].is<JsonArrayConst>()) {
                if (!flatten(b["c"].as<JsonArrayConst>(), n, depth + 1, err)) return false;
            } else if (b["b"].is<const char*>()) {
                Instr p; p.op = OP_PRESS;
                p.mask = parseMask(b["b"]);
                p.a = DEFAULT_PRESS_MS; p.b = DEFAULT_GAP_MS;
                if (!p.mask) { err = "repeat: unknown button"; return false; }
                if (!emit(n, p, err)) return false;
            }

            int tail = n;
            Instr endr; endr.op = OP_ENDREP; endr.jump = (uint16_t)head;
            if (!emit(n, endr, err)) return false;
            gEmitDst[head].jump = (uint16_t)tail;   // REPEAT -> its ENDREP

        } else {
            err = String("unknown block type: ") + t;
            return false;
        }
    }
    return true;
}

// Programs arrive either as a single "blocks" list (the original format, still
// accepted) or as "tracks": a list of lists that run at the same time.
static int compileInto(int slot, Instr* dst, Compiled& out, String& errOut)
{
    String json = load(slot);
    if (json.isEmpty()) { errOut = "slot is empty"; return -1; }

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, json);
    if (err) { errOut = String("json: ") + err.c_str(); return -1; }

    gEmitDst = dst;
    out = Compiled{};
    int n = 0;

    if (doc["tracks"].is<JsonArrayConst>()) {
        for (JsonArrayConst blocks : doc["tracks"].as<JsonArrayConst>()) {
            if (out.tracks >= MAX_TRACKS) { errOut = "too many tracks"; return -1; }
            if (blocks.size() == 0) continue;          // skip empty tracks

            out.track[out.tracks].start = (uint16_t)n;
            if (!flatten(blocks, n, 0, errOut)) return -1;
            Instr fin; fin.op = OP_END;
            if (!emit(n, fin, errOut)) return -1;
            out.track[out.tracks].end = (uint16_t)n;
            out.tracks++;
        }
        if (out.tracks == 0) { errOut = "no blocks"; return -1; }
    } else {
        out.track[0].start = 0;
        if (!flatten(doc["blocks"].as<JsonArrayConst>(), n, 0, errOut)) return -1;
        Instr fin; fin.op = OP_END;
        if (!emit(n, fin, errOut)) return -1;
        out.track[0].end = (uint16_t)n;
        out.tracks = 1;
    }

    out.total          = (uint16_t)n;
    gMeta[slot].blocks = (uint16_t)n;
    return n;
}

bool compile(int slot, Compiled& out, String& errOut)
{
    return compileInto(slot, gInstr, out, errOut) >= 0;
}

int validate(int slot, String& errOut)
{
    // 8 KB is far too much for the stack on a web-server task, so the scratch
    // buffer goes on the heap. It only lives for the length of one upload.
    Instr* scratch = (Instr*)malloc(sizeof(Instr) * MAX_INSTR);
    if (!scratch) { errOut = "out of memory"; return -1; }

    Compiled tmp;
    int n = compileInto(slot, scratch, tmp, errOut);
    free(scratch);
    gEmitDst = gInstr;
    return n;
}

} // namespace Programs


// =============================================================================
//  The VM
// =============================================================================
bool ProgramVM::start(int slot, String& errOut)
{
    Programs::Compiled c;
    if (!Programs::compile(slot, c, errOut)) return false;

    slot_       = slot;
    trackCount_ = c.tracks;
    startedAt_  = millis();
    running_    = true;

    for (int i = 0; i < MAX_TRACKS; i++) {
        Track& t = track_[i];
        t = Track{};
        if (i < c.tracks) {
            t.active = true;
            t.start  = c.track[i].start;
            t.end    = c.track[i].end;
            t.pc     = t.start;
        }
    }

    Serial.printf("[vm] start slot %d \"%s\" (%u instructions, %u track%s)\n",
                  slot, Programs::meta(slot).name, c.total,
                  c.tracks, c.tracks == 1 ? "" : "s");
    return true;
}

void ProgramVM::stop()
{
    if (running_) Serial.printf("[vm] stopped at %u/%u\n", pc(), total());
    running_ = false;
    slot_    = -1;
    for (auto& t : track_) t.active = false;
}

// ---- aggregate progress across tracks ---------------------------------------
uint16_t ProgramVM::pc() const
{
    uint16_t n = 0;
    for (const auto& t : track_) if (t.active) n = (uint16_t)(n + (t.pc - t.start));
    return n;
}

uint16_t ProgramVM::total() const
{
    uint16_t n = 0;
    for (uint8_t i = 0; i < trackCount_; i++) n = (uint16_t)(n + (track_[i].end - track_[i].start));
    return n;
}

uint32_t ProgramVM::loops() const
{
    uint32_t n = 0;
    for (const auto& t : track_) n += t.loops;
    return n;
}

uint8_t ProgramVM::percent() const
{
    uint16_t tot = total();
    return tot ? (uint8_t)(pc() * 100UL / tot) : 0;
}

bool ProgramVM::tick(PadState& pad)
{
    if (!running_) return false;

    uint32_t now  = millis();
    bool     any  = false;

    for (uint8_t i = 0; i < trackCount_; i++) {
        if (!track_[i].active) continue;
        if (stepTrack(track_[i], now)) any = true;
    }

    // Merge every track's view into the one state the host sees.
    PadState merged;
    for (uint8_t i = 0; i < trackCount_; i++) {
        const PadState& p = track_[i].pad;

        merged.buttons |= p.buttons;
        merged.lx = (int8_t)clampi(merged.lx + p.lx, -100, 100);
        merged.ly = (int8_t)clampi(merged.ly + p.ly, -100, 100);
        merged.rx = (int8_t)clampi(merged.rx + p.rx, -100, 100);
        merged.ry = (int8_t)clampi(merged.ry + p.ry, -100, 100);

        merged.mods |= p.mods;
        for (int k = 0; k < MAX_KEYS_HELD; k++)
            if (p.keys[k]) merged.addKey(p.keys[k]);

        merged.mouseBtns |= p.mouseBtns;
        merged.mouseDx    = (int8_t)clampi(merged.mouseDx + p.mouseDx, -127, 127);
        merged.mouseDy    = (int8_t)clampi(merged.mouseDy + p.mouseDy, -127, 127);
        merged.mouseWheel = (int8_t)clampi(merged.mouseWheel + p.mouseWheel, -127, 127);
    }
    pad = merged;

    if (!any) { stop(); pad.reset(); return false; }
    return true;
}

bool ProgramVM::stepTrack(Track& tr, uint32_t now)
{
    PadState& pad = tr.pad;

    // Mouse movement and wheel are per-report deltas, not state. They must not
    // survive into the next report or the pointer would drift forever.
    pad.mouseDx = pad.mouseDy = pad.mouseWheel = 0;

    // Guard against a runaway program that never yields: at most a few hundred
    // instructions per tick, so the web server and buttons still get serviced.
    for (int budget = 0; budget < 256; budget++) {
        if (tr.pc >= tr.end) { tr.active = false; pad.reset(); return false; }

        Instr& in = gInstr[tr.pc];

        switch (in.op) {

        case OP_END:
            pad.reset();
            tr.active = false;
            return false;

        case OP_PRESS:
            if (tr.phase == 0) {
                pad.buttons |= in.mask;
                tr.deadline = now + (uint32_t)in.a;
                tr.phase    = 1;
                return true;                       // yield while held
            }
            if (now < tr.deadline) return true;
            if (tr.phase == 1) {
                pad.buttons &= ~in.mask;
                tr.deadline = now + (uint32_t)in.b;
                tr.phase    = 2;
                return true;                       // yield during the gap
            }
            tr.phase = 0; tr.pc++;
            break;

        case OP_DOWN:
            pad.buttons |= in.mask;
            tr.pc++;
            break;

        case OP_UP:
            if (in.mask) pad.buttons &= ~in.mask;
            else         pad.buttons = 0;
            tr.pc++;
            break;

        case OP_WAIT:
            if (tr.phase == 0) {
                tr.deadline = now + (uint32_t)in.a;
                tr.phase    = 1;
                return true;
            }
            if (now < tr.deadline) return true;
            tr.phase = 0; tr.pc++;
            break;

        case OP_STICK:
            if (tr.phase == 0) {
                if (in.arg) { pad.rx = (int8_t)in.a; pad.ry = (int8_t)in.b; }
                else        { pad.lx = (int8_t)in.a; pad.ly = (int8_t)in.b; }
                tr.deadline = now + (uint32_t)in.c;
                tr.phase    = 1;
                return true;
            }
            if (now < tr.deadline) return true;
            if (in.arg) { pad.rx = 0; pad.ry = 0; }
            else        { pad.lx = 0; pad.ly = 0; }
            tr.phase = 0; tr.pc++;
            break;

        case OP_STICK_SET:
            if (in.arg) { pad.rx = (int8_t)in.a; pad.ry = (int8_t)in.b; }
            else        { pad.lx = (int8_t)in.a; pad.ly = (int8_t)in.b; }
            tr.pc++;
            break;

        case OP_REPEAT:
            if (tr.sp >= MAX_LOOP_DEPTH) {         // should be impossible
                Serial.println("[vm] loop stack overflow");
                tr.active = false;
                return false;
            }
            // count 0 means "forever"; we store -1 as the sentinel
            tr.stack[tr.sp].start     = tr.pc;
            tr.stack[tr.sp].remaining = in.a > 0 ? (int16_t)in.a : -1;
            tr.sp++;
            tr.pc++;
            break;

        case OP_ENDREP: {
            if (tr.sp == 0) { tr.pc++; break; }    // defensive
            Frame& f = tr.stack[tr.sp - 1];
            if (f.remaining < 0) {                 // infinite
                tr.loops++;
                tr.pc = (uint16_t)(f.start + 1);
            } else if (--f.remaining > 0) {
                tr.loops++;
                tr.pc = (uint16_t)(f.start + 1);
            } else {
                tr.sp--;
                tr.pc++;
            }
            break;
        }

        // ---- keyboard --------------------------------------------------------
        case OP_KEY:
            if (tr.phase == 0) {
                pad.mods |= (uint8_t)in.mask;
                if (in.arg) pad.addKey(in.arg);
                tr.deadline = now + (uint32_t)in.a;
                tr.phase    = 1;
                return true;
            }
            if (now < tr.deadline) return true;
            if (tr.phase == 1) {
                if (in.arg) pad.removeKey(in.arg);
                pad.mods &= (uint8_t)~in.mask;
                tr.deadline = now + (uint32_t)in.b;
                tr.phase    = 2;
                return true;
            }
            tr.phase = 0; tr.pc++;
            break;

        case OP_KEY_DOWN:
            pad.mods |= (uint8_t)in.mask;
            if (in.arg) pad.addKey(in.arg);
            tr.pc++;
            break;

        case OP_KEY_UP:
            if (!in.arg && !in.mask) {                 // release everything
                pad.mods = 0;
                memset(pad.keys, 0, sizeof(pad.keys));
            } else {
                if (in.arg) pad.removeKey(in.arg);
                pad.mods &= (uint8_t)~in.mask;
            }
            tr.pc++;
            break;

        // ---- mouse -----------------------------------------------------------
        case OP_MOUSE_MOVE: {
            // Mouse reports are relative and one byte per axis, so a long move
            // has to be dribbled out over many reports. Spreading it over the
            // requested duration also looks far more human than one jump.
            if (tr.phase == 0) {
                tr.moveLeftX = in.a;
                tr.moveLeftY = in.b;
                tr.moveEnd   = now + (uint32_t)in.c;
                tr.phase     = 1;
                return true;
            }
            int32_t remaining = (int32_t)(tr.moveEnd - now);
            if (remaining <= 0) {                       // finish the remainder
                pad.mouseDx = (int8_t)clampi(tr.moveLeftX, -127, 127);
                pad.mouseDy = (int8_t)clampi(tr.moveLeftY, -127, 127);
                tr.moveLeftX -= pad.mouseDx;
                tr.moveLeftY -= pad.mouseDy;
                if (tr.moveLeftX || tr.moveLeftY) return true;   // more to send
                tr.phase = 0; tr.pc++;
                break;
            }
            int steps = (int)(remaining / REPORT_INTERVAL_MS) + 1;
            int stepX = tr.moveLeftX / steps;
            int stepY = tr.moveLeftY / steps;
            if (!stepX && tr.moveLeftX) stepX = tr.moveLeftX > 0 ? 1 : -1;
            if (!stepY && tr.moveLeftY) stepY = tr.moveLeftY > 0 ? 1 : -1;
            pad.mouseDx = (int8_t)clampi(stepX, -127, 127);
            pad.mouseDy = (int8_t)clampi(stepY, -127, 127);
            tr.moveLeftX -= pad.mouseDx;
            tr.moveLeftY -= pad.mouseDy;
            return true;
        }

        case OP_MOUSE_CLICK:
            if (tr.phase == 0) {
                pad.mouseBtns |= in.arg;
                tr.deadline = now + (uint32_t)in.a;
                tr.phase    = 1;
                return true;
            }
            if (now < tr.deadline) return true;
            if (tr.phase == 1) {
                pad.mouseBtns &= (uint8_t)~in.arg;
                tr.deadline = now + (uint32_t)in.b;
                tr.phase    = 2;
                return true;
            }
            tr.phase = 0; tr.pc++;
            break;

        case OP_MOUSE_DOWN:
            pad.mouseBtns |= in.arg;
            tr.pc++;
            break;

        case OP_MOUSE_UP:
            if (in.arg) pad.mouseBtns &= (uint8_t)~in.arg;
            else        pad.mouseBtns = 0;
            tr.pc++;
            break;

        case OP_MOUSE_SCROLL:
            if (tr.phase == 0) { tr.scrollLeft = in.b; tr.phase = 1; }
            if (tr.scrollLeft <= 0) { tr.phase = 0; tr.pc++; break; }
            pad.mouseWheel = (int8_t)clampi(in.a, -127, 127);
            tr.scrollLeft--;
            return true;                    // one notch per report

        default:
            tr.pc++;
            break;
        }
    }
    return true;
}
