/* (2026-12-02, EMF replacement phase 2) Lua 5.4.9 inside flamekit_native.dll: one file that compiles Lua's library
 * (third_party/lua-5.4.9, the official lua/lua tag v5.4.9 = the version in EMF's lua.dll; MIT, see its LICENSE.txt).
 * FlameKit's own Lua host (fk_lua_host.cpp) runs FlameKit's Lua on it instead of EMF's lua.dll.
 * Compiled as C++ (14:45): a Lua error is then a C++ exception (Lua's luaconf: LUAI_THROW = throw), so every C++ object
 * in the host's functions is destroyed properly when a script error passes through them. As C, errors were longjmps,
 * and MSVC's /EHsc ran a destructor of a string not yet made (the crash in l_emits, lua_host_test 14:40). Lua's headers
 * are included as C++ everywhere (no extern "C"). */
#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif

/* File names are UTF-8 (EMF's lua.md: "File names are UTF-8 text (as emf.dir is), so folders and files with letters
 * such as æ, ø or å work in io.open, require, loadfile and os.remove"). Windows' fopen reads them in the ANSI code page,
 * so Lua's file calls go through these (io.open, io.lines, loadfile, dofile, os.remove, os.rename; the host's own
 * reads use fklua_fopen too). Without windows.h: its macros would meet Lua's source. */
#if defined(_WIN32)
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
extern "C" __declspec(dllimport) int __stdcall MultiByteToWideChar(unsigned int cp, unsigned long flags, const char* s, int n,
                                                                   wchar_t* out, int size);
static wchar_t* fklua_widen(const char* s) {
    int n;
    wchar_t* w;
    if (!s) return NULL;
    n = MultiByteToWideChar(65001 /* CP_UTF8 */, 8 /* MB_ERR_INVALID_CHARS */, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    w = (wchar_t*)malloc((size_t)n * sizeof(wchar_t));
    if (w && MultiByteToWideChar(65001, 8, s, -1, w, n) != n) { free(w); w = NULL; }
    return w;
}
extern "C" FILE* fklua_fopen(const char* name, const char* mode) {
    wchar_t* wn = fklua_widen(name);
    wchar_t* wm = fklua_widen(mode);
    FILE* f = (wn && wm) ? _wfopen(wn, wm) : NULL;
    free(wn);
    free(wm);
    return f;
}
static FILE* fklua_freopen(const char* name, const char* mode, FILE* old) {
    wchar_t* wn = fklua_widen(name);
    wchar_t* wm = fklua_widen(mode);
    FILE* f = (wn && wm) ? _wfreopen(wn, wm, old) : NULL;
    free(wn);
    free(wm);
    return f;
}
static int fklua_remove(const char* name) {
    wchar_t* wn = fklua_widen(name);
    int r = wn ? _wremove(wn) : -1;
    free(wn);
    return r;
}
static int fklua_rename(const char* from, const char* to) {
    wchar_t* wf = fklua_widen(from);
    wchar_t* wt = fklua_widen(to);
    int r = (wf && wt) ? _wrename(wf, wt) : -1;
    free(wf);
    free(wt);
    return r;
}
#define fopen fklua_fopen
#define freopen fklua_freopen
#define remove fklua_remove
#define rename fklua_rename
#endif

// Every Lua error is shown to the host as it is raised (fklua_note_throw, fk_lua_host.cpp): the errors a script's own
// pcall catches never reach the host otherwise, and the first of each kind is logged once (what a feature silently
// failed at). Lua's C++ default, with that call in front.
struct lua_State;
void fklua_note_throw(lua_State* L, int status, bool inner);
// inner: a protected call inside another one catches it (a script's pcall); the host's own outermost call reports its
// errors itself
#define LUAI_THROW(L, c) (fklua_note_throw(L, (c)->status, (c)->previous != NULL), throw(c))
#define LUAI_TRY(L, c, a) \
    try { a } catch (...) { if ((c)->status == 0) (c)->status = -1; }
#define luai_jmpbuf int

#include "../third_party/lua-5.4.9/lapi.c"
#include "../third_party/lua-5.4.9/lcode.c"
#include "../third_party/lua-5.4.9/lctype.c"
#include "../third_party/lua-5.4.9/ldebug.c"
#include "../third_party/lua-5.4.9/ldo.c"
#include "../third_party/lua-5.4.9/ldump.c"
#include "../third_party/lua-5.4.9/lfunc.c"
#include "../third_party/lua-5.4.9/lgc.c"
#include "../third_party/lua-5.4.9/llex.c"
#include "../third_party/lua-5.4.9/lmem.c"
#include "../third_party/lua-5.4.9/lobject.c"
#include "../third_party/lua-5.4.9/lopcodes.c"
#include "../third_party/lua-5.4.9/lparser.c"
#include "../third_party/lua-5.4.9/lstate.c"
#include "../third_party/lua-5.4.9/lstring.c"
#include "../third_party/lua-5.4.9/ltable.c"
#include "../third_party/lua-5.4.9/ltm.c"
#include "../third_party/lua-5.4.9/lundump.c"
#include "../third_party/lua-5.4.9/lvm.c"
#include "../third_party/lua-5.4.9/lzio.c"

#include "../third_party/lua-5.4.9/lauxlib.c"
#include "../third_party/lua-5.4.9/lbaselib.c"
#include "../third_party/lua-5.4.9/lcorolib.c"
#include "../third_party/lua-5.4.9/ldblib.c"
#include "../third_party/lua-5.4.9/liolib.c"
#include "../third_party/lua-5.4.9/lmathlib.c"
#include "../third_party/lua-5.4.9/loadlib.c"
#include "../third_party/lua-5.4.9/loslib.c"
#include "../third_party/lua-5.4.9/lstrlib.c"
#include "../third_party/lua-5.4.9/ltablib.c"
#include "../third_party/lua-5.4.9/lutf8lib.c"
#include "../third_party/lua-5.4.9/linit.c"

#if !defined(_WIN32)
extern "C" FILE* fklua_fopen(const char* name, const char* mode) { return fopen(name, mode); }
#endif

#if defined(_MSC_VER)
#pragma warning(pop)
#endif
