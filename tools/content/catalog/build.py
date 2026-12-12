# The complete catalog of placeable objects (owner 2026-12-12 08:09): every Prop_ item + the other placeable decorations,
# numbered by category then name; pictures on 10 x 10 sprite sheets (160 px a cell).
import json, re, base64, io
from PIL import Image
names = []
for f in ('/mnt/user-data/outputs/jukebox/all_objects_index.txt', '/mnt/user-data/outputs/jukebox/more_objects_index.txt'):
    for l in open(f):
        p = l.split()
        if len(p) >= 4: names.append(p[3])
names += [l.strip() for l in open('/tmp/ic5x/extra_objects2.txt') if l.strip()]
names = sorted(set(re.sub(r'\.\d+\.[0-9a-f]+\.bin$', '', n) for n in names))
thumbs = json.load(open('thumbs.json'))
CATS = [  # first match wins
    ('Seasonal', r'WinterSeason|Halloween|Christmas|CNY|Easter|Season'),
    ('Crafting & production', r'Craftingstation|Production|Workbench|Furnace|Anvil|Loom|Oven|Kiln|Smelter|Forge|Athanor|Alchemy|Grinder|Spinning|Churn|Station|Component'),
    ('Lighting', r'Illumination|Lantern|Candle|Torch|Lamp|Light|Chandelier|Brazier|Glow|FireBowl|Fire_Bowl|Firepit|Campfire'),
    ('Plants & flowers', r'Flower|Plant|Pot_|Bush|Tree|Hedge|Bonsai|Garden'),
    ('Seating & beds', r'Chair|Bench|Stool|Sofa|Bed|Throne|Couch|Seat|Matress|Mattress|Hammock'),
    ('Tables & desks', r'Table|Desk|Counter'),
    ('Storage & cabinets', r'Storage|Chest|Box|Barrel|Crate|Container|Cupboard|Shelf|Cabinet|Sideboard|Wardrobe|Dresser|Rack|Basket|Sack'),
    ('Doors, fences & building', r'Door|Window|Stair|Floor|Fence|Gate|Ladder|Support|Pillar|Beam|Roof|Wall_|Railing|Arch|Divider|Platform|Bridge|Scaffold'),
    ('Wall decor & art', r'Painting|Tapestry|Banner|Wallhang|Trophy|Mosaic|Wallpaper|Carpet|Rug|Picture|Frame|Mirror|Curtain|Flag|Map'),
    ('Collections & showcases', r'Collection|Showcase'),
    ('Ancients', r'Ancient|T7_'),
    ('Vases, books & tableware', r'Vase|Book|Cup|Bowl|Jug|Platter|Plate|Vat|Clay|Bottle|Pot\b|Kettle|Food'),
    ('Statues, totems & tombs', r'Statue|Totem|Coffin|Tomb|Bust|Emblem|Sculpture|Relief|Skull|Bones'),
    ('Bathroom & barber', r'Bathroom|Barber|hairstyle|wig|Bath|Toilet|Sink|Tub'),
    ('Resource piles & clutter', r'Ressource|Resource|Scrap|Pile|Clutter|Fognest|Log|Plank'),
    ('Farm & animals', r'Animal|Feeder|Farm|Coop|Hive|Bee'),
]
def cat(n):
    for c, rx in CATS:
        if re.search(rx, n, re.I): return c
    return 'Other decorations'
def nice(n):
    s = re.sub(r'^_+', '', n)
    s = re.sub(r'^(Z_)?(Props?_)(Decoration_|Collection_|Production_|Storage_|Building_|NPC_|Component_|Furniture_)?', '', s)
    s = re.sub(r'(^|_)T\d+(_|$)', r'\1', s)
    s = s.replace('_', ' ').strip()
    s = re.sub(r'([a-z])([A-Z])', r'\1 \2', s)
    return re.sub(r'\s+', ' ', s)
order = sorted(names, key=lambda n: ([c for c, _ in CATS] + ['Other decorations']).index(cat(n)) * 10000 + 0 if False else (cat(n), nice(n).lower(), n))
catorder = [c for c, _ in CATS] + ['Other decorations']
order = sorted(names, key=lambda n: (catorder.index(cat(n)), nice(n).lower(), n))
C, P = 10, 160
items = []
sheets = {}
for i, n in enumerate(order):
    s, k = divmod(i, C * C)
    if n in thumbs:
        im = Image.open(io.BytesIO(base64.b64decode(thumbs[n]))).convert('RGB').resize((P, P), Image.LANCZOS)
        sheets.setdefault(s, Image.new('RGB', (C * P, C * P), (52, 55, 68))).paste(im, ((k % C) * P, (k // C) * P))
    else:
        sheets.setdefault(s, Image.new('RGB', (C * P, C * P), (52, 55, 68)))
    items.append([i + 1, nice(n), n, catorder.index(cat(n)), 1 if n in thumbs else 0])
for s, im in sheets.items(): im.save('s%02d.webp' % s, 'WEBP', quality=80, method=4)
with open('items.json', 'w') as f:
    f.write('{"cats":' + json.dumps(catorder) + ',"items":[\n' + ',\n'.join(json.dumps(x) for x in items) + '\n]}\n')
from collections import Counter
print(len(items), 'objects,', len(sheets), 'sheets'); print(Counter(catorder[x[3]] for x in items))
print([x for x in items if not x[4]])
