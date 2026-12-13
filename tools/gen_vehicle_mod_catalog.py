"""Generate src/data/vehicle_mod_catalog.h from the game's item database dump (items.json).

Usage:  python -I tools/gen_vehicle_mod_catalog.py <path-to-items.json>

Every vehicle_mod item keeps its id, display name, shop subcategory, price and paint swatch colour.
The customizer looks up the part hashes the game returns for a vehicle in this table to give them names.
Subcategory names were worked out by hand from the parts each one holds (see the playtest notes).
"""
import collections
import json
import os
import sys

# group ids (must match VehModGroup in the header)
BODY, WHEELS, PAINT, LIGHTS, INTERIOR, PERF, ACCESS, RESTORE, LOOKS, OTHER, SYSTEM = range(11)
GROUP_NAMES = ["Body Kit", "Wheels & Tyres", "Paint & Finish", "Lights & Neon", "Interior",
               "Engine & Performance", "Accessories", "Wear & Condition", "Factory Looks", "Other Slots",
               "System (careful)"]

SUBCATS = {
    0x12D416B7: ("Livery & Decals", PAINT),
    0x98037E21: ("Wrap / Paint Job", PAINT),
    0xB46AF632: ("Roof Rack", BODY),
    0xF18C8BF9: ("Exhaust", PERF),
    0x2F8805AC: ("Rims", WHEELS),
    0x87BD310C: ("Spoiler / Wing", BODY),
    0xF45D7091: ("Rear Bumper", BODY),
    0x9A003BD4: ("Front Bumper", BODY),
    0x0D7DA873: ("Primary Paint", PAINT),
    0x087AEEFA: ("Side Skirts", BODY),
    0xE6E1CDA5: ("Secondary Paint", PAINT),
    0x33F9B3A7: ("Accent Paint", PAINT),
    0xE6C31522: ("Front Splitter", BODY),
    0xADF11BD5: ("Build Kit", LOOKS),
    0x336F2D56: ("Factory Look", LOOKS),
    0xA3B41016: ("Air Filter", PERF),
    0xEEE5E56D: ("Rear Diffuser", BODY),
    0x67D18E29: ("Supercharger / Turbo", PERF),
    0x2C6074F5: ("Sponsor Decals", PAINT),
    0x16513903: ("Canards", BODY),
    0xB467DF79: ("Tyre Lettering", WHEELS),
    0x283ADBF6: ("Tow Hitch", ACCESS),
    0xE2B321F8: ("Hood", BODY),
    0xAFF22527: ("Side Steps", BODY),
    0x5CDD495F: ("Roof Scoop", BODY),
    0x887D350A: ("Bed Cage", BODY),
    0x63E5615D: ("Skid Plate", BODY),
    0xC960637C: ("Bull Bars", BODY),
    0xE0AE768D: ("Steering Wheel", INTERIOR),
    0x8C02B348: ("Window Stickers", PAINT),
    0xD70C135D: ("Spotlights", LIGHTS),
    0x331035CE: ("Sound System", INTERIOR),
    0xDC8B32CB: ("Tyres", WHEELS),
    0x93451597: ("Suspension / Stance", WHEELS),
    0xAE012E1D: ("Wheelie Bars", BODY),
    0x14E82285: ("Mirrors", BODY),
    0xC619BDFF: ("Seats", INTERIOR),
    0x8068FDF0: ("Handguards", BODY),
    0x08E64A60: ("Front Mudguard", BODY),
    0x577E49EB: ("Sprocket", PERF),
    0xBFFF7F24: ("Fuel Cap", BODY),
    0x104083B3: ("Trim Colour", PAINT),
    0x260C2F62: ("Trim Colour 2", PAINT),
    0x5DFAF8F2: ("Engine Upgrade", PERF),
    0x580CE8C0: ("Rear Mudguard", BODY),
    0x9B2FB6BF: ("Plate Position", ACCESS),
    0xD69EF375: ("Rim Finish", WHEELS),
    0x01C64A38: ("Rim Finish 2", WHEELS),
    0x13C82F9E: ("Rim Finish 3", WHEELS),
    0xCE3C6463: ("Spare Wheel", ACCESS),
    0x9EEAA25B: ("Upholstery", INTERIOR),
    0x38DF8E55: ("Headlights", LIGHTS),
    0xC9FAD96F: ("Headlight Bulbs", LIGHTS),
    0x86AE8ABD: ("Forks", BODY),
    0x6C58F3B5: ("Sump Guard", BODY),
    0x6F29BB9C: ("Carbon Finish", PAINT),
    0x6319D10E: ("Plating", PAINT),
    0xA7DC3D83: ("Windshield", BODY),
    0x5CD712E0: ("Wheel Size", WHEELS),
    0xEC810F9A: ("Aerial", ACCESS),
    0xB8556CDD: ("Interior Colour", INTERIOR),
    0x6E3AC525: ("Handlebars", BODY),
    0x43FC2904: ("Anodized Finish", PAINT),
    0xA622966B: ("Truck Bed", BODY),
    0x6946D5BA: ("Sissy Bar", BODY),
    0x326AF18E: ("Lightbar", LIGHTS),
    0xB4968B29: ("Drag Chute", ACCESS),
    0xC3570C9D: ("Roof", BODY),
    0x13F8BB77: ("Accent Colour", PAINT),
    0xFEB2531A: ("Panniers", ACCESS),
    0xF1FFD78B: ("Plate Frame", ACCESS),
    0x9F74F7AC: ("Window Tint", PAINT),
    0xCBD37E6C: ("Plaque", ACCESS),
    0xED7EFCE5: ("Paint Finish", PAINT),
    0x75336436: ("Light Tint", LIGHTS),
    0x651762BB: ("Glass Tint", PAINT),
    0x31B7BFE7: ("Detail Colour", PAINT),
    0x0D0E839E: ("Shifter", INTERIOR),
    0x7ED11ACC: ("Carbon Weave", PAINT),
    0xCD8E2E96: ("Roll Cage", INTERIOR),
    0xDED0E412: ("Exhaust Flames", PERF),
    0x05000F2B: ("Fins", BODY),
    0x1116A5D4: ("Neon", LIGHTS),
    0x42910F9F: ("Neon 2", LIGHTS),
    0x64B60D65: ("Neon 3", LIGHTS),
    0x44E22F99: ("Fork Finish", PAINT),
    0x934334B7: ("Sunstrip", PAINT),
    0x406AEE15: ("Snorkel", BODY),
    0xE6833B9B: ("Paint Type", PAINT),
    0x54210DA0: ("Rim Accent", WHEELS),
    0xE78029D0: ("Rim Paint Style", WHEELS),
    0xC6905F19: ("Lug Nut Finish", WHEELS),
    0x09BC18F8: ("Hood Catches", BODY),
    0x452DC5EC: ("Tow Charm", ACCESS),
    0x9F4D2E36: ("Skirting", BODY),
    0x4D3CD855: ("Seat Colour", INTERIOR),
    0x0F2D2B30: ("Rear Fairing", BODY),
    0xC1628704: ("Seat Paint Style", INTERIOR),
    0x1CF1D664: ("Interior Style", INTERIOR),
    0xB025C624: ("Dash Style", INTERIOR),
    0x8CC1B59E: ("Truck Nuts", ACCESS),
    0x41D7D4B0: ("Curb Feelers", ACCESS),
    0x0F3A0D64: ("Transmission", PERF),
    0xA249160F: ("Frame Finish", PAINT),
    0x3CAD8962: ("Nerf Bars", BODY),
    0x75DE45B1: ("Boost (Nitrous / KERS)", PERF),
    0x387F59C4: ("Luggage", ACCESS),
    0x9372FA28: ("Aero Cover", BODY),
    0xC7F4E818: ("Front Fairing", BODY),
}


def cstr(s):
    s = s.replace("�", "o")
    s = "".join(c if 32 <= ord(c) < 127 else "?" for c in s)
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    with open(sys.argv[1], encoding="utf-8", errors="replace") as f:
        db = json.load(f)
    build = db.get("build", "?")
    items = [x for x in db["items"] if x.get("category") == "vehicle_mod"]

    # subcategory table: named ones first (in the order above), then anything new
    sub_order = list(SUBCATS.keys())
    counts = collections.Counter(int(x.get("subcategoryHash", "0x0"), 16) for x in items)
    unnamed = []
    for h, _ in counts.most_common():
        if h in SUBCATS:
            continue
        sample = [x.get("displayName", "") for x in items if int(x.get("subcategoryHash", "0x0"), 16) == h][:1]
        name = sample[0] if sample else "Parts"
        if name.startswith("Restore "):
            SUBCATS[h] = (name, RESTORE)
        else:
            SUBCATS[h] = (name or "Parts", ACCESS)
            unnamed.append((hex(h), counts[h], name))
        sub_order.append(h)
    sub_index = {h: i for i, h in enumerate(sub_order)}
    if len(sub_order) > 255:
        raise SystemExit("too many subcategories for a uint8_t index")

    names, name_index = [], {}
    rows = []
    seen = set()
    for x in items:
        iid = int(x["id"], 16)
        if iid in seen:
            continue
        seen.add(iid)
        label = x.get("displayName") or "?"
        st = x.get("subtype")
        if st and st != label:
            label = f"{label} ({st})"
        if label not in name_index:
            name_index[label] = len(names)
            names.append(label)
        sw = x.get("swatch")
        rgb, flags = 0, 0
        if isinstance(sw, str) and sw.startswith("#") and len(sw) == 7:
            rgb = int(sw[1:], 16)
            flags |= 1
        price = int(x.get("price") or 0)
        sub = sub_index.get(int(x.get("subcategoryHash", "0x0"), 16), 0)
        rows.append((iid, rgb, name_index[label], sub, flags, max(0, min(price, 0xFFFFFFFF))))
    rows.sort()
    if len(names) > 65535:
        raise SystemExit("too many names for a uint16_t index")

    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "data", "vehicle_mod_catalog.h")
    with open(out, "w", encoding="ascii", newline="\n") as f:
        f.write("#pragma once\n")
        f.write(f"// GENERATED by tools/gen_vehicle_mod_catalog.py from the game item database (build {build}).\n")
        f.write("// Do not edit by hand: change the script and run it again.\n")
        f.write(f"// {len(rows)} vehicle parts, {len(names)} names, {len(sub_order)} shop subcategories.\n")
        f.write("#include <cstdint>\n\nnamespace shades::data {\n\n")
        f.write("enum VehModGroup : uint8_t { " + ", ".join(
            f"VMG_{n}" for n in ["Body", "Wheels", "Paint", "Lights", "Interior", "Performance", "Accessories", "Restore", "Looks",
                              "Other", "System"]
        ) + ", VMG_Count };\n")
        f.write("inline constexpr const char* kVehModGroupNames[VMG_Count] = { " + ", ".join(cstr(n) for n in GROUP_NAMES) + " };\n\n")
        f.write("struct VehModSubcat { uint32_t hash; const char* name; uint8_t group; };\n")
        f.write("// rgb: paint swatch 0xRRGGBB when (flags & 1); price in dollars (0 = not sold)\n")
        f.write("struct VehModItem { uint32_t id; uint32_t rgb; uint16_t name; uint8_t subcat; uint8_t flags; uint32_t price; };\n\n")
        f.write("inline constexpr VehModSubcat kVehModSubcats[] = {\n")
        for h in sub_order:
            n, g = SUBCATS[h]
            f.write(f"    {{ 0x{h:08X}u, {cstr(n)}, {g} }},\n")
        f.write("};\n\n")
        f.write("inline constexpr const char* kVehModNames[] = {\n")
        for i in range(0, len(names), 6):
            f.write("    " + ", ".join(cstr(n) for n in names[i:i + 6]) + ",\n")
        f.write("};\n\n")
        f.write("// sorted by id for binary search\n")
        f.write("inline constexpr VehModItem kVehModItems[] = {\n")
        for r in rows:
            f.write(f"    {{ 0x{r[0]:08X}u, 0x{r[1]:06X}u, {r[2]}, {r[3]}, {r[4]}, {r[5]}u }},\n")
        f.write("};\n\n} // namespace shades::data\n")
    print(f"wrote {out}: {len(rows)} parts, {len(names)} names, {len(sub_order)} subcategories")
    for u in unnamed:
        print("  unnamed subcategory:", *u)
    return 0


if __name__ == "__main__":
    sys.exit(main())
