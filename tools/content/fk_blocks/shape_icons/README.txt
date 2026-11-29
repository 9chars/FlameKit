FlameKit ground shape icons (owner 2026-11-29 12:10 "we definitely need the FlameKit mark on the icons").
source/: the game's ground shape icons (UiTexture with the shape item's GUID, 256x256 BC7, premultiplied), decoded.
emblem.py: the load screen's bolt-and-flame emblem (logo4.py nut_emblem, no glow) as a transparent PNG; emblem_solid.png: its centre made solid.
compose.py: the mark (96 px) in the lower right of each icon -> marked/*_fk.png (straight alpha).
Then: python3 ../icons/bc7_encode.py marked/X_fk.png X_fk.bc7 256 (premultiplies) -> block_icons.h kShape*Icon256.
