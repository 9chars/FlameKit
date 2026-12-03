# Kept from claude_scratch (2026-12-03)

The owner's `claude_scratch` folder (2 GB of old research: HANDOFF and source snapshots, old DLL builds, texture and
icon intermediates, copies of game build 1287369's exe and data, test saves) went to `_to_delete` on 2026-12-03
(owner 12:40 "throw it to _to_delete if theres nothing of value left in those"). Everything in it was either in git
(every version of FlameKit's sources and HANDOFF) or can be made again from the game's files, except these small
tools, which are kept here:

- `../gamedata/make_place_names.py`: makes `flamekit/core/place_names.lua` (English names of map places) from the
  game's texts and the server's map_places_server.txt.
- `skills/`: the game's skill tree (SkillTreeResource) as a TSV (`skills_list.py`; it execs a `kfc_copy.py` reader that
  was not kept: use `tools/gamedata/kfc.py`), `tree.py`, `imp2.py`, and the last output `skill_tree.tsv` (build 1287369).
- `tex/`: `extract.py` copies byte ranges out of the game's enshrouded_NNN.dat files (`want*.txt`: "<file> <offset>
  <size>" lines used for textures, icons and texts).
- `chunk_store/`: two one-off readers that compared fk_chunk_store_server.bin with the client's (map chunk memory).
