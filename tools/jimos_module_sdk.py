#!/usr/bin/env python3
"""jimos-module: build, test and scaffold a JimOS module in its own folder, anywhere, with the SDK alone (ADR 0020,
docs/modules.md). The SDK is what `jimos sdk export DIR` writes (tools/jimos_sdk.py): this script lives in DIR/tools,
DIR/bin/jimos-module runs it. No JimOS source tree is needed.

usage:
  jimos-module new NAME [--kind synth|effect|master-secondary] [DIR]
        a working module in DIR (default ./NAME): module.json, NAME.c (a descriptor, process, parameters, a picture
        and values in words, a log line), include/jim/engines/NAME.h, tests/test_NAME.c, CMakeLists.txt (for a
        JimOS tree's modules/). NAME: a C identifier in lower case. A synth makes a sound; an effect passes its input; a
        master-secondary is the effect's code as mixer mode's T2 page, on the master after its effects.
  jimos-module build DIR [--sim-only]
        DIR/build/: the module file for the unit (ID-VERSION.jmod: compiled with the SDK's Blackfin toolchain, linked
        and checked by mkjmod: only the SDK's exports, no hardware, the stack), and the simulator's (ID-VERSION.sim.jmod:
        a host library in the same header). module.json is checked first (ADR 0016). --sim-only: the second alone.
  jimos-module test DIR
        each DIR/tests/test_*.c built on this computer with the module's sources, the SDK's libraries (DSP, drawing,
        the UI kit) and its test support (support/test.h), and run
  jimos-module push DIR [--modules WATCH]
        the simulator's file into the folder a running `jimos sim` watches (default: sdk.json's sim_modules): it loads
        at once. For the unit: `jimos module push DIR.jmod --target device` from a JimOS checkout.
  jimos-module info DIR|FILE.jmod
        a module file's header (mkjmod info), or the folder's manifest

Sources: every DIR/*.c (not tests/), headers from DIR and DIR/include. The descriptor is the one `const jim_module`
the sources define. Exit status: 0 done, 1 a check or test failed, 2 bad usage or a build failure.
"""
from __future__ import annotations

import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

SDK = Path(__file__).resolve().parent.parent
CONFIG = json.loads((SDK / "sdk.json").read_text()) if (SDK / "sdk.json").exists() else {}
BFIN_FLAGS = ["-mcpu=bf524-any", "-ffreestanding", "-fno-tree-loop-distribute-patterns", "-falign-functions=8", "-O3",
              "-DNDEBUG", "-std=c17", "-fcallgraph-info=su"]
WARNINGS = ["-Wall", "-Wextra", "-Wshadow", "-Wstrict-prototypes", "-Wmissing-prototypes"]
KINDS = ("synth", "effect", "master-secondary")


def tool(name: str):
    spec = importlib.util.spec_from_file_location(name, SDK / "tools" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def say(text: str) -> None:
    print(f"jimos-module: {text}", flush=True)


def fail(text: str, status: int = 2) -> int:
    print(f"jimos-module: {text}", file=sys.stderr)
    return status


def run(cmd: list[str], cwd: Path | None = None) -> bool:
    done = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
    if done.returncode != 0:
        sys.stderr.write(done.stdout + done.stderr)
    elif done.stderr.strip():
        sys.stderr.write(done.stderr)  # warnings
    return done.returncode == 0


def option(args: list[str], name: str, default: str | None = None) -> str | None:
    if name in args:
        i = args.index(name)
        if i + 1 >= len(args):
            raise SystemExit(fail(f"{name} needs a value"))
        return args[i + 1]
    return default


def positional(args: list[str]) -> list[str]:
    values = {option(args, o) for o in ("--kind", "--modules")}
    return [a for a in args if not a.startswith("--") and a not in values]


# ---- a module's folder ----

def manifest_of(folder: Path) -> dict:
    path = folder / "module.json"
    try:
        m = json.loads(path.read_text())
    except (OSError, json.JSONDecodeError) as e:
        raise SystemExit(fail(f"{path}: {e}", 1))
    problems = tool("check_modules").check_manifest(m, None, "module.json")
    if m.get("abi") != CONFIG.get("abi"):
        problems.append(f"module.json: abi {m.get('abi')!r}, this SDK's JimOS is ABI {CONFIG.get('abi')}")
    if problems:
        raise SystemExit(fail("\n  ".join(["the manifest (ADR 0016, docs/modules.md):"] + problems), 1))
    return m


def sources(folder: Path) -> list[Path]:
    found = sorted(folder.glob("*.c"))
    if not found:
        raise SystemExit(fail(f"{folder}: no .c sources"))
    return found


def descriptor_name(folder: Path) -> str:
    names = []
    for c in sources(folder):
        names += re.findall(r"^const jim_module (\w+) = \{", c.read_text(errors="replace"), re.M)
    if len(names) != 1:
        raise SystemExit(fail(f"{folder}: one `const jim_module NAME = {{...}};` expected in its sources, found "
                              f"{len(names)}", 1))
    return names[0]


def includes(folder: Path) -> list[str]:
    return [f"-I{folder}", f"-I{folder / 'include'}", f"-I{SDK / 'include'}"]


# ---- build ----

def build_sim(folder: Path, m: dict) -> Path:
    """The simulator's module file: the module as a host library, in a .jmod header (mkjmod host)."""
    out = folder / "build" / "sim"
    out.mkdir(parents=True, exist_ok=True)
    entry = out / "entry.c"
    name = descriptor_name(folder)
    entry.write_text(f'/* Generated by jimos-module: the library\'s module (the simulator asks for it by this name). */\n'
                     f'#include "jim/module.h"\nextern const jim_module {name};\n'
                     f'const jim_module *jim_module_entry(void);\n'
                     f'const jim_module *jim_module_entry(void)\n{{\n    return &{name};\n}}\n')
    lib = out / f"{folder.name}.so"
    link = ["-undefined", "dynamic_lookup"] if sys.platform == "darwin" else ["-Wl,-Bsymbolic"]
    cc = CONFIG.get("host_cc", "cc")
    if not run([cc, "-std=c17", "-g", "-O1", "-fPIC", "-shared", *WARNINGS, *includes(folder),
                *map(str, sources(folder)), str(entry), *link, "-o", str(lib)]):
        raise SystemExit(fail("the host build failed"))
    jmod = folder / "build" / f"{m['id']}-{m['version']}.sim.jmod"
    mkjmod = tool("mkjmod")
    try:
        mkjmod.build_host(lib, jmod, m)
    except mkjmod.Refused as e:
        raise SystemExit(fail(f"refused: {e}", 1))
    return jmod


def build_unit(folder: Path, m: dict) -> tuple[Path, dict]:
    """The unit's module file: the Blackfin objects (with their call graphs), then mkjmod's link and checks."""
    out = folder / "build" / "bfin"
    out.mkdir(parents=True, exist_ok=True)
    gcc = str(Path(CONFIG["toolchain"]) / "bin" / "bfin-elf-gcc")
    if not Path(gcc).exists():
        raise SystemExit(fail(f"no Blackfin compiler at {gcc} (sdk.json's toolchain)"))
    objects = []
    for c in sources(folder):
        obj = out / (c.stem + ".obj")
        if not run([gcc, *BFIN_FLAGS, *WARNINGS, *includes(folder), "-c", str(c), "-o", str(obj)], cwd=out):
            raise SystemExit(fail(f"the Blackfin build of {c.name} failed"))
        objects.append(str(obj))
    mkjmod = tool("mkjmod")
    jmod = folder / "build" / f"{m['id']}-{m['version']}.jmod"
    try:
        return mkjmod.build_jmod(folder, jmod, out, m, None, m["version"], objects=objects)
    except mkjmod.Refused as e:
        raise SystemExit(fail(f"refused: {e}", 1))


def cmd_build(args: list[str]) -> int:
    names = positional(args)
    if len(names) != 1:
        return fail("usage: jimos-module build DIR [--sim-only]")
    folder = Path(names[0]).resolve()
    m = manifest_of(folder)
    say(f"{m['id']} {m['version']} ({m['kind']}), from {folder}")
    sim = build_sim(folder, m)
    say(f"the simulator's: {sim}")
    if "--sim-only" in args:
        return 0
    if CONFIG.get("host_only"):
        return fail("this SDK was exported for the host alone (no stack table): --sim-only, or `jimos sdk export`")
    jmod, info = build_unit(folder, m)
    say(f"the unit's: {jmod}: {info['bytes']} bytes (code {info['code']}, rodata {info['rodata']}, data {info['data']}, "
        f"bss {info['bss']}), {len(info['imports'])} imports; stack: "
        + ", ".join(f"{k} {v}" for k, v in info["stack"].items()))
    caps = m.get("capabilities", [])
    say(f"capabilities: {', '.join(caps) if caps else 'none'}; " +
        ("PRIVILEGED: runs outside isolation (only for a kind that can't run isolated: docs/modules.md)"
         if m.get("privileged") is True else "runs isolated"))
    return 0


# ---- test ----

def cmd_test(args: list[str]) -> int:
    names = positional(args)
    if len(names) != 1:
        return fail("usage: jimos-module test DIR")
    folder = Path(names[0]).resolve()
    tests = sorted((folder / "tests").glob("test_*.c"))
    if not tests:
        say(f"{folder.name} has no tests (tests/test_<name>.c)")
        return 0
    out = folder / "build" / "tests"
    out.mkdir(parents=True, exist_ok=True)
    cc = CONFIG.get("host_cc", "cc")
    lib = SDK / "host" / "lib"
    support = SDK / "test"
    status = 0
    for t in tests:
        program = out / t.stem
        if not run([cc, "-std=c17", "-g", "-DJIM_TEST_HOST", *WARNINGS, *includes(folder), f"-I{support}",
                    str(t), *map(str, sources(folder)), str(support / "support" / "test.c"),
                    str(support / "support" / "test_io_host.c"), f"-L{lib}", "-ljim_ui", "-ljim_gfx", "-ljim_hal",
                    "-ljim_dsp", "-lm", "-o", str(program)]):
            status = 1
            say(f"{t.name}: didn't build")
            continue
        done = subprocess.run([str(program)])
        say(f"{t.name}: {'passed' if done.returncode == 0 else 'FAILED'}")
        status |= done.returncode != 0
    return status


# ---- push (the simulator), info ----

def cmd_push(args: list[str]) -> int:
    names = positional(args)
    if len(names) != 1:
        return fail("usage: jimos-module push DIR [--modules WATCH]")
    folder = Path(names[0]).resolve()
    m = manifest_of(folder)
    sim = build_sim(folder, m)
    watch = Path(option(args, "--modules", CONFIG.get("sim_modules", str(SDK / "sim-modules"))))
    watch.mkdir(parents=True, exist_ok=True)
    temp = watch / f".{m['id']}.jmod.part"
    shutil.copyfile(sim, temp)
    temp.replace(watch / f"{m['id']}.jmod")  # whole, at once: the simulator never reads half a file
    say(f"{m['id']}: in {watch}: a `jimos sim` watching it loads it at its next frame")
    return 0


def cmd_info(args: list[str]) -> int:
    names = positional(args)
    if len(names) != 1:
        return fail("usage: jimos-module info DIR|FILE.jmod")
    if names[0].endswith(".jmod"):
        return tool("mkjmod").main(["mkjmod", "info", names[0]])
    m = manifest_of(Path(names[0]).resolve())
    print(json.dumps(m, indent=2))
    return 0


# ---- new ----

def cmd_new(args: list[str]) -> int:
    names = positional(args)
    kind = option(args, "--kind", "synth")
    if not names or len(names) > 2 or kind not in KINDS:
        return fail(f"usage: jimos-module new NAME [--kind {'|'.join(KINDS)}] [DIR]")
    name = names[0]
    if not re.fullmatch(r"[a-z][a-z0-9_]{0,11}", name):
        return fail("NAME: a C identifier in lower case, at most 12 characters (it is shown on screen)")
    folder = Path(names[1] if len(names) == 2 else name).resolve()
    if folder.exists() and any(folder.iterdir()):
        return fail(f"{folder} exists and isn't empty")
    files = scaffold(name, kind)
    for rel, text in files.items():
        path = folder / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
    say(f"{"an" if kind[0] in "aeiou" else "a"} {kind} called {name} in {folder}:")
    for rel in files:
        print(f"  {rel}")
    print(f"next: jimos module build {folder}    (then: jimos module push {folder} --target sim, test, install)")
    return 0


def scaffold(name: str, kind: str) -> dict[str, str]:
    upper = name.upper()
    module_id = f"com.example.{name.replace('_', '-')}"
    manifest = {
        "schema": 1, "id": module_id, "version": "0.1.0", "kind": kind, "abi": CONFIG.get("abi", 1), "name": name,
        "description": ("A saw through a lowpass filter with an envelope: a starting point." if kind == "synth" else
                        "A tone control, a dry/wet mix and a level: a starting point."),
        "license": "MIT", "authors": ["you"], "capabilities": ["log"],
    }
    header = f"""/* {name}: a JimOS {kind} module. */
#ifndef JIM_ENGINES_{upper}_H
#define JIM_ENGINES_{upper}_H

#include "jim/module.h"

enum {{ {upper}_PARAM_{'CUTOFF' if kind == 'synth' else 'TONE'}, {upper}_PARAM_{'RESONANCE' if kind == 'synth' else 'MIX'}, {upper}_PARAM_{'RELEASE' if kind == 'synth' else 'LEVEL'}, {upper}_PARAM_{'LEVEL' if kind == 'synth' else 'BALANCE'} }};

extern const jim_module jim_engine_{name};

#endif
"""
    template = SYNTH if kind == "synth" else EFFECT
    if kind == "master-secondary":  # the effect's code as the master's second page (docs/modules.md, by type)
        for old, new in SECONDARY:
            if old not in template:
                raise SystemExit("the scaffold's effect template changed: update SECONDARY")
            template = template.replace(old, new)
    source = template.replace("NAME_UPPER", upper).replace("NAME_ID", module_id).replace("NAME", name)
    test = (SYNTH_TEST if kind == "synth" else EFFECT_TEST).replace("NAME_UPPER", upper).replace("NAME", name)
    cmake = f"""# {name} (docs/modules.md): in a JimOS tree's modules/{name}/, built and tested with the rest. Outside one, the SDK
# builds it without this file: jimos module build DIR (or the SDK's bin/jimos-module build DIR).
add_library(jim_engine_{name} STATIC {name}.c)
target_include_directories(jim_engine_{name} PUBLIC include)
target_link_libraries(jim_engine_{name} PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)

jim_module_test(test_{name} tests/test_{name}.c LIBS jim_engine_{name} jim_ui jim_gfx)
"""
    return {"module.json": json.dumps(manifest, indent=2) + "\n", f"{name}.c": source,
            f"include/jim/engines/{name}.h": header, f"tests/test_{name}.c": test, "CMakeLists.txt": cmake,
            ".gitignore": "build/\n"}


SYNTH = r'''/*
 * NAME: a JimOS synth, from `jimos module new` (docs/modules.md, "Your first module"). Yours to change.
 *
 * One voice, the last note held: a band-limited saw (jim/dsp/osc_blep.h) through a lowpass filter (jim/dsp/svf.h),
 * shaped by an envelope (jim/dsp/env.h) ticked every TICK frames. Fixed point throughout (jim/dsp/fixed.h): no
 * floating point, no heap. Its page is the UI kit's blocks with a picture (visual) and the cutoff in words (show); it
 * says hello in JimOS's log (config->log, the capability "log" in module.json).
 */
#include "jim/engines/NAME.h"

#include "jim/dsp/env.h"
#include "jim/dsp/osc_blep.h"
#include "jim/dsp/pitch.h"
#include "jim/dsp/svf.h"
#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/ui.h"

#define TICK 32u                       /* frames an envelope step: 1378 a second */
#define CUTOFF_LOW (36 * JIM_PITCH_SEMITONE) /* the filter's range, as a pitch: C2 to F#9 */
#define CUTOFF_SPAN (90 * JIM_PITCH_SEMITONE)

typedef struct NAME_state {
    const jim_log_service *log; /* the core's table (not into this state): kept from init */
    jim_phase phase;
    uint32_t increment;
    jim_blep_norm norm;
    jim_svf filter;
    jim_svf_coefs coefs;
    jim_adsr env;
    jim_adsr_shape shape;
    q31 level;          /* the envelope now */
    uint32_t tick_left; /* frames to its next step */
    uint8_t note;       /* held, or 0 */
    q15 values[JIM_ENCODERS];
} NAME_state;

static void set(NAME_state *s, unsigned p, q15 v)
{
    v = v < 0 ? 0 : v;
    s->values[p] = v;
    if (p == NAME_UPPER_PARAM_CUTOFF || p == NAME_UPPER_PARAM_RESONANCE) {
        const int32_t pitch = CUTOFF_LOW + (int32_t)((uint32_t)s->values[NAME_UPPER_PARAM_CUTOFF] * CUTOFF_SPAN / Q15_MAX);
        s->coefs = jim_svf_design(pitch, jim_svf_damping(s->values[NAME_UPPER_PARAM_RESONANCE]));
    } else if (p == NAME_UPPER_PARAM_RELEASE) { /* each step 1 - 2^-k of the last: 0.1 s to 14 s to -80 dB */
        s->shape.release_coef = Q31_MAX - (q31)((1u << 27) >> (v >> 12));
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    NAME_state *s = state;
    s->log = config->log;
    s->shape.attack_step = Q31_MAX / 8;            /* 8 steps: 6 ms */
    s->shape.decay_coef = Q31_MAX - (Q31_MAX >> 7);
    s->shape.sustain = Q31_MAX / 10 * 7;
    for (unsigned p = 0; p < JIM_ENCODERS; p++) {
        set(s, p, jim_engine_NAME.params[p].initial);
    }
    jim_log(s->log, JIM_LOG_INFO, "hello from NAME");
}

static void handle_event(void *state, const jim_event *event)
{
    NAME_state *s = state;
    switch (event->type) {
    case JIM_EVENT_NOTE_ON:
        s->note = event->note;
        s->increment = jim_pitch_increment(event->note * JIM_PITCH_SEMITONE);
        s->norm = jim_blep_norm_for(s->increment);
        jim_adsr_gate_on(&s->env);
        break;
    case JIM_EVENT_NOTE_OFF:
        if (event->note == s->note) {
            s->note = 0;
            jim_adsr_gate_off(&s->env);
        }
        break;
    case JIM_EVENT_STOP:
        s->note = 0;
        jim_adsr_gate_off(&s->env);
        break;
    case JIM_EVENT_PARAM:
        if (event->param < JIM_ENCODERS) {
            set(s, event->param, event->value);
        }
        break;
    default: /* every event it doesn't know: ignored, as the ABI asks */
        break;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    (void)in_left;
    (void)in_right;
    NAME_state *s = state;
    jim_svf filter = s->filter; /* in locals around the loop (svf.h) */
    const jim_svf_coefs coefs = s->coefs;
    const q15 gain = s->values[NAME_UPPER_PARAM_LEVEL];
    for (uint32_t n = 0; n < frames; n++) {
        if (s->tick_left == 0) {
            s->level = jim_adsr_tick(&s->env, &s->shape);
            s->tick_left = TICK;
        }
        s->tick_left--;
        q31 out = 0;
        if (s->env.stage != JIM_ADSR_IDLE) {
            const q31 saw = jim_blep_saw(s->phase, s->increment, s->norm);
            s->phase += s->increment;
            out = q31_mul_q15(q31_mul_q31(jim_svf_lowpass(&filter, &coefs, saw >> 1), s->level), gain);
        }
        out_left[n] = out;
        out_right[n] = out;
    }
    s->filter = filter;
}

/* The page's picture: a saw, as bright as the envelope is open, its teeth rounded as the cutoff falls. */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const NAME_state *s = state;
    const int teeth = 3, w = (x1 - x0) * JIM_SUB / teeth, top = (y0 + 6) * JIM_SUB, bottom = (y1 - 6) * JIM_SUB;
    const int soft = (Q15_MAX - s->values[NAME_UPPER_PARAM_CUTOFF]) * (w / 2) / Q15_MAX;
    jim_path p;
    jim_path_begin(&p, 0, 0);
    jim_move(&p, x0 * JIM_SUB, bottom);
    for (int i = 0; i < teeth; i++) {
        const int x = x0 * JIM_SUB + i * w;
        jim_curve_to(&p, x + w - soft, bottom - (bottom - top) / 2, x + w, top + soft / 4, x + w, top);
        jim_line_to(&p, x + w, bottom);
    }
    jim_style st = JIM_STYLE(jim_ui_encoder_colour(JIM_ENCODER_1));
    st.alpha = 96 + (int)(s->level >> 23); /* 96..351, so at least faint */
    st.alpha = st.alpha > 256 ? 256 : st.alpha;
    jim_stroke(canvas, &p, &st);
}

/* The cutoff as the note it sits on ("c5"); the rest the host's way (0-100). */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    static const char *const names[12] = { "c", "c#", "d", "d#", "e", "f", "f#", "g", "g#", "a", "a#", "b" };
    const NAME_state *s = state;
    if (param != NAME_UPPER_PARAM_CUTOFF || max < 8u) {
        return -2;
    }
    const q15 v = s->values[param];
    const int note = (CUTOFF_LOW + (int32_t)((uint32_t)v * CUTOFF_SPAN / Q15_MAX)) / JIM_PITCH_SEMITONE;
    char octave[12];
    jim_decimal(octave, note / 12 - 1);
    jim_str_copy(text, (int)max, names[note % 12]);
    jim_str_append(text, (int)max, octave);
    return (int)((int32_t)v * 1000 / Q15_MAX);
}

const jim_module jim_engine_NAME = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = "NAME_ID",
    .name = "NAME",
    .state_size = sizeof(NAME_state),
    .state_align = _Alignof(NAME_state),
    .params = {
        [NAME_UPPER_PARAM_CUTOFF] = { "cutoff", 20000 },
        [NAME_UPPER_PARAM_RESONANCE] = { "resonance", 8000 },
        [NAME_UPPER_PARAM_RELEASE] = { "release", 12000 },
        [NAME_UPPER_PARAM_LEVEL] = { "level", 20000 },
    },
    .help = { "a saw through a lowpass, one voice" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .visual = visual,
    .show = show,
};
'''

# What makes the effect's source a master secondary's: its header line and its descriptor's kind (no `listed`: it is
# in no effects list). (old, new) pairs applied to EFFECT.
SECONDARY = (
    (" * NAME: a JimOS effect, from",
     " * NAME: a JimOS master secondary: mixer mode's T2. Its process() is on the master's sound, after the master's\n"
     " * effects and before the output (without one it would be a page only). From"),
    ("""    .kind = JIM_MODULE_EFFECT,
    .listed = { 0, 0, NAME_UPPER_PARAM_MIX + 1u }, /* the effects list shows its mix, on white */
""", """    .kind = JIM_MODULE_MASTER_SECONDARY,
"""),
)

EFFECT = r'''/*
 * NAME: a JimOS effect, from `jimos module new` (docs/modules.md, "Your first module"). Yours to change.
 *
 * Per channel: a one-pole lowpass (tone: open at the top), mixed with the dry input (mix), then a level (unity at
 * half) and a balance. As it starts (tone open, mix full, level half, balance centred) it passes its input as it
 * came, nearly bit for bit. Fixed point throughout (jim/dsp/fixed.h): no floating point, no heap. Its page is the UI
 * kit's blocks with a picture (visual) and the level in words (show); it says hello in JimOS's log (config->log, the
 * capability "log" in module.json).
 */
#include "jim/engines/NAME.h"

#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/ui.h"

#define TONE_DARK 1500 /* the lowpass's coefficient at tone 0: a corner near 330 Hz */

typedef struct NAME_state {
    const jim_log_service *log; /* the core's table (not into this state): kept from init */
    q31 lowpass[2];             /* left, right */
    q31 peak;                   /* the loudest output since the picture last looked, for the picture */
    q15 values[JIM_ENCODERS];
} NAME_state;

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    NAME_state *s = state;
    s->log = config->log;
    for (unsigned p = 0; p < JIM_ENCODERS; p++) {
        s->values[p] = jim_engine_NAME.params[p].initial;
    }
    jim_log(s->log, JIM_LOG_INFO, "hello from NAME");
}

static void handle_event(void *state, const jim_event *event)
{
    NAME_state *s = state;
    if (event->type == JIM_EVENT_PARAM && event->param < JIM_ENCODERS) {
        s->values[event->param] = event->value < 0 ? 0 : event->value;
    }
}

/* One channel. `in` may be null (the slot has no input) or `out` itself (in place): each frame read before written. */
static q31 channel(q31 *lowpass, const q31 *in, q31 *out, uint32_t frames, q15 tone, q31 mix, q15 gain)
{
    q31 lp = *lowpass, peak = 0;
    for (uint32_t n = 0; n < frames; n++) {
        const q31 x = in ? in[n] : 0;
        lp = tone == Q15_MAX ? x : q31_add_sat(lp, q31_mul_q15(q31_sub_sat(x, lp), tone)); /* the top: open */
        const q31 y = q31_mul_q15(q31_crossfade(x, lp, mix), gain);
        const q31 loud = q31_add_sat(y, y); /* the level's unity is at half: 2 x gain */
        out[n] = loud;
        const q31 a = loud < 0 ? (loud == Q31_MIN ? Q31_MAX : -loud) : loud;
        peak = a > peak ? a : peak;
    }
    *lowpass = lp;
    return peak;
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    NAME_state *s = state;
    const q15 tone = (q15)(TONE_DARK + (int32_t)s->values[NAME_UPPER_PARAM_TONE] * (Q15_MAX - TONE_DARK) / Q15_MAX);
    const q31 mix = q15_to_q31(s->values[NAME_UPPER_PARAM_MIX]);
    const q15 level = s->values[NAME_UPPER_PARAM_LEVEL];
    const int32_t balance = s->values[NAME_UPPER_PARAM_BALANCE] - 16384; /* -16384 left .. 16383 right */
    const q15 left = balance > 0 ? (q15)((int32_t)level * (16384 - balance) / 16384) : level;
    const q15 right = balance < 0 ? (q15)((int32_t)level * (16384 + balance) / 16384) : level;
    const q31 pl = channel(&s->lowpass[0], in_left, out_left, frames, tone, mix, left);
    const q31 pr = channel(&s->lowpass[1], in_right, out_right, frames, tone, mix, right);
    const q31 p = pl > pr ? pl : pr;
    s->peak = p > s->peak ? p : s->peak - (s->peak >> 3); /* falls back slowly between looks */
}

/* The page's picture: a level line across, as high as the sound is loud, tilted by the balance. */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const NAME_state *s = state;
    const int h = (y1 - y0 - 8) * JIM_SUB, base = (y1 - 4) * JIM_SUB;
    const int lift = (int)((s->peak >> 16) * h / 32768);
    const int tilt = (s->values[NAME_UPPER_PARAM_BALANCE] - 16384) * (h / 4) / 16384;
    jim_path p;
    jim_path_begin(&p, 0, 0);
    jim_move(&p, x0 * JIM_SUB, base - lift + tilt);
    jim_line_to(&p, x1 * JIM_SUB, base - lift - tilt);
    jim_style st = JIM_STYLE(jim_ui_encoder_colour(JIM_ENCODER_3));
    jim_stroke(canvas, &p, &st);
    jim_fill(canvas, x0, y1 - 4, x1, y1 - 3, JIM_UI_DIM);
}

/* The level in words ("x1.0"); the rest the host's way (0-100). */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const NAME_state *s = state;
    if (param != NAME_UPPER_PARAM_LEVEL || max < 8u) {
        return -2;
    }
    const int32_t tenths = ((int32_t)s->values[param] * 20 + Q15_MAX / 2) / Q15_MAX; /* 0..20: x0.0 .. x2.0, rounded */
    char whole[12], tenth[12];
    jim_decimal(whole, tenths / 10);
    jim_decimal(tenth, tenths % 10);
    jim_str_copy(text, (int)max, "x");
    jim_str_append(text, (int)max, whole);
    jim_str_append(text, (int)max, ".");
    jim_str_append(text, (int)max, tenth);
    return (int)((int32_t)s->values[param] * 1000 / Q15_MAX);
}

const jim_module jim_engine_NAME = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_EFFECT,
    .listed = { 0, 0, NAME_UPPER_PARAM_MIX + 1u }, /* the effects list shows its mix, on white */
    .id = "NAME_ID",
    .name = "NAME",
    .state_size = sizeof(NAME_state),
    .state_align = _Alignof(NAME_state),
    .params = {
        [NAME_UPPER_PARAM_TONE] = { "tone", Q15_MAX },
        [NAME_UPPER_PARAM_MIX] = { "mix", Q15_MAX },
        [NAME_UPPER_PARAM_LEVEL] = { "level", 16384 },
        [NAME_UPPER_PARAM_BALANCE] = { "balance", 16384 },
    },
    .help = { "a tone control, a mix and a level" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .visual = visual,
    .show = show,
};
'''

SYNTH_TEST = r'''/*
 * NAME's tests (docs/modules.md, "Testing"): run on this computer with `jimos module test DIR`. A note makes a sound,
 * the same whatever the host's block size, and silence after its release.
 */
#include "jim/engines/NAME.h"
#include "support/test.h"

#define FRAMES 22050u

static uint64_t memory[256];

static void *fresh(void)
{
    CHECK(jim_engine_NAME.state_size <= sizeof memory);
    for (uint32_t i = 0; i < sizeof memory / sizeof memory[0]; i++) {
        memory[i] = 0;
    }
    const jim_module_config config = { .max_frames = 64u }; /* no log here: jim_log checks for null */
    jim_engine_NAME.init(memory, &config);
    return memory;
}

/* A note held for half the frames, the rest after it: the output's hash, in blocks of `block` frames. */
static uint32_t render(uint32_t block, q31 *peak)
{
    static q31 left[64], right[64];
    void *s = fresh();
    const jim_event on = { 0, JIM_EVENT_NOTE_ON, 60, 100, 0, 0 }, off = { 0, JIM_EVENT_NOTE_OFF, 60, 0, 0, 0 };
    jim_engine_NAME.handle_event(s, &on);
    uint32_t hash = TEST_HASH_START;
    *peak = 0;
    for (uint32_t done = 0; done < FRAMES;) {
        if (done == FRAMES / 2) { /* the note-off at its frame: a block is split there, as the host does */
            jim_engine_NAME.handle_event(s, &off);
        }
        uint32_t n = block;
        n = done < FRAMES / 2 && done + n > FRAMES / 2 ? FRAMES / 2 - done : n;
        n = done + n > FRAMES ? FRAMES - done : n;
        jim_engine_NAME.process(s, 0, 0, left, right, n);
        hash = test_hash_stereo(hash, left, right, n);
        for (uint32_t i = 0; i < n && done < FRAMES / 2; i++) {
            *peak = left[i] > *peak ? left[i] : *peak;
        }
        done += n;
    }
    return hash;
}

static void a_note_sounds(void)
{
    q31 peak;
    (void)render(64, &peak);
    CHECK(peak > Q31_MAX / 100); /* above -40 dBFS */
}

static void block_size_invariance(void)
{
    q31 peak;
    const uint32_t whole = render(64, &peak);
    CHECK_EQ_I(render(49, &peak), whole);
    CHECK_EQ_I(render(1, &peak), whole);
}

static void silent_after_release(void)
{
    static q31 left[64], right[64];
    void *s = fresh();
    const jim_event on = { 0, JIM_EVENT_NOTE_ON, 48, 100, 0, 0 }, off = { 0, JIM_EVENT_NOTE_OFF, 48, 0, 0, 0 };
    const jim_event fast = { 0, JIM_EVENT_PARAM, 0, 0, NAME_UPPER_PARAM_RELEASE, 0 };
    jim_engine_NAME.handle_event(s, &fast);
    jim_engine_NAME.handle_event(s, &on);
    for (int i = 0; i < 20; i++) {
        jim_engine_NAME.process(s, 0, 0, left, right, 64);
    }
    jim_engine_NAME.handle_event(s, &off);
    for (int i = 0; i < 200; i++) { /* 0.3 s */
        jim_engine_NAME.process(s, 0, 0, left, right, 64);
    }
    for (int i = 0; i < 64; i++) {
        CHECK_EQ_I(left[i], 0);
    }
}

int main(void)
{
    RUN(a_note_sounds);
    RUN(block_size_invariance);
    RUN(silent_after_release);
    return test_summary();
}
'''

EFFECT_TEST = r'''/*
 * NAME's tests (docs/modules.md, "Testing"): run on this computer with `jimos module test DIR`. As it starts it passes
 * its input; the tone darkens it; the output is the same whatever the host's block size.
 */
#include "jim/engines/NAME.h"
#include "jim/dsp/osc_sine.h"
#include "support/test.h"

static uint64_t memory[64];

static void *fresh(void)
{
    CHECK(jim_engine_NAME.state_size <= sizeof memory);
    for (uint32_t i = 0; i < sizeof memory / sizeof memory[0]; i++) {
        memory[i] = 0;
    }
    const jim_module_config config = { .max_frames = 64u }; /* no log here: jim_log checks for null */
    jim_engine_NAME.init(memory, &config);
    return memory;
}

/* A 1 kHz sine at -6 dBFS, frames [at, at + n) */
static void sine(q31 *out, uint32_t at, uint32_t n)
{
    const uint32_t increment = 97391549u; /* 2^32 x 1000 / 44100 */
    for (uint32_t i = 0; i < n; i++) {
        out[i] = jim_sine_at((at + i) * increment) >> 1;
    }
}

static void passes_its_input(void)
{
    static q31 in[64], left[64], right[64];
    void *s = fresh();
    for (uint32_t at = 0; at < 4410; at += 64) {
        sine(in, at, 64);
        jim_engine_NAME.process(s, in, in, left, right, 64);
        for (uint32_t i = 0; i < 64; i++) {
            const q31 d = left[i] - in[i];
            CHECK((d < 0 ? -d : d) < 8); /* within a few LSB */
            CHECK_EQ_I(right[i], left[i]);
        }
    }
}

static void the_tone_darkens(void)
{
    static q31 in[64], left[64], right[64];
    void *s = fresh();
    const jim_event dark = { 0, JIM_EVENT_PARAM, 0, 0, NAME_UPPER_PARAM_TONE, 0 };
    jim_engine_NAME.handle_event(s, &dark);
    q31 peak = 0;
    for (uint32_t at = 0; at < 4410; at += 64) {
        sine(in, at, 64);
        jim_engine_NAME.process(s, in, in, left, right, 64);
        for (uint32_t i = 0; i < 64 && at > 2000; i++) {
            peak = left[i] > peak ? left[i] : peak;
        }
    }
    CHECK(peak < (Q31_MAX >> 1) / 2); /* 1 kHz three times above the corner: under half */
}

static uint32_t render(uint32_t block)
{
    static q31 in[64], left[64], right[64];
    void *s = fresh();
    const jim_event dark = { 0, JIM_EVENT_PARAM, 0, 0, NAME_UPPER_PARAM_TONE, 9000 };
    jim_engine_NAME.handle_event(s, &dark);
    uint32_t hash = TEST_HASH_START;
    for (uint32_t at = 0; at + block <= 64u * 49u; at += block) {
        sine(in, at, block);
        jim_engine_NAME.process(s, in, in, left, right, block);
        hash = test_hash_stereo(hash, left, right, block);
    }
    return hash;
}

static void block_size_invariance(void)
{
    CHECK_EQ_I(render(49), render(64)); /* 3136 frames either way */
}

int main(void)
{
    RUN(passes_its_input);
    RUN(the_tone_darkens);
    RUN(block_size_invariance);
    return test_summary();
}
'''


VERBS = {"new": cmd_new, "build": cmd_build, "test": cmd_test, "push": cmd_push, "info": cmd_info}


def main(args: list[str]) -> int:
    if not args or args[0] in ("-h", "--help", "help"):
        print(__doc__)
        return 0 if args else 2
    if args[0] not in VERBS:
        return fail(f"unknown verb '{args[0]}'\n{__doc__}")
    if args[0] != "new" and not CONFIG:
        return fail(f"{SDK} isn't an SDK (no sdk.json): `jimos sdk export DIR` makes one")
    return VERBS[args[0]](args[1:])


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
