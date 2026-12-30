# The trophies of Sly 1, 2 and 3 (docs/TROPHIES.md): the sets that come with SafeHouse (assets/trophies), embedded, and
# for a game the module that gives them (ape-common/trophies/sly_trophies.h). Object libraries of their own, whose
# objects join the target: the same on every platform, and nothing of their include folders reaches the game.
include_guard(GLOBAL)
set_property(GLOBAL PROPERTY CANE_TROPHIES_ROOT "${CMAKE_CURRENT_LIST_DIR}/..")

function(cane_trophy_objects target kind sources files symbols header)
 get_property(root GLOBAL PROPERTY CANE_TROPHIES_ROOT)
 set(library cane_trophy_${kind}_${target})
 set(out "${CMAKE_BINARY_DIR}/generated/${library}")
 file(MAKE_DIRECTORY "${out}")
 add_custom_command(OUTPUT "${out}/${header}"
  COMMAND ${CMAKE_COMMAND} "-DFILES=${files}" "-DSYMBOLS=${symbols}" -DOUTPUT=${out}/${header} -P ${root}/cmake/embed-files.cmake
  DEPENDS ${files} "${root}/cmake/embed-files.cmake" VERBATIM)
 add_library(${library} OBJECT ${sources} "${out}/${header}")
 if(NOT TARGET cane_shadownet)
  include("${root}/cmake/shadownet.cmake")
 endif()
 target_link_libraries(${library} PRIVATE cane_shadownet)
 target_include_directories(${library} PRIVATE "${out}" "${root}/ape-common/trophies" "${root}" "${root}/Libraries/include")
 set_target_properties(${library} PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
 if(COMMAND cane_switch_game)
  target_link_libraries(${library} PRIVATE cane_switch)
  target_compile_options(${library} PRIVATE ${cane_switch_options})
 endif()
 target_sources(${target} PRIVATE $<TARGET_OBJECTS:${library}>)
endfunction()

# cane_trophy_sets(TARGET sly1 [sly2 sly3]): cane::trophies::SetOf for these games
function(cane_trophy_sets target)
 get_property(root GLOBAL PROPERTY CANE_TROPHIES_ROOT)
 set(files "")
 set(symbols "")
 foreach(game ${ARGN})
  list(APPEND files "${root}/assets/trophies/${game}.json" "${root}/assets/trophies/${game}.png")
  list(APPEND symbols cane_trophies_${game}_json cane_trophies_${game}_png)
 endforeach()
 cane_trophy_objects(${target} sets "${root}/ape-common/trophies/sly_sets.cpp" "${files}" "${symbols}" trophy_sets.h)
 foreach(game ${ARGN})
  string(TOUPPER ${game} name)
  target_compile_definitions(cane_trophy_sets_${target} PRIVATE CANE_HAVE_${name}=1)
 endforeach()
endfunction()

# cane_trophies(TARGET GAME...): the sets and the module; the game's own code sees CANE_TROPHIES
function(cane_trophies target)
 cane_trophy_sets(${target} ${ARGN})
 get_property(root GLOBAL PROPERTY CANE_TROPHIES_ROOT)
 set(sources trophies.cpp trophy_text.cpp trophy_page.cpp sly_trophies.cpp sly_page.cpp sly_paint.cpp)
 list(TRANSFORM sources PREPEND "${root}/ape-common/trophies/")
 cane_trophy_objects(${target} module "${sources}"
  "${root}/assets/trophies/names-latin.ttf;${root}/assets/trophies/names-cjk.otf"
  "cane_trophies_names_latin;cane_trophies_names_cjk" trophy_fonts.h)
 target_compile_definitions(${target} PRIVATE CANE_TROPHIES=1)
 target_link_libraries(${target} PRIVATE cane_shadownet)
endfunction()
