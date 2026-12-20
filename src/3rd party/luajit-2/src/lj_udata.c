/*
** Userdata handling.
** Copyright (C) 2005-2015 Mike Pall. See Copyright Notice in luajit.h
*/

#define lj_udata_c
#define LUA_CORE

#include "lj_obj.h"
#include "lj_gc.h"
#include "lj_udata.h"

/* kt (Anomaly/GAMMA/Monolith, #762): who makes the userdata - every kt_lj_udata_every-th one calls the engine's hook
** with the lua_State (it reads the calling Lua line by lua_getstack/lua_getinfo, which do not allocate); 0 - off.
** kt_lj_udata_total counts them all. The atomic phase walks every userdata (lj_gc_separateudata), 450 thousand in
** GAMMA (08.12): ~100 ms. */
void (*kt_lj_udata_hook)(lua_State *L) = NULL;
unsigned int kt_lj_udata_every = 0;
unsigned long long kt_lj_udata_total = 0;
static unsigned int kt_lj_udata_n = 0;

GCudata *lj_udata_new(lua_State *L, MSize sz, GCtab *env)
{
  GCudata *ud = lj_mem_newt(L, sizeof(GCudata) + sz, GCudata);
  global_State *g = G(L);
  newwhite(g, ud);  /* Not finalized. */
  ud->gct = ~LJ_TUDATA;
  ud->udtype = UDTYPE_USERDATA;
  ud->len = sz;
  /* NOBARRIER: The GCudata is new (marked white). */
  setgcrefnull(ud->metatable);
  setgcref(ud->env, obj2gco(env));
  /* Chain to userdata list (after main thread). */
  setgcrefr(ud->nextgc, mainthread(g)->nextgc);
  setgcref(mainthread(g)->nextgc, obj2gco(ud));
  kt_lj_udata_total++;
  if (kt_lj_udata_every && ++kt_lj_udata_n >= kt_lj_udata_every) {
    kt_lj_udata_n = 0;
    if (kt_lj_udata_hook) kt_lj_udata_hook(L);
  }
  return ud;
}

void LJ_FASTCALL lj_udata_free(global_State *g, GCudata *ud)
{
  lj_mem_free(g, ud, sizeudata(ud));
}

