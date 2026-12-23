#!/usr/bin/env python3
"""Makes presets.js and stn_weights.inc from the original's files.

Run from this folder: python3 make-data.py
"""
import glob, json, os, re
import xml.etree.ElementTree as ET

here = os.path.dirname(os.path.abspath(__file__))
source = os.path.join(here, "../../upstream/chow-tape/Plugin/Source")

# ---- the nets: 11 steps of bias by 21 of saturation, 49 weights each
rows = []
for width in range(0, 101, 10):
    models = json.load(open(f"{source}/Processors/Hysteresis/STN_Models/hyst_width_{width}.json"))
    for sat in range(0, 101, 5):
        flat = []
        for layer in models[f"drive_{sat}_{width}"]["layers"]:
            kernel, bias = layer["weights"]
            flat += [w for row in kernel for w in row] + bias
        assert len(flat) == 49
        rows.append(",".join(f"{w:.9g}" for w in flat))  # they are single precision
open(f"{here}/stn_weights.inc", "w").write(",\n".join(rows) + "\n")

# ---- the presets
clean = lambda x: float(f"{x:.4g}")
at = lambda key, scale=1: (key, lambda v: v * scale)
PARAMS = {
    "ingain": at("inGain"), "outgain": at("outGain"),
    # 0 to 100 up to version 2.10, 0 to 1 since: the original now plays 55 as 100 %.
    "drywet": ("mix", lambda v: v / 100 if v > 1 else v),
    "ifilt_onoff": at("filtersOn"), "ifilt_low": at("lowCut"), "ifilt_high": at("highCut"), "ifilt_makeup": at("cutMakeup"),
    "mid_side": at("midSide"), "stereo_balance": at("balance"), "stereo_makeup": at("balanceMakeup"),
    "tone_onoff": at("toneOn"), "h_bass": at("bass", 18), "h_treble": at("treble", 18), "h_tfreq": at("toneFreq"),
    "comp_onoff": at("compOn"), "comp_amt": at("compAmount"), "comp_attack": at("compAttack"), "comp_release": at("compRelease"),
    "hyst_onoff": at("tapeOn"), "drive": at("drive"), "sat": at("saturation"), "width": at("bias"), "mode": at("mode"),
    "chew_onoff": at("chewOn"), "chew_depth": at("chewDepth"), "chew_freq": at("chewFreq"), "chew_var": at("chewVar"),
    "deg_onoff": at("degradeOn"), "deg_depth": at("degradeDepth"), "deg_amt": at("degradeAmount"), "deg_var": at("degradeVar"),
    "deg_env": at("degradeEnv"), "deg_point1x": at("degradeTenth"),
    "flutter_onoff": at("wobbleOn"), "wow_depth": at("wowDepth"), "wow_rate": ("wowRate", lambda v: 4.5 ** v - 1),
    "wow_var": at("wowVar"), "wow_drift": at("wowDrift"), "depth": at("flutterDepth"), "rate": ("flutterRate", lambda v: 0.1 * 1000 ** v),
    "loss_onoff": at("lossOn"), "speed": at("speed"), "spacing": at("spacing"), "thick": at("thickness"), "gap": at("gap"), "azimuth": at("azimuth"),
}
# Oversampling and mix groups were never part of a preset.
IGNORED = {"os", "os_factor", "os_mode", "os_render_factor", "os_render_mode", "os_render_like_realtime", "mix_group", "preset"}
text = open(f"{here}/def.js").read()
RANGE = {k: (float(a), float(b), float(d)) for k, a, b, d in re.findall(r'key: "(\w+)".*?min: ([-\d.]+), max: ([-\d.]+), def: ([-\d.]+)', text)}
RENAMED = {"TC-260": "Home Reel-to-Reel", "808 Comp and Tone": "Boom Comp and Tone", "808 Maker": "Boom Maker", "Old MPC": "Old Sampler",
           "User_ThatDirtyLofi Less Noise": "That Dirty LoFi, Less Noise", "Fat II": "Fat", "Bass Pusher I": "Bass Pusher"}
VENDOR = {"Factory": "Jatin Chowdhury", "CoolWAV": "Cool WAV"}
ORDER = ["Factory", "Sink", "AEIOU", "Carter", "CoolWAV", "RK"]
presets, seen = [], set()
root = f"{source}/Presets/PresetConfigs"
for path in glob.glob(f"{root}/**/*.chowpreset", recursive=True):
    tree = ET.parse(path).getroot()
    given = {p.get("id"): float(p.get("value")) for p in tree.iter("PARAM") if p.get("value") is not None}
    # Files from before these sections had a switch: they were always on.
    for switch, amount in (("chew_onoff", "chew_depth"), ("deg_onoff", "deg_depth")):
        if switch not in given and given[amount] > 0:
            given[switch] = 1
    values = {}
    for key, v in given.items():
        if key in IGNORED:
            continue
        name, convert = PARAMS[key]
        lo, hi, default = RANGE[name]
        v = min(hi, max(lo, clean(convert(v))))
        if v != default:
            values[name] = int(v) if v == int(v) else v
    parts = os.path.relpath(path, root).split(os.sep)
    # The category tells the rest of Carter's and RK's apart.
    group = VENDOR.get(parts[0], parts[0]) + (f": {tree.get('category')}" if tree.get("category") else "")
    name = RENAMED.get(tree.get("name"), tree.get("name"))
    presets.append(((ORDER.index(parts[0]), group, name != "Default", name), name, group, values))
presets.sort(key=lambda p: p[0])
lines = []
for _, name, group, values in presets:
    while name in seen:
        name = f"{name} ({group.split(':')[0]})"
    seen.add(name)
    body = ", ".join(f"{k}: {v}" for k, v in values.items())
    lines.append(f'  {{ name: {json.dumps(name)}, group: {json.dumps(group)}, values: {{ {body} }} }},')
open(f"{here}/presets.js", "w").write("// Made by make-data.py from the original's preset files.\nexport const PRESETS = [\n" + "\n".join(lines) + "\n];\n")
print(len(presets), "presets")
