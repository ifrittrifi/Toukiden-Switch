/* hle_np.c — NP/PSN mode offline (konsol belum masuk PSN). Mencakup semua import sceNp* eboot.
   Perilaku, struktur, dan kode error mengacu pada Vita3K (GPL-2.0) commit 3220343:
   modules/SceNpManager, SceNpTrophy, SceCommonDialog, np/common.h, np/state.h.
   Aturan:
   - inisialisasi/terminasi sukses;
   - operasi online mengembalikan error, sehingga game tidak membaca parameter keluaran yang tidak diisi;
   - trofi diterima tetapi tidak disimpan. */
#include "recomp_funcs.h"
#include "hle_util.h"
#include <stdio.h>
#include <stdlib.h>

#define NP_ERR_ALREADY_INIT     0x80550001u
#define NP_ERR_NOT_INIT         0x80550002u
#define NP_ERR_INVALID_ARG      0x80550003u
#define NP_ERR_OFFLINE          0x80550506u  /* SCE_NP_MANAGER_ERROR_INVALID_STATE; dipakai port ini untuk semua operasi online (kode asli per library belum diverifikasi) */
#define NP_STATE_SIGNED_OUT     1u
#define TROPHY_ERR_UNKNOWN      0x80551600u
#define TROPHY_ERR_ALREADY_INIT 0x80551602u
#define TROPHY_ERR_NOT_INIT     0x80551601u
#define TROPHY_ERR_INVALID_ARG  0x80551604u
#define DLG_ERR_BUSY            0x80020401u
#define DLG_ERR_NOT_SUPPORTED   0x80020405u
#define DLG_ERR_NOT_FINISHED    0x80020410u
#define DLG_ERR_NOT_IN_USE      0x80020411u

#define RET(v) do { c->r[0] = (uint32_t)(v); return; } while (0)

static void np_offline(CPU *c, const char *name) {
    static int trace = -1;
    if (trace < 0) trace = getenv("SENRAN_TRACE_NP") != NULL;
    if (trace) fprintf(stderr, "[np] %s -> offline\n", name);
    c->r[0] = strncmp(name, "sceNpTrophy", 11) ? NP_ERR_OFFLINE : TROPHY_ERR_UNKNOWN;
}

/* ---- NpManager ---- */
static int np_inited;
static uint32_t state_cb, state_cb_data;

void hlen_sceNpInit(CPU *c) { if (np_inited) RET(NP_ERR_ALREADY_INIT); np_inited = 1; RET(0); }
void hlen_sceNpTerm(CPU *c) { np_inited = 0; state_cb = state_cb_data = 0; RET(0); }
void hlen_sceNpRegisterServiceStateCallback(CPU *c) { state_cb = c->r[0]; state_cb_data = c->r[1]; RET(0); }
void hlen_sceNpUnregisterServiceStateCallback(CPU *c) { state_cb = state_cb_data = 0; RET(0); }
void hlen_sceNpCheckCallback(CPU *c) {
    if (state_cb) { const uint32_t a[3] = { NP_STATE_SIGNED_OUT, 0, state_cb_data }; rt_call_guest(state_cb, a, 3, 0); }
    RET(0);
}
void hlen_sceNpGetServiceState(CPU *c) { if (!c->r[0]) RET(NP_ERR_INVALID_ARG); ST32(c->r[0], NP_STATE_SIGNED_OUT); RET(0); }
/* SceNpId 0x24 byte: handle 0x14, opt 0x8 (platformType di +0x18), isIdValid di +0x1C. Sama seperti Vita3K: ID lokal tetap ada saat signed out. */
void hlen_sceNpManagerGetNpId(CPU *c) {
    uint32_t p = c->r[0]; if (!p) RET(NP_ERR_INVALID_ARG);
    const char *u = getenv("SENRAN_USER"); if (!u) u = "Player";
    memset(MEM + p, 0, 0x24);
    size_t n = strlen(u); if (n > 16) n = 16;
    memcpy(MEM + p, u, n);
    memcpy(MEM + p + 0x18, "psp2", 4);
    MEM[p + 0x1C] = 1;
    RET(0);
}
void hlen_sceNpManagerGetChatRestrictionFlag(CPU *c) { if (!c->r[0]) RET(NP_ERR_INVALID_ARG); ST32(c->r[0], 0); RET(0); }
void hlen_sceNpManagerGetContentRatingFlag(CPU *c) { if (!c->r[0] || !c->r[1]) RET(NP_ERR_INVALID_ARG); ST32(c->r[0], 0); ST32(c->r[1], 21); RET(0); }
void hlen_sceNpCmpNpId(CPU *c) { RET(memcmp(MEM + c->r[0], MEM + c->r[1], 0x14) ? NP_ERR_INVALID_ARG : 0); }

/* ---- NpTrophy (tanpa penyimpanan) ---- */
static int trophy_inited;
#define NEED_TROPHY() do { if (!trophy_inited) RET(TROPHY_ERR_NOT_INIT); } while (0)
void hlen_sceNpTrophyInit(CPU *c) { if (trophy_inited) RET(TROPHY_ERR_ALREADY_INIT); trophy_inited = 1; RET(0); }
void hlen_sceNpTrophyTerm(CPU *c) { NEED_TROPHY(); trophy_inited = 0; RET(0); }
void hlen_sceNpTrophyCreateContext(CPU *c) { NEED_TROPHY(); if (!c->r[0]) RET(TROPHY_ERR_INVALID_ARG); ST32(c->r[0], 1); RET(0); }
void hlen_sceNpTrophyDestroyContext(CPU *c) { NEED_TROPHY(); RET(0); }
void hlen_sceNpTrophyCreateHandle(CPU *c) { NEED_TROPHY(); if (!c->r[0]) RET(TROPHY_ERR_INVALID_ARG); ST32(c->r[0], 1); RET(0); }
void hlen_sceNpTrophyDestroyHandle(CPU *c) { NEED_TROPHY(); RET(0); }
void hlen_sceNpTrophyUnlockTrophy(CPU *c) {   /* (context, handle, trophyId, platinumId*) */
    NEED_TROPHY(); if (c->r[2] >= 128) RET(TROPHY_ERR_INVALID_ARG);
    if (c->r[3]) ST32(c->r[3], 0xFFFFFFFFu);   /* SCE_NP_TROPHY_INVALID_TROPHY_ID */
    RET(0);
}
void hlen_sceNpTrophyGetTrophyUnlockState(CPU *c) {   /* (context, handle, flags[4]*, count*) */
    NEED_TROPHY(); if (!c->r[2] || !c->r[3]) RET(TROPHY_ERR_INVALID_ARG);
    memset(MEM + c->r[2], 0, 16); ST32(c->r[3], 0); RET(0);
}

/* ---- dialog NP (bagian dari SceCommonDialog) ---- */
/* setup trofi: langsung selesai dengan hasil OK. Status: 0 NONE, 2 FINISHED. */
static uint32_t trophy_dlg;
void hlen_sceNpTrophySetupDialogInit(CPU *c) { if (trophy_dlg) RET(DLG_ERR_BUSY); trophy_dlg = 2; RET(0); }
void hlen_sceNpTrophySetupDialogGetStatus(CPU *c) { RET(trophy_dlg); }
void hlen_sceNpTrophySetupDialogAbort(CPU *c) { if (!trophy_dlg) RET(DLG_ERR_NOT_IN_USE); RET(0); }
void hlen_sceNpTrophySetupDialogGetResult(CPU *c) {   /* result: int32 + reserved[128] */
    if (trophy_dlg != 2) RET(DLG_ERR_NOT_FINISHED);
    memset(MEM + c->r[0], 0, 132); RET(0);
}
void hlen_sceNpTrophySetupDialogTerm(CPU *c) { if (!trophy_dlg) RET(DLG_ERR_NOT_IN_USE); trophy_dlg = 0; RET(0); }
/* pesan PSN dan Facebook: tidak tersedia */
void hlen_sceNpMessageDialogGetStatus(CPU *c) { RET(0); }
void hlen_sceNpMessageDialogAbort(CPU *c) { RET(DLG_ERR_NOT_IN_USE); }
void hlen_sceNpMessageDialogTerm(CPU *c) { RET(DLG_ERR_NOT_IN_USE); }
void hlen_sceNpMessageDialogGetResult(CPU *c) { RET(DLG_ERR_NOT_IN_USE); }
void hlen_sceNpSnsFacebookDialogInit(CPU *c) { RET(DLG_ERR_NOT_SUPPORTED); }
void hlen_sceNpSnsFacebookDialogGetStatus(CPU *c) { RET(0); }
void hlen_sceNpSnsFacebookDialogGetResultLongToken(CPU *c) { RET(DLG_ERR_NOT_IN_USE); }
void hlen_sceNpSnsFacebookDialogTerm(CPU *c) { RET(DLG_ERR_NOT_IN_USE); }

/* ---- init/term/callback: sukses ---- */
#define NP_OK(n) void hlen_##n(CPU *c) { c->r[0] = 0; }
NP_OK(sceNpMatching2Term)
NP_OK(sceNpMatching2Init)
NP_OK(sceNpBasicCheckCallback)
NP_OK(sceNpBasicTerm)
NP_OK(sceNpBasicInit)
NP_OK(sceNpAuthInit)
NP_OK(sceNpAuthTerm)
NP_OK(sceNpWordFilterInit)
NP_OK(sceNpLookupTerm)
NP_OK(sceNpBandwidthTestShutdown)
NP_OK(sceNpWordFilterTerm)
NP_OK(sceNpLookupInit)
NP_OK(sceNpScoreInit)
NP_OK(sceNpScoreTerm)
NP_OK(sceNpCommerce2Term)
NP_OK(sceNpCommerce2Init)
NP_OK(sceNpMessageInit)
NP_OK(sceNpMessageTerm)
NP_OK(sceNpTusTerm)
NP_OK(sceNpTusInit)
NP_OK(sceNpSnsFacebookInit)
NP_OK(sceNpSnsFacebookTerm)
NP_OK(sceNpWebApiTerminate)
NP_OK(sceNpWebApiInitialize)
NP_OK(sceNpWebApiCheckCallback)
NP_OK(sceNpBasicRegisterHandler)
NP_OK(sceNpBasicUnregisterHandler)
NP_OK(sceNpBasicRecordPlaySessionLog)
NP_OK(sceNpSetPlatformType)

/* ---- operasi online: error offline ---- */
#define NP_OFF(n) void hlen_##n(CPU *c) { np_offline(c, #n); }
NP_OFF(sceNpManagerGetCachedParam)
NP_OFF(sceNpManagerGetAccountRegion)
NP_OFF(sceNpMatching2RegisterSignalingCallback)
NP_OFF(sceNpMatching2SignalingGetConnectionInfo)
NP_OFF(sceNpMatching2GetRoomMemberDataInternal)
NP_OFF(sceNpMatching2JoinRoom)
NP_OFF(sceNpMatching2DestroyContext)
NP_OFF(sceNpMatching2ContextStop)
NP_OFF(sceNpMatching2GetRoomDataExternalList)
NP_OFF(sceNpMatching2GetServerLocal)
NP_OFF(sceNpMatching2GetUserInfoList)
NP_OFF(sceNpMatching2SendRoomMessage)
NP_OFF(sceNpMatching2CreateJoinRoom)
NP_OFF(sceNpMatching2SetRoomDataExternal)
NP_OFF(sceNpMatching2SetRoomDataInternal)
NP_OFF(sceNpMatching2KickoutRoomMember)
NP_OFF(sceNpMatching2CreateContext)
NP_OFF(sceNpMatching2ContextStart)
NP_OFF(sceNpMatching2GetWorldInfoList)
NP_OFF(sceNpMatching2GetRoomDataInternal)
NP_OFF(sceNpMatching2LeaveRoom)
NP_OFF(sceNpMatching2SetRoomMemberDataInternal)
NP_OFF(sceNpMatching2SearchRoom)
NP_OFF(sceNpMatching2SendRoomChatMessage)
NP_OFF(sceNpMatching2SetUserInfo)
NP_OFF(sceNpMatching2SetDefaultRequestOptParam)
NP_OFF(sceNpMatching2RegisterRoomEventCallback)
NP_OFF(sceNpMatching2RegisterContextCallback)
NP_OFF(sceNpMatching2RegisterRoomMessageCallback)
NP_OFF(sceNpBasicGetPlaySessionLog)
NP_OFF(sceNpBasicSendInGameDataMessage)
NP_OFF(sceNpBasicGetPlaySessionLogSize)
NP_OFF(sceNpAuthDestroyRequest)
NP_OFF(sceNpAuthGetEntitlementIdList)
NP_OFF(sceNpAuthGetTicket)
NP_OFF(sceNpAuthGetTicketParam)
NP_OFF(sceNpAuthCreateStartRequest)
NP_OFF(sceNpAuthGetEntitlementById)
NP_OFF(sceNpBandwidthTestInitStart)
NP_OFF(sceNpWordFilterCreateTitleCtx)
NP_OFF(sceNpWordFilterSanitizeComment)
NP_OFF(sceNpBandwidthTestAbort)
NP_OFF(sceNpWordFilterAbortRequest)
NP_OFF(sceNpWordFilterSanitizeCommentAsync)
NP_OFF(sceNpWordFilterDeleteRequest)
NP_OFF(sceNpWordFilterCreateRequest)
NP_OFF(sceNpWordFilterSetTimeout)
NP_OFF(sceNpWordFilterCensorComment)
NP_OFF(sceNpWordFilterDeleteTitleCtx)
NP_OFF(sceNpWordFilterPollAsync)
NP_OFF(sceNpBandwidthTestGetStatus)
NP_OFF(sceNpWordFilterCensorCommentAsync)
NP_OFF(sceNpScoreGetBoardInfo)
NP_OFF(sceNpScoreRecordScoreAsync)
NP_OFF(sceNpScoreRecordScore)
NP_OFF(sceNpScoreGetRankingByRange)
NP_OFF(sceNpScoreGetRankingByNpIdAsync)
NP_OFF(sceNpScoreGetFriendsRanking)
NP_OFF(sceNpScoreCreateTitleCtx)
NP_OFF(sceNpScoreGetFriendsRankingAsync)
NP_OFF(sceNpScorePollAsync)
NP_OFF(sceNpScoreAbortRequest)
NP_OFF(sceNpScoreGetRankingByNpId)
NP_OFF(sceNpScoreGetRankingByRangeAsync)
NP_OFF(sceNpScoreCreateRequest)
NP_OFF(sceNpScoreDeleteTitleCtx)
NP_OFF(sceNpScoreDeleteRequest)
NP_OFF(sceNpCommerce2GetGameProductInfoFromContentInfo)
NP_OFF(sceNpCommerce2InitGetProductInfoResult)
NP_OFF(sceNpCommerce2CreateCtx)
NP_OFF(sceNpCommerce2GetContentRatingDescriptor)
NP_OFF(sceNpCommerce2GetProductInfoGetResult)
NP_OFF(sceNpCommerce2GetGameSkuInfoFromGameProductInfo)
NP_OFF(sceNpCommerce2InitGetCategoryContentsResult)
NP_OFF(sceNpCommerce2GetCategoryInfoFromContentInfo)
NP_OFF(sceNpCommerce2GetCategoryContentsCreateReq)
NP_OFF(sceNpCommerce2DestroyCtx)
NP_OFF(sceNpCommerce2GetCategoryContentsStart)
NP_OFF(sceNpCommerce2GetContentRatingInfoFromGameProductInfo)
NP_OFF(sceNpCommerce2GetPrice)
NP_OFF(sceNpCommerce2DestroyGetCategoryContentsResult)
NP_OFF(sceNpCommerce2GetGameProductInfo)
NP_OFF(sceNpCommerce2DestroyReq)
NP_OFF(sceNpCommerce2DestroyGetProductInfoResult)
NP_OFF(sceNpCommerce2CreateSessionGetResult)
NP_OFF(sceNpCommerce2GetProductInfoCreateReq)
NP_OFF(sceNpCommerce2GetCategoryInfo)
NP_OFF(sceNpCommerce2CreateSessionStart)
NP_OFF(sceNpCommerce2GetCategoryContentsGetResult)
NP_OFF(sceNpCommerce2GetProductInfoStart)
NP_OFF(sceNpCommerce2GetContentInfo)
NP_OFF(sceNpCommerce2GetSessionInfo)
NP_OFF(sceNpCommerce2CreateSessionCreateReq)
NP_OFF(sceNpTrophyGetGroupInfo)
NP_OFF(sceNpTrophyGetGroupIcon)
NP_OFF(sceNpTrophyGetTrophyIcon)
NP_OFF(sceNpTrophyGetTrophyInfo)
NP_OFF(sceNpTrophyGetGameInfo)
NP_OFF(sceNpTrophyGetGameIcon)
NP_OFF(sceNpMessageSyncMessage)
NP_OFF(sceNpMessageGetAttachedData)
NP_OFF(sceNpMessageSetAttachedDataUsedFlag)
NP_OFF(sceNpTusAddAndGetVariableAsync)
NP_OFF(sceNpTusAbortRequest)
NP_OFF(sceNpTusSetMultiSlotVariableVUserAsync)
NP_OFF(sceNpTusSetData)
NP_OFF(sceNpTusAddAndGetVariable)
NP_OFF(sceNpTusGetMultiSlotVariable)
NP_OFF(sceNpTusSetDataVUser)
NP_OFF(sceNpTusChangeModeForOtherSaveDataOwners)
NP_OFF(sceNpTusGetData)
NP_OFF(sceNpTusCreateRequest)
NP_OFF(sceNpTusSetMultiSlotVariableVUser)
NP_OFF(sceNpTusSetDataAsync)
NP_OFF(sceNpTusSetMultiSlotVariable)
NP_OFF(sceNpTusDeleteRequest)
NP_OFF(sceNpTusPollAsync)
NP_OFF(sceNpTusWaitAsync)
NP_OFF(sceNpTusGetDataVUser)
NP_OFF(sceNpTusDeleteTitleCtx)
NP_OFF(sceNpTssGetData)
NP_OFF(sceNpTusCreateTitleCtx)
NP_OFF(sceNpTusGetMultiSlotVariableVUser)
NP_OFF(sceNpSnsFacebookCreateRequest)
NP_OFF(sceNpSnsFacebookGetLongAccessToken)
NP_OFF(sceNpSnsFacebookDeleteRequest)
NP_OFF(sceNpWebApiUnregisterServicePushEventCallback)
NP_OFF(sceNpWebApiCreatePushEventFilter)
NP_OFF(sceNpWebApiCreateServicePushEventFilter)
NP_OFF(sceNpWebApiCreateHandle)
NP_OFF(sceNpWebApiSendRequest)
NP_OFF(sceNpWebApiDeleteRequest)
NP_OFF(sceNpWebApiDeletePushEventFilter)
NP_OFF(sceNpWebApiGetHttpStatusCode)
NP_OFF(sceNpWebApiCreateRequest)
NP_OFF(sceNpWebApiUtilityParseNpId)
NP_OFF(sceNpWebApiGetHttpResponseHeaderValue)
NP_OFF(sceNpWebApiReadData)
NP_OFF(sceNpWebApiUnregisterPushEventCallback)
NP_OFF(sceNpWebApiGetHttpResponseHeaderValueLength)
NP_OFF(sceNpWebApiRegisterPushEventCallback)
NP_OFF(sceNpWebApiAbortRequest)
NP_OFF(sceNpWebApiRegisterServicePushEventCallback)
