// =============================================================================
//  programs.h - program storage + the non-blocking execution VM
// =============================================================================
//
//  A program arrives from the phone as nested JSON:
//
//    { "name": "Pokemon grind",
//      "blocks": [
//        { "t":"press",  "b":"A", "hold":80 },
//        { "t":"wait",   "ms":500 },
//        { "t":"repeat", "n":5, "c":[ {"t":"press","b":"B"} ] },
//        { "t":"stick",  "s":"L", "x":0, "y":100, "ms":2000 },
//        { "t":"loop",   "c":[ ... ] }          // repeat forever
//      ] }
//
//  On load it is FLATTENED into a linear instruction array with jump targets,
//  so execution is a simple program counter plus a small loop stack. That is
//  what makes stopping instant: there is no recursion and no delay() anywhere,
//  the VM just returns after each state change and the main loop stays alive.
//
// =============================================================================
#pragma once
#include <Arduino.h>
#include "config.h"
#include "controller.h"

enum Op : uint8_t {
    OP_END = 0,
    OP_PRESS,      // mask, a=holdMs, b=gapMs
    OP_DOWN,       // mask            (press and keep holding)
    OP_UP,         // mask            (release)
    OP_WAIT,       // a=ms
    OP_STICK,      // arg=0:L 1:R, a=x, b=y, c=ms   (returns to centre after)
    OP_STICK_SET,  // arg=0:L 1:R, a=x, b=y         (stays until changed)
    OP_REPEAT,     // a=count (0 = forever), jump = index of matching ENDREP
    OP_ENDREP,     //                        jump = index of matching REPEAT

    // ---- keyboard ----------------------------------------------------------
    OP_KEY,        // arg=usage, mask=mods, a=holdMs, b=gapMs
    OP_KEY_DOWN,   // arg=usage, mask=mods
    OP_KEY_UP,     // arg=usage, mask=mods   (usage 0 and mask 0 = release all)

    // ---- mouse -------------------------------------------------------------
    OP_MOUSE_MOVE,   // a=dx, b=dy, c=ms   (spread over the duration)
    OP_MOUSE_CLICK,  // arg=button mask, a=holdMs, b=gapMs
    OP_MOUSE_DOWN,   // arg=button mask
    OP_MOUSE_UP,     // arg=button mask    (0 = release all)
    OP_MOUSE_SCROLL  // a=amount, b=steps
};

struct Instr {
    uint8_t  op   = OP_END;
    uint8_t  arg  = 0;
    uint32_t mask = 0;
    int16_t  a = 0, b = 0, c = 0;
    uint16_t jump = 0;
};

struct ProgramMeta {
    char     name[24] = {0};
    uint16_t blocks   = 0;    // instruction count after flattening
    bool     used     = false;
};

// -----------------------------------------------------------------------------
namespace Programs {

// Mounts the filesystem and reads the name of every occupied slot.
bool begin();

const ProgramMeta& meta(int slot);
int  slotCount();                       // how many slots are occupied
int  nextUsedSlot(int from, int dir);   // wraps; returns `from` if none other

// Raw JSON in / out - this is exactly what the phone sends and receives.
bool   save(int slot, const String& json, String& errOut);
String load(int slot);                  // "" if empty
bool   erase(int slot);

// Where each parallel track starts and ends inside the instruction buffer.
struct TrackSpan { uint16_t start; uint16_t end; };

struct Compiled {
    TrackSpan track[MAX_TRACKS];
    uint8_t   tracks = 0;
    uint16_t  total  = 0;      // instructions used across all tracks
};

// Compile a slot into the live instruction buffer. Returns false on error.
// Only safe when the VM is not running - use validate() otherwise.
bool compile(int slot, Compiled& out, String& errOut);

// Same checks, but flattened into a heap scratch buffer so it can be called
// while a program is executing. Returns the instruction count, or -1.
int  validate(int slot, String& errOut);

} // namespace Programs


// -----------------------------------------------------------------------------
//  The VM
// -----------------------------------------------------------------------------
// -----------------------------------------------------------------------------
//  Tracks run at the same time. Each one is an independent program counter with
//  its own loop stack and its own view of the controller; every tick they are
//  merged into a single pad state that goes to the console:
//
//     buttons  OR'd together   - two tracks holding A is just A held
//     sticks   summed, clamped - one track steering while another taps is the
//                                normal case, and two tracks fighting over the
//                                same stick at least behaves predictably
//
//  This is what lets you hold a direction while hammering a button, which a
//  single sequential program simply cannot express.
// -----------------------------------------------------------------------------
class ProgramVM {
public:
    // Load a compiled slot and arm the VM. Returns false with a message if the
    // slot is empty or the JSON is malformed.
    bool start(int slot, String& errOut);
    void stop();

    // Advance every track. Call each loop() iteration; mutates `pad` in place.
    // Returns false once all tracks have finished (or the VM was stopped).
    bool tick(PadState& pad);

    bool     running()  const { return running_; }
    int      slot()     const { return slot_; }
    uint8_t  tracks()   const { return trackCount_; }
    uint32_t elapsed()  const { return running_ ? millis() - startedAt_ : 0; }

    // Aggregated across tracks, for the display and the web UI.
    uint16_t pc()      const;
    uint16_t total()   const;
    uint32_t loops()   const;
    uint8_t  percent() const;

private:
    struct Frame { uint16_t start; int16_t remaining; };

    struct Track {
        bool     active   = false;
        uint16_t start    = 0;
        uint16_t end      = 0;
        uint16_t pc       = 0;
        uint8_t  phase    = 0;
        uint32_t deadline = 0;
        uint32_t loops    = 0;
        uint8_t  sp       = 0;
        Frame    stack[MAX_LOOP_DEPTH];
        PadState pad;

        // A mouse report carries one signed byte per axis, so a 600 px move
        // has to be paid off across many reports; these hold what is left.
        int32_t  moveLeftX = 0, moveLeftY = 0;
        uint32_t moveEnd   = 0;
        int16_t  scrollLeft = 0;
    };

    // Advance one track until it needs to wait. Returns false when it is done.
    bool stepTrack(Track& t, uint32_t now);

    bool     running_    = false;
    int      slot_       = -1;
    uint32_t startedAt_  = 0;
    uint8_t  trackCount_ = 0;
    Track    track_[MAX_TRACKS];
};

extern Instr     gInstr[MAX_INSTR];
extern ProgramVM gVM;
