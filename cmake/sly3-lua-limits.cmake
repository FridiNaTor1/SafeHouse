# Sly 3 script packages run Lua with an instruction budget, which the pattern matcher of Lua's string library does not
# use up: a short pattern can run for hours inside one call. Write a copy of lstrlib.c that charges the budget
# (sly3_lua_charge, Sly3-Release/modlua_sandbox.cpp).
function(sly3_lua_insert_after anchor code)
  string(FIND "${text}" "${anchor}" first)
  string(FIND "${text}" "${anchor}" last REVERSE)
  if(first EQUAL -1 OR NOT first EQUAL last)
    message(FATAL_ERROR "Sly 3: cannot add the pattern limits to this Lua version: ${anchor}")
  endif()
  string(REPLACE "${anchor}" "${anchor}${code}" text "${text}")
  set(text "${text}" PARENT_SCOPE)
endfunction()

function(sly3_lua_limit_patterns source output)
  file(READ "${source}" text)
  sly3_lua_insert_after("#include \"lualib.h\"\n" "\nvoid sly3_lua_charge (lua_State *L, size_t work);\n")
  # The set at p is read once per tested character.
  sly3_lua_insert_after("static int singlematch (MatchState *ms, const char *s, const char *p,
                        const char *ep) {\n" "  sly3_lua_charge(ms->L, (size_t)(ep - p));\n")
  sly3_lua_insert_after("ep = classend(ms, p);  /* points to what is next */\n"
    "            sly3_lua_charge(ms->L, (size_t)(ep - p));\n")
  sly3_lua_insert_after("static const char *match (MatchState *ms, const char *s, const char *p) {\n"
    "  sly3_lua_charge(ms->L, 1);\n")
  sly3_lua_insert_after("    while (++s < ms->src_end) {\n" "      sly3_lua_charge(ms->L, 1);\n")
  sly3_lua_insert_after("  len = ms->capture[l].len;\n" "  sly3_lua_charge(ms->L, len / 16 + 1);\n")
  sly3_lua_insert_after("    /* do a plain search */\n"
    "    sly3_lua_charge(L, (ls - init) / 256 * (lp / 16 + 1));\n")
  set(old "")
  if(EXISTS "${output}")
    file(READ "${output}" old)
  endif()
  if(NOT "${old}" STREQUAL "${text}")
    file(WRITE "${output}" "${text}")
  endif()
endfunction()
