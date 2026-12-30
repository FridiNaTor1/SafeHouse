# Static, self-contained gadget attachments in builds without the map editor or guest host.
# Compile into the game's own target so the Switch partial link keeps these symbols private.
function(cane_sly3_gadget_model target root)
  set(reader "${root}/editor/core/model.cpp")
  set(attachment "${root}/Sly3-Release/gadget_attachment.cpp")
  target_sources(${target} PRIVATE "${reader}")
  set_property(SOURCE "${reader}" "${attachment}" APPEND PROPERTY COMPILE_DEFINITIONS CANE_GADGET_GLB_ONLY=1)
  set_property(SOURCE "${reader}" APPEND PROPERTY INCLUDE_DIRECTORIES "${root}/Libraries/cgltf")
  set_property(SOURCE "${attachment}" APPEND PROPERTY INCLUDE_DIRECTORIES "${root}/editor")
endfunction()
