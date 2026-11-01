#---------------------------------------------------------------------------------
# Death Forest -- Nintendo Switch wrapper (32-bit / AArch32, Unity 6 Mono)
#
# Ships NO game code and NO game assets: the game's own APK (the player's copy,
# any file name) is read at run time, and its libraries are unpacked from it on
# the first launch.
#
# The build is the android32 runtime's (runtime/runtime.mk: devkitARM + libnx32
# + mesa32 from portlibs32/); ./build.sh runs it in the toolchain container.
# Output: deathforest_nx.nsp, which the launcher NRO carries (launcher/).
#---------------------------------------------------------------------------------
TARGET               := deathforest_nx
PORT_NPDM_PROGRAM_ID := 0x0100000000001DF0
include runtime/runtime.mk
