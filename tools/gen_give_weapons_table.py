import json,sys,collections
D=sys.argv[1]; OUT=sys.argv[2]
I=json.load(open(D+'/items.json',encoding='utf-8'))['items']
wi=[it for it in I if it.get('category')=='weapon' and it.get('displayName')!='Unarmed']
CATS=["Pistols & Revolvers","SMGs","Shotguns","Rifles","Sniper Rifles","Machine Guns","Launchers & Special","Throwables","Melee","Tools & Sports"]
AMMO={'Pistol':0x743D4F54,'Revolver':0x64356159,'SMG':0x6C7D23B8,'Shotgun':0x90083D3B,'Assault Rifle':0x0D05319F,
 'Tactical Rifle':0x7BCB8955,'Sniper Rifle':0x4C98087B,'Small Game Rifle':0x0FBFDA6F,'Machine Gun':0x6AA1343F}
THROW={'Frag Grenade':0x2144350E,'Flash Grenade':0x9AAA64AC,'Molotov':0x5633F9D5,'Sticky Bomb':0xF84B15C2}
MELEE={'Aluminum Bat','Baseball Bat','Baton','Brass Knuckles','Claw Hammer','Cleaver','Club Hammer','Crowbar','Golf Club','Machete','Mallet','Pipe','Pipe Wrench','Pool Cue','Shovel','Sledgehammer','Spade','Tennis Racket','Torque Wrench','Wrench'}
def classify(it):
    n=it['displayName']; c=it.get('weaponClass'); st=it.get('subtype') or ''
    if c in('Pistol','Revolver'): return 0,AMMO[c]
    if c=='SMG': return 1,AMMO[c]
    if c=='Shotgun': return 2,AMMO[c]
    if c in('Assault Rifle','Tactical Rifle','Small Game Rifle'): return 3,AMMO[c]
    if c=='Sniper Rifle': return 4,AMMO[c]
    if c=='Machine Gun': return 5,AMMO[c]
    if c=='Launcher':
        s=(st+' '+n).lower()
        a=0x96A68870 if 'rpg' in s or 'rocket' in s or 'h-at' in s else (0x67E45803 if 'homing' in s else 0x57BD498F)
        return 6,a
    if n=='Arras Flasher': return 6,0x171F0CF9
    if n=='Coil Shocker': return 6,0x7EE6CAA1
    if n=='Arras Bullhead': return 6,0x785B097B
    if n in THROW: return 7,THROW[n]
    if n=='Pistol': return 0,AMMO['Pistol']
    if n=='Shotgun': return 2,AMMO['Shotgun']
    if n=='Assault Rifle': return 3,AMMO['Assault Rifle']
    if st=='Knife' or n in MELEE or n=='Switchblade': return 8,0
    return 9,0
rows=[]
for it in wi:
    cat,ammo=classify(it)
    rows.append([int(it['id'],16),it['displayName'],it.get('subtype'),cat,ammo,it.get('weaponClass')])
# disambiguate duplicate names
cnt=collections.Counter(r[1] for r in rows)
seen=collections.Counter()
for r in rows:
    if cnt[r[1]]>1:
        seen[r[1]]+=1
        subs=[q[2] for q in rows if q[1]==r[1]]
        if all(x and x!=r[1] for x in subs) and len(set(subs))==len(subs): r[1]=f"{r[1]} ({r[2]})"
        else: r[1]=f"{r[1]} #{seen[r[1]]}"
    if r[1] in('Assault Rifle','Pistol','Shotgun'): r[1]+=' (generic)'
for r in rows:
    pass
rows.sort(key=lambda r:(r[3],r[1].lower()))
def esc(s): return s.replace('\\','\\\\').replace('"','\\"').replace('\u00d7','x')
with open(OUT,'w',encoding='utf-8',newline='\n') as f:
    f.write('#pragma once\n// GENERATED 2026-12-10 from rage.tools items.json (build xboxsx-930), category "weapon" (Unarmed left out).\n')
    f.write('// The hash is the store ITEM hash: GET_CURRENT_PED_WEAPON reports these (0x298D4E30 = Duke 556 in ShadesSession.log),\n')
    f.write('// HAS_PED_GOT_WEAPON / SET_CURRENT_PED_WEAPON take them, and the inventory add request reads them at +0x64.\n')
    f.write('// ammo = the ammo ITEM given with it (items.json category "ammo"), 0 = none (melee, tools, balls).\n')
    f.write('#include <cstdint>\n\nnamespace shades::data {\n\n')
    f.write('inline constexpr const char* kGiveWeaponCategoryNames[] = {\n')
    for c in CATS: f.write(f'    "{c}",\n')
    f.write('};\ninline constexpr int kGiveWeaponCategoryCount = %d;\n\n' % len(CATS))
    f.write('struct GiveWeaponEntry { uint32_t item; const char* name; uint8_t category; uint32_t ammo; };\n\n')
    f.write('inline constexpr GiveWeaponEntry kGiveWeapons[] = {\n')
    for r in rows:
        f.write(f'    {{ 0x{r[0]:08X}u, "{esc(r[1])}", {r[3]}, 0x{r[4]:08X}u }},\n')
    f.write('};\ninline constexpr int kGiveWeaponCount = static_cast<int>(sizeof(kGiveWeapons) / sizeof(kGiveWeapons[0]));\n\n')
    am=[it for it in I if it.get('category')=='ammo']
    f.write('// Every ammo item in the game data (25), for "Max Ammo".\n')
    f.write('inline constexpr uint32_t kGiveAmmoItems[] = {\n')
    for a in am: f.write(f'    0x{int(a["id"],16):08X}u,   // {esc(a.get("displayName") or a.get("name") or "")}\n')
    f.write('};\ninline constexpr int kGiveAmmoItemCount = static_cast<int>(sizeof(kGiveAmmoItems) / sizeof(kGiveAmmoItems[0]));\n\n} // namespace shades::data\n')
print(len(rows)); print(collections.Counter(r[3] for r in rows))
for r in rows: print(r[3],r[1],hex(r[0]),hex(r[4]))
