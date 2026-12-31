/* Hooks the decomp's portable branches call for extras of the PC port: mods,
 * extra menu rows, languages, rule changes. This port has none of those, so
 * each answers whatever makes its caller do exactly what the original program
 * does. The value was chosen by reading each caller; the reason is beside it. */
#include "../os/xd_internal.h"

int PortXD_IsXG(void) { return 0; }                              /* not the XG fan game */
u16 PortXD_BaseSpecies(u16 id) { return id; }                    /* no extra forms */
s32 PortXD_GetLanguage(void) { return 2; }                       /* pokecoloMain sets 2 on the USA disc */
const char* PortXD_GetLanguageCode(void) { return ""; }          /* plain table names, no suffix */
s32 PortXD_FloorLanguage(s32 save) { return save; }              /* the language stored in the save */
const char* PortXD_FsysGroupName(u32 id, const char* name) { return (void)id, name; }
int PortXD_MsgIsHeroSide(void* p, int hero) { return (void)p, hero; }
int PortXD_ExpAllOn(void) { return 0; }
u32 PortXD_ExpAllBench(u32 base, int met) {
    (void)base, (void)met;
    xd_fatal("PortXD_ExpAllBench is only called when PortXD_ExpAllOn says yes");
}
int PortXD_StatusBlockedByAbility(void* p, u8 effect) { return (void)p, (void)effect, 0; }
void PortXD_TokuseiCheckTurnExtra(void* p, u16 ability) { (void)p, (void)ability; }
int PortXD_HyperModeAppliesTo(void* p) { return (void)p, -1; }   /* negative: use the game's own check */
u16 PortXD_DamageDefenderTokusei(void* a, void* d, u16 ability) { return (void)a, (void)d, ability; }
int PortXD_TargetCursorOtherSide(void* user) { return (void)user, 0; }
int PortXD_MemoAisyouRow(s32 sprite, u16* type) { return (void)sprite, (void)type, 0; }
s32 PortXD_PcMenuExtraRow(void) { return 0; }                    /* 0 is "no row" */
s32 PortXD_PcMenuExtraSelected(s32 msg) { return (void)msg, 0; }
s32 PortXD_VsMenuExtraSelected(void) { return 0; }
/* Script functions from 0x100 up exist only in mods. */
s32 PortXD_ScriptGlobalExt(int function, void* args, void* result) {
    (void)args, (void)result;
    xd_fatal("A script called function %d, which the original game does not have", function);
}
