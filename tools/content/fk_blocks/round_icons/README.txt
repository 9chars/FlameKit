FlameKit round shape icons (owner 2026-11-29 18:42: curved wall quarter (half taken out 19:25), flat quarter/half circle walls, round
column, round floor (the pillar taken out 18:54), hollow quarter sphere (18:59; the sphere and half sphere taken out 19:18), (octagon tower wall 19:02-20:26, taken out), round half arch (20:34; the square half arch taken out 21:08), cone roof and barrel vault quarters (20:45), curved stair quarter (20:48); the Extra row 21:19: corner wall (2m, 4m, 8m; the diagonal wall and chimney taken out 21:40), room (21:44; the T and cross walls 21:44-21:58), tunnel and frame (22:05); "make sure to put the flame icon next to them").
shapes.py: the shapes' cells (the same rules as custom_blocks.cpp round_cells); render.py draws each kind (8 m) in the
game's icon colours and adds the FlameKit mark -> round_<kind>.png (straight alpha); preview.png.
Then: python3 ../icons/bc7_encode.py round_N.png round_N.bc7 256 (premultiplies) -> block_icons.h kBig10..27Icon256.
(2026-11-30 08:49) round_14/15: the 4m and 8m Rectangles (the terrain Cube 1m made long; the 1M row); 09:39 round_16: the thin column (the Extras row);
09:59 round_17: the thin rectangle (0.5 m x 4 m; drawn at the 4m Rectangle's scale, a separate step, not render.py). Running render.py
redraws round_11 closed: put the cut-away round_11.png back from git afterwards.
check_premul.png: the encoded icons decoded and drawn premultiplied over the owner's background.
The hollow cube's icon (round_11.png) is drawn with a quarter of its top cut away so it reads as hollow (see the 22:07 step in the history); render.py draws it closed.
