// KERN UI: the STEP control map's binding table compiled into kern-ui, so the SHIFT overlay
// (shift_map.cpp) reads the very table the surface thread runs and cannot drift from it (08 §9).
// Including the source keeps the build unchanged (no generator step, no Makefile rule); the table
// is constexpr data with no engine dependencies. Owner of the table: surface agent; do not edit here.
#include "personalities/step/bindings.cpp"
// check_bindings() (in the table's file) asks the Force protocol which controls the panel can send.
#include "surface/force_protocol.cpp"
