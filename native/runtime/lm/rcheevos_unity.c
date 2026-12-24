/* rcheevos' server API (externals/rcheevos: RetroAchievements' own library, MIT) in one unit, for lm/retroach.cpp: the
   requests to retroachievements.org and the reading of its replies. Only that layer: the runtime that evaluates a set's
   conditions against a console's memory is not used (polterscreen earns its achievements itself, lm/achievements.cpp),
   save the two helpers its leaderboard replies are read with. (PrimeRecomp's runtime/rcheevos_unity.c) */
#include "../../../externals/rcheevos/src/api/rc_api_common.c"
#include "../../../externals/rcheevos/src/api/rc_api_runtime.c"
#include "../../../externals/rcheevos/src/api/rc_api_user.c"
#include "../../../externals/rcheevos/src/runtime/rc_format.c"
#include "../../../externals/rcheevos/src/runtime/rc_typed_value.c"
#include "../../../externals/rcheevos/src/util/md5.c"
#include "../../../externals/rcheevos/src/util/rc_compat.c"
#include "../../../externals/rcheevos/src/util/rc_util.c"
