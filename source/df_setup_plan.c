/* df_setup_plan.c -- Death Forest's part of the first launch: the setup plan
 * for the runtime's dcr_setup.c.
 *
 * The APK stays as it is: Unity reads assets/bin/Data from it directly, and
 * data.unity3d, the one big file, is stored there already.
 *
 * The bar, in permille of the whole first launch:
 *     0- 900  the libraries unpacked (by bytes)
 *   900- 980  the Java class list
 *        1000 the game starts
 *
 * .setup keys, which must not change (or every player unpacks again once):
 * the library names and classes.txt. MIT.
 */
#include "dcr_setup.h"

static const char *const k_libs[] = {
    "libmain.so",        "libunity.so",           "libmonobdwgc-2.0.so",
    "libmono-native.so", "libMonoPosixHelper.so", "lib_burst_generated.so",
};

const RtSetupPlan port_setup_plan = {
    .libs = k_libs,
    .nlibs = sizeof k_libs / sizeof k_libs[0],
    .libs_p0 = 0,
    .libs_p1 = 900,
    .classes_p0 = 900,
    .classes_p1 = 980,
};
