The game's lists that stop the game when full (2026-12-03, owner 14:12 "yes" to the audit; enshrouded.exe 1313305 at
/mnt/user-data/uploads/Enshrouded/enshrouded.exe, scripts expect it there; capstone + unicorn).
  xref.py      call/jmp/lea targets in .text -> xref.pkl
  classify.py  every function holding the "No allocator set" stop (via .pdata, pdata.py): room, allocator place -> ginfo.pkl
  link2.py     wrappers (leaf functions that tail-jump into a grow function) and the places that set lists up -> ginfo2.pkl
  emu.py/emu_run2.py  runs every grow function in unicorn three ways (full list, no allocator, "may fail" flag 1 / flag 0 /
               with an allocator) -> emu_res2.pkl; lists_1313305.txt is the result
