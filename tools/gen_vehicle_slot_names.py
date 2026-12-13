"""Generate src/data/vehicle_slot_names.h: names for the game's vehicle part slots.

Usage:  python -I tools/gen_vehicle_slot_names.py <ShadesScene.log> [more logs...]

GTA VI names part slots by joaat of a plain lowercase name ("bumper_f" -> 0xE7A4B1F5, "dirt" -> 0x18824E6B).
The customizer logs every slot hash it reads ("CUSTOM   slot XXXXXXXX ..."). This script collects those hashes,
hashes a curated vehicle vocabulary (1-3 words plus side / number suffixes) and keeps the names that match.
The vocabulary is deliberately small so a chance collision is unlikely (about 0.1 expected per 400 slots).
Names already in the header are kept, so the table only grows. Takes about a minute.
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "src", "data", "vehicle_slot_names.h")


def joaat(s):
    h = 0
    for c in s.lower().encode():
        h = (h + c) & 0xFFFFFFFF
        h = (h + (h << 10)) & 0xFFFFFFFF
        h ^= h >> 6
    h = (h + (h << 3)) & 0xFFFFFFFF
    h ^= h >> 11
    h = (h + (h << 15)) & 0xFFFFFFFF
    return h


WORDS = """accent aerial aerials air airfilter antenna arch arches armour armor audio axle back badge badges bars base
bash bed bodykit body bonnet boost boot brake brakes bulb bulbs bullbar bullbars bumper bumpers cab cage caliper calipers camber
canard canards cap cargo catches chassis chrome chute colour colours color colors console cover covers dash dashboard decal decals
detail diffuser dirt door doors drive engine exhaust exhausts extra extras fairing fender fenders filter fin fins finish flames fog
foglights fork forks frame front fuel gauge gauges gear glass grill grille guard guards handle handlebars handles handling hazard
headlight headlights height hitch hood horn hub hubs induction intake intakes interior kit lamp lamps left lettering lift light lightbar
lights lip livery liveries logo louvres lug material mirror mirrors mudflaps mudguard mudguards neon nerf nitrous nuts paint panel
panels pedals pipe pipes plate plates pillar primary rack rails rear rim rims rollcage roof roofrack scoop scoops seat seats secondary
shifter side sides sidewall skid skirt skirts snorkel speaker speakers spare splitter spoiler spokes sprocket steering step steps
sticker stickers strip stripe stripes struts sump sunroof sunstrip suspension tags tail taillight taillights tank tint tow tracker
transmission trim truck trunk turbo tyre tyres tire tires underglow upholstery vent vents visor wear wheel wheels wheelie width wing
wings window windows windscreen windshield winch spacing size presets preset wiper wipers bar cluster harness cushion headrest
ornament plaque seatbelt sunvisor tailgate tonneau toolbox ladder lightbars spotlights spotlight beacon siren cowl
splash stance offset track balls charm feelers vinyl wrap pearl metallic matte gloss roofline bodywork""".split()
SUFFIX = ["", "_f", "_r", "_l", "_lf", "_rf", "_lr", "_rr", "_fl", "_fr", "_rl", "_front", "_rear", "_left", "_right",
          "_1", "_2", "_3", "_4", "1", "2", "3", "4", "_a", "_b", "_c", "_d"]
FIRST = ["livery", "wear", "lights", "light", "stickers", "sticker", "paint", "colour", "color", "tint", "trim", "chrome",
         "decal", "decals", "wheel", "tyre", "tyres", "rims", "neon", "interior", "seat", "door", "doors", "bumper", "skirt",
         "roof", "window", "windows", "engine", "exhaust", "suspension", "calipers", "mirror", "grill", "bonnet", "plate"]

# slots whose names are not plain words, identified from script evidence (rage.tools): scripts read these two as the paint
KNOWN = {0xFDB508CB: "Paint 1 (body)", 0x96853611: "Paint 2 (body)"}


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    targets = set()
    for p in sys.argv[1:]:
        for ln in open(p, encoding="utf-8", errors="replace"):
            m = re.search(r"CUSTOM\s+slot ([0-9A-F]{8}) ", ln)
            if m:
                targets.add(int(m.group(1), 16))
    names = dict(KNOWN)
    if os.path.exists(OUT):
        for m in re.finditer(r"\{ 0x([0-9A-F]{8})u, \"([^\"]+)\" \}", open(OUT, encoding="ascii").read()):
            names.setdefault(int(m.group(1), 16), m.group(2))
    todo = targets - set(names)
    print(f"{len(targets)} slot hashes in the logs, {len(names)} already named, {len(todo)} to search")
    words = sorted(set(WORDS))
    hits = {}

    def test(s):
        h = joaat(s)
        if h in todo:
            hits.setdefault(h, set()).add(s)

    for a in words:
        for sf in SUFFIX:
            test(a + sf)
        for b in words:
            for sf in SUFFIX:
                test(a + "_" + b + sf)
    for a in FIRST:
        for b in words:
            for c in words:
                for sf in ("", "_f", "_r", "_front", "_rear", "_l"):
                    test(a + "_" + b + "_" + c + sf)
    for h, s in hits.items():
        if len(s) == 1:
            names[h] = next(iter(s))
        else:
            print(f"  ambiguous {h:08X}: {sorted(s)} (skipped)")
    rows = sorted(names.items())
    with open(OUT, "w", encoding="ascii", newline="\n") as f:
        f.write("#pragma once\n// GENERATED by tools/gen_vehicle_slot_names.py from the customizer's slot logs. Do not edit by hand.\n")
        f.write(f"// {len(rows)} named part slots (game hash = joaat of the lowercase name).\n#include <cstdint>\n\n")
        f.write("namespace shades::data {\n\nstruct VehSlotName { uint32_t hash; const char* name; };\n\n")
        f.write("// sorted by hash for binary search\ninline constexpr VehSlotName kVehSlotNames[] = {\n")
        for h, n in rows:
            f.write(f"    {{ 0x{h:08X}u, \"{n}\" }},\n")
        f.write("};\n\n} // namespace shades::data\n")
    print(f"wrote {OUT}: {len(rows)} names ({len(hits)} new this run)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
