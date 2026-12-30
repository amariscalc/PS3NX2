"""Central registry of firmware functions. NID = first LE32 of SHA1(name + suffix), as in RPCS3.
Generates include/hle_ids.inc (dispatch numbers), hle_table.inc (implemented functions with their
level) and hle_names.inc (names of functions PS3NX2 does not provide, for reports).
  gen_hle.py            regenerate       gen_hle.py --coverage   print docs/HLE.md"""
import hashlib
from pathlib import Path
SUFFIX = bytes.fromhex("6759659904250490566427499489741A")
def nid(name):
    return int.from_bytes(hashlib.sha1(name.encode() + SUFFIX).digest()[:4], "little")
def auto(names): return [(n,"H_"+n.strip("_").upper()) for n in names.split()]
# name -> dispatch symbol. "group@module": functions of a group that another module exports. H_ symbols are numbered here. Names bound to a number go straight to that LV2 call.
TABLE = {
"cellGcmSys": [("cellGcmAddressToOffset","GCM_TO_OFFSET"),("cellGcmIoOffsetToAddress","GCM_TO_ADDRESS"),
    ("cellGcmGetCurrentDisplayBufferId","GCM_CURRENT"),("_cellGcmInitBody","GCM_INIT"),("cellGcmGetConfiguration","GCM_CONFIG"),
    ("cellGcmSetDisplayBuffer","GCM_BUFFER"),("_cellGcmSetFlipCommand","GCM_FLIP"),("cellGcmSetFlip","GCM_FLIP"),
    ("cellGcmSetFlipMode","GCM_MODE"),("cellGcmGetFlipStatus","GCM_STATUS"),("cellGcmResetFlipStatus","GCM_RESET"),("cellGcmSetWaitFlip","GCM_WAIT")]
    + auto("""cellGcmSetPrepareFlip cellGcmGetControlRegister cellGcmGetLabelAddress cellGcmGetReportDataAddress cellGcmGetReportDataAddressLocation cellGcmGetReport cellGcmGetTimeStamp
    cellGcmSetFlipHandler cellGcmSetVBlankHandler cellGcmSetUserHandler cellGcmSetGraphicsHandler cellGcmGetVBlankCount cellGcmGetLastFlipTime cellGcmSetVBlankFrequency cellGcmSetFlipStatus
    cellGcmMapMainMemory cellGcmMapEaIoAddress cellGcmMapEaIoAddressWithFlags cellGcmUnmapIoAddress cellGcmUnmapEaIoAddress cellGcmGetMaxIoMapSize cellGcmGetOffsetTable
    cellGcmSetDefaultCommandBuffer cellGcmSetupContextData cellGcmGetTiledPitchSize cellGcmSetDebugOutputLevel
    cellGcmSetTile cellGcmSetTileInfo cellGcmBindTile cellGcmUnbindTile cellGcmSetZcull cellGcmBindZcull cellGcmUnbindZcull cellGcmSetInvalidateTile
    cellGcmInitDefaultFifoMode cellGcmSetDefaultFifoSize cellGcmTerminate cellGcmSetFlipImmediate cellGcmReserveIoMapSize cellGcmUnreserveIoMapSize cellGcmSortRemapEaIoAddress cellGcmGetDefaultCommandWordSize
    cellGcmGetDefaultSegmentWordSize cellGcmGetReportDataLocation cellGcmGetTimeStampLocation cellGcmGetNotifyDataAddress cellGcmGetCurrentField cellGcmSetUserCommand _cellGcmSetFlipCommandWithWaitLabel"""),
"cellAudio": [("cellAudioInit","AUDIO_INIT"),("cellAudioQuit","AUDIO_QUIT"),("cellAudioPortOpen","AUDIO_OPEN"),("cellAudioPortStart","AUDIO_START"),
    ("cellAudioPortStop","AUDIO_STOP"),("cellAudioPortClose","AUDIO_CLOSE"),("cellAudioAddData","AUDIO_ADD"),("cellAudioAdd2chData","AUDIO_ADD2"),("cellAudioAdd6chData","AUDIO_ADD6")]
    + auto("cellAudioGetPortConfig cellAudioGetPortTimestamp cellAudioGetPortBlockTag cellAudioSetPortLevel cellAudioCreateNotifyEventQueue cellAudioCreateNotifyEventQueueEx cellAudioSetNotifyEventQueue cellAudioSetNotifyEventQueueEx cellAudioRemoveNotifyEventQueue"),
"sys_io": [("cellPadInit","PAD_INIT"),("cellPadGetData","PAD_READ"),("cellPadEnd","PAD_END"),("cellPadGetInfo2","PAD_INFO2")]
    + auto("""cellPadGetInfo cellPadGetDataExtra cellPadClearBuf cellPadSetActDirect cellPadSetPortSetting cellPadGetCapabilityInfo cellPadInfoPressMode cellPadInfoSensorMode cellPadSetPressMode cellPadSetSensorMode
    cellKbInit cellKbGetInfo cellKbEnd cellMouseInit cellMouseGetInfo cellMouseEnd"""),
"sys_libc": [("memset","LIBC_SET"),("memcpy","LIBC_COPY"),("memmove","LIBC_MOVE"),("memcmp","LIBC_COMPARE")],
"sys_fs": [("cellFsOpen",801),("cellFsRead",802),("cellFsClose",804),("cellFsStat",808),("cellFsFstat",809),("cellFsLseek",818),
    ("cellFsOpendir",805),("cellFsReaddir",806),("cellFsClosedir",807),
    ("cellFsWrite",803),("cellFsMkdir",811),("cellFsRename",812),("cellFsRmdir",813),("cellFsUnlink",814),("cellFsFsync",820),("cellFsTruncate",831),("cellFsFtruncate",832)]
    + auto("cellFsGetFreeSize cellFsGetBlockSize cellFsReadWithOffset cellFsWriteWithOffset cellFsAioInit cellFsAioFinish cellFsAioRead cellFsAioWrite"),
"sysPrxForUser": [(n,"H_"+n.strip("_").upper()) for n in """sys_initialize_tls sys_process_is_stack sys_time_get_system_time
    sys_lwmutex_create sys_lwmutex_destroy sys_lwmutex_lock sys_lwmutex_trylock sys_lwmutex_unlock
    sys_lwcond_create sys_lwcond_destroy sys_lwcond_wait sys_lwcond_signal sys_lwcond_signal_all sys_lwcond_signal_to
    sys_ppu_thread_create sys_ppu_thread_get_id sys_ppu_thread_exit sys_ppu_thread_once
    sys_spinlock_initialize sys_spinlock_lock sys_spinlock_trylock sys_spinlock_unlock
    _sys_heap_create_heap _sys_heap_delete_heap _sys_heap_malloc _sys_heap_memalign _sys_heap_free _sys_malloc _sys_memalign _sys_free
    _sys_strlen _sys_strcpy _sys_strncpy _sys_strcat _sys_strncat _sys_strcmp _sys_strncmp _sys_strchr _sys_strrchr
    _sys_strncasecmp _sys_memchr _sys_tolower _sys_toupper
    _sys_printf _sys_sprintf _sys_snprintf _sys_vprintf _sys_vsprintf _sys_vsnprintf console_putc console_write
    sys_prx_load_module sys_prx_start_module sys_prx_stop_module sys_prx_unload_module
    sys_prx_get_module_id_by_name sys_prx_get_module_id_by_address sys_prx_get_my_module_id
    sys_mmapper_allocate_memory sys_mmapper_free_memory sys_mmapper_map_memory sys_mmapper_unmap_memory
    sys_spu_image_import sys_spu_image_close sys_raw_spu_load sys_raw_spu_image_load""".split()]
    + [("sys_process_exit",22),("_sys_memset","LIBC_SET"),("_sys_memcpy","LIBC_COPY"),("_sys_memmove","LIBC_MOVE"),("_sys_memcmp","LIBC_COMPARE")],
"cellSysmodule": [(n,"H_"+n.upper()) for n in "cellSysmoduleInitialize cellSysmoduleFinalize cellSysmoduleLoadModule cellSysmoduleUnloadModule cellSysmoduleIsLoaded".split()],
"cellSysutil": [(n,"H_"+n.upper()) for n in """cellSysutilRegisterCallback cellSysutilUnregisterCallback cellSysutilCheckCallback
    cellSysutilGetSystemParamInt cellVideoOutGetState cellVideoOutGetResolution cellVideoOutConfigure cellVideoOutGetResolutionAvailability
    cellVideoOutGetConfiguration cellVideoOutGetNumberOfDevice cellAudioOutGetNumberOfDevice cellAudioOutGetSoundAvailability cellAudioOutGetSoundAvailability2 cellAudioOutGetState cellAudioOutGetConfiguration cellAudioOutConfigure
    cellMsgDialogOpen2 cellMsgDialogClose cellMsgDialogAbort cellMsgDialogProgressBarSetMsg cellMsgDialogProgressBarInc cellMsgDialogProgressBarReset cellMsgDialogOpen cellMsgDialogOpenErrorCode""".split()],
"cellGame": auto("cellGameBootCheck cellGamePatchCheck cellGameDataCheck cellGameContentPermit cellGameGetParamInt cellGameGetParamString cellGameGetSizeKB"),
"cellSync": auto("""cellSyncMutexInitialize cellSyncMutexLock cellSyncMutexTryLock cellSyncMutexUnlock cellSyncBarrierInitialize cellSyncBarrierNotify cellSyncBarrierTryNotify cellSyncBarrierWait cellSyncBarrierTryWait
    cellSyncRwmInitialize cellSyncRwmRead cellSyncRwmTryRead cellSyncRwmWrite cellSyncRwmTryWrite
    cellSyncQueueInitialize cellSyncQueuePush cellSyncQueueTryPush cellSyncQueuePop cellSyncQueueTryPop cellSyncQueuePeek cellSyncQueueTryPeek cellSyncQueueSize cellSyncQueueClear"""),
"cellSaveData@cellSysutil": auto("cellSaveDataAutoSave cellSaveDataAutoSave2 cellSaveDataAutoLoad cellSaveDataAutoLoad2 cellSaveDataListAutoSave cellSaveDataListAutoLoad cellSaveDataFixedSave cellSaveDataFixedSave2 cellSaveDataFixedLoad cellSaveDataFixedLoad2"),
"cellPngDec": auto("cellPngDecCreate cellPngDecExtCreate cellPngDecOpen cellPngDecReadHeader cellPngDecSetParameter cellPngDecDecodeData cellPngDecClose cellPngDecDestroy"),
"cellJpgDec": auto("cellJpgDecCreate cellJpgDecExtCreate cellJpgDecOpen cellJpgDecReadHeader cellJpgDecSetParameter cellJpgDecDecodeData cellJpgDecClose cellJpgDecDestroy"),
"cellRtc": auto("""cellRtcGetCurrentTick cellRtcGetCurrentClock cellRtcGetCurrentClockLocalTime cellRtcGetTick cellRtcSetTick cellRtcCompareTick cellRtcConvertLocalTimeToUtc cellRtcConvertUtcToLocalTime
    cellRtcIsLeapYear cellRtcGetDaysInMonth cellRtcGetDayOfWeek cellRtcGetTime_t cellRtcSetTime_t
    cellRtcTickAddTicks cellRtcTickAddMicroseconds cellRtcTickAddSeconds cellRtcTickAddMinutes cellRtcTickAddHours cellRtcTickAddDays cellRtcTickAddWeeks"""),
"cellSpurs": auto("""_cellSpursAttributeInitialize cellSpursAttributeSetNamePrefix cellSpursAttributeSetSpuThreadGroupType cellSpursInitialize cellSpursInitializeWithAttribute cellSpursInitializeWithAttribute2 cellSpursFinalize
    cellSpursGetNumSpuThread cellSpursGetInfo cellSpursGetSpuThreadGroupId cellSpursGetSpuThreadId cellSpursSetMaxContention cellSpursSetPriorities cellSpursWakeUp cellSpursAttachLv2EventQueue cellSpursDetachLv2EventQueue
    cellSpursCreateTaskset _cellSpursTasksetAttributeInitialize cellSpursTasksetAttributeSetName cellSpursTasksetAttributeEnableClearLS cellSpursCreateTasksetWithAttribute cellSpursShutdownTaskset cellSpursJoinTaskset
    cellSpursCreateJobChain cellSpursCreateJobChainWithAttribute _cellSpursJobChainAttributeInitialize cellSpursJobChainAttributeSetName cellSpursJobChainAttributeSetHaltOnError
    cellSpursJobChainAttributeSetJobTypeMemoryCheck cellSpursKickJobChain cellSpursRunJobChain cellSpursShutdownJobChain cellSpursJoinJobChain cellSpursGetJobChainId cellSpursGetJobChainInfo
    cellSpursJobChainGetSpursAddress cellSpursJobChainGetError cellSpursJobSetMaxGrab cellSpursJobGuardInitialize cellSpursJobGuardNotify cellSpursJobGuardReset cellSpursAddUrgentCommand cellSpursAddUrgentCall
    cellSpursGetTasksetId cellSpursLookUpTasksetAddress cellSpursCreateTask _cellSpursSendSignal
    _cellSpursEventFlagInitialize cellSpursEventFlagAttachLv2EventQueue cellSpursEventFlagDetachLv2EventQueue cellSpursEventFlagSet cellSpursEventFlagClear cellSpursEventFlagWait cellSpursEventFlagTryWait
    cellSpursEventFlagGetDirection cellSpursEventFlagGetClearMode"""),
"mempool@sysPrxForUser": auto("sys_mempool_create sys_mempool_destroy sys_mempool_free_block sys_mempool_get_count sys_mempool_allocate_block sys_mempool_try_allocate_block"),
"cellL10n": auto("""UTF8stoUTF16s UTF8stoUTF32s UTF8stoUCS2s UTF16stoUTF8s UTF16stoUTF32s UTF16stoUCS2s UTF32stoUTF8s UTF32stoUTF16s UTF32stoUCS2s UCS2stoUTF8s UCS2stoUTF16s UCS2stoUTF32s
    UTF8toUTF16 UTF8toUTF32 UTF8toUCS2 UTF16toUTF8 UTF16toUTF32 UTF16toUCS2 UTF32toUTF8 UTF32toUTF16 UTF32toUCS2 UCS2toUTF8 UCS2toUTF16 UCS2toUTF32"""),
"cellUserInfo": auto("cellUserInfoGetStat cellUserInfoGetList"),
"bgm@cellSysutil": auto("""cellSysutilGetSystemParamString cellSysutilEnableBgmPlayback cellSysutilEnableBgmPlaybackEx cellSysutilDisableBgmPlayback cellSysutilDisableBgmPlaybackEx
    cellSysutilGetBgmPlaybackStatus cellSysutilGetBgmPlaybackStatus2 cellSysutilSetBgmPlaybackExtraParam"""),
"cellNetCtl": auto("cellNetCtlInit cellNetCtlTerm cellNetCtlGetState cellNetCtlGetInfo cellNetCtlAddHandler cellNetCtlDelHandler"),
"sys_net": auto("""accept bind connect getpeername getsockname getsockopt listen recv recvfrom send sendto setsockopt shutdown socket socketclose socketpoll socketselect
    inet_addr inet_aton inet_pton inet_ntop gethostbyname _sys_net_errno_loc _sys_net_h_errno_loc sys_net_initialize_network_ex sys_net_finalize_network sys_net_free_thread_context"""),
"cellAdec": auto("cellAdecQueryAttr cellAdecOpen cellAdecOpenEx cellAdecClose cellAdecStartSeq cellAdecEndSeq cellAdecDecodeAu cellAdecGetPcm cellAdecGetPcmItem"),
"libvdec": auto("cellVdecQueryAttr cellVdecQueryAttrEx cellVdecOpen cellVdecOpenEx cellVdecClose cellVdecStartSeq cellVdecEndSeq cellVdecDecodeAu cellVdecGetPicItem cellVdecGetPicture cellVdecSetFrameRate"),
"cellCamera": auto("""cellCameraInit cellCameraEnd cellCameraIsAttached cellCameraIsAvailable cellCameraIsOpen cellCameraIsStarted cellCameraSetNotifyEventQueue cellCameraRemoveNotifyEventQueue
    cellCameraSetNotifyEventQueue2 cellCameraRemoveNotifyEventQueue2 cellCameraGetType cellCameraOpenEx cellCameraGetBufferSize cellCameraGetDeviceGUID cellCameraClose cellCameraReset cellCameraStart cellCameraStop
    cellCameraRead cellCameraReadEx cellCameraReadComplete cellCameraGetAttribute cellCameraSetAttribute cellCameraGetBufferInfoEx"""),
"libgem": auto("""cellGemGetMemorySize cellGemInit cellGemEnd cellGemGetInfo cellGemUpdateStart cellGemUpdateFinish cellGemPrepareCamera cellGemEnableCameraPitchAngleCorrection cellGemTrackHues
    cellGemGetState cellGemReset cellGemCalibrate cellGemInvalidateCalibration cellGemGetInertialState cellGemGetImageState cellGemSetRumble cellGemGetRumble cellGemGetStatusFlags cellGemClearStatusFlags
    cellGemEnableMagnetometer cellGemFilterState cellGemForceRGB cellGemGetRGB cellGemGetTrackerHue cellGemGetAccelerometerPositionInDevice
    cellGemPrepareVideoConvert cellGemConvertVideoStart cellGemConvertVideoFinish cellGemGetCameraState cellGemGetAllTrackableHues cellGemHSVtoRGB"""),
"ports@sys_io": auto("cellKbRead cellKbClearBuf cellKbSetCodeType cellKbSetReadMode cellKbSetLEDStatus cellKbGetConfiguration cellMouseClearBuf cellMouseGetData cellMouseGetDataList cellMouseGetRawData"),
"cellOskDialog@cellSysutil": auto("""cellOskDialogLoadAsync cellOskDialogUnloadAsync cellOskDialogGetInputText cellOskDialogAbort cellOskDialogAddSupportLanguage cellOskDialogDisableDimmer
    cellOskDialogSetDeviceMask cellOskDialogSetInitialInputDevice cellOskDialogSetInitialKeyLayout cellOskDialogSetKeyLayoutOption cellOskDialogSetLayoutMode"""),
"sceNpTrophy": auto("""sceNpTrophyInit sceNpTrophyTerm sceNpTrophyCreateHandle sceNpTrophyDestroyHandle sceNpTrophyAbortHandle sceNpTrophyCreateContext sceNpTrophyDestroyContext sceNpTrophyRegisterContext
    sceNpTrophyGetRequiredDiskSpace sceNpTrophySetSoundLevel sceNpTrophyGetGameInfo sceNpTrophyUnlockTrophy sceNpTrophyGetTrophyUnlockState sceNpTrophyGetTrophyInfo sceNpTrophyGetGameProgress
    sceNpTrophyGetGameIcon sceNpTrophyGetTrophyIcon"""),
"sceNp": auto("""sceNpInit sceNpTerm sceNpManagerRegisterCallback sceNpManagerUnregisterCallback sceNpManagerGetStatus sceNpManagerGetNetworkTime sceNpManagerGetOnlineId sceNpManagerGetNpId
    sceNpManagerGetOnlineName sceNpManagerGetAvatarUrl sceNpManagerGetMyLanguages sceNpManagerGetAccountRegion sceNpManagerGetAccountAge sceNpManagerGetContentRatingFlag
    sceNpManagerGetChatRestrictionFlag sceNpBasicRegisterHandler sceNpBasicRegisterContextSensitiveHandler sceNpBasicUnregisterHandler sceNpBasicGetEvent sceNpBasicGetFriendListEntryCount"""),
"sceNp2": auto("sceNp2Init sceNp2Term"),
"cellSysutilAvconfExt": auto("""cellVideoOutGetGamma cellVideoOutSetGamma cellVideoOutGetScreenSize cellAudioInGetAvailableDeviceInfo cellAudioOutGetAvailableDeviceInfo
    cellAudioInGetDeviceInfo cellAudioInRegisterDevice cellAudioInUnregisterDevice cellAudioInSetDeviceMode"""),
}
# Entries that existed before the generator. They pin the algorithm and the names.
KNOWN = {0x21ac3697,0x2a6fba9c,0x93806525,0x15bae46b,0xe315a0b2,0xa53d12ae,0xdc09357e,0x4ae8d215,0x72a577ce,0xb2e761d4,0x983fb9aa,
    0x0b168f92,0xca5ac370,0xcd7bc431,0x89be28f2,0x5b1e2c73,0x4129fe2d,0xdab029aa,0x9e4b1db8,0x832df17e,0xa703a51d,0x1cf98800,0x8b72cda1,0x4d9b75d5,
    0x5909e3c4,0x831d70a5,0x5b162b7f,0xc3e14cbe,0x718bf5f8,0x4d5ff8e2,0x2cb51f0d,0x7de6dced,0xef3efa34,0xa397d042}
# Functions whose behaviour covers only part of the original. Everything else in TABLE is complete.
PARTIAL = {
    "cellSpursInitialize":"tasksets only: no kernel image, handler threads or trace","cellSpursInitializeWithAttribute":"tasksets only: no kernel image, handler threads or trace","cellSpursInitializeWithAttribute2":"16 workloads instead of 32",
    "cellSpursWakeUp":"instances never sleep","cellSpursGetSpuThreadId":"identifiers are not LV2 threads","cellSpursGetSpuThreadGroupId":"identifier is not an LV2 group","cellSpursAttributeSetSpuThreadGroupType":"recorded only",
    "cellSpursAttributeSetNamePrefix":"recorded only","cellSpursTasksetAttributeSetName":"recorded only","cellSpursAttachLv2EventQueue":"no priority over other ports",

**{n:"blocks go straight to the output, one port at a time" for n in ("cellAudioAddData","cellAudioAdd2chData","cellAudioAdd6chData")},
**{n:"disc titles only, no installed data or patches" for n in ("cellGameBootCheck","cellGamePatchCheck","cellGameDataCheck","cellGameContentPermit","cellGameGetSizeKB")},
**{n:"the console always reports offline" for n in ("cellNetCtlGetState","cellNetCtlGetInfo","cellNetCtlAddHandler","cellNetCtlDelHandler")},
**{n:"progress is accepted but not drawn" for n in ("cellMsgDialogProgressBarSetMsg","cellMsgDialogProgressBarInc","cellMsgDialogProgressBarReset")},
**{n:"one user, named PS3NX2" for n in ("cellUserInfoGetStat","cellUserInfoGetList","cellSysutilGetSystemParamString")},
**{n:"no music player runs behind the title" for n in "cellSysutilEnableBgmPlayback cellSysutilEnableBgmPlaybackEx cellSysutilDisableBgmPlayback cellSysutilDisableBgmPlaybackEx cellSysutilGetBgmPlaybackStatus cellSysutilGetBgmPlaybackStatus2 cellSysutilSetBgmPlaybackExtraParam".split()},
**{n:"devices are reported as absent" for n in ("cellKbGetInfo","cellMouseGetInfo")},
**{n:"answers as an empty port" for n in "cellCameraInit cellCameraGetType cellCameraOpenEx cellCameraGetBufferSize cellCameraGetDeviceGUID cellCameraClose cellCameraReset cellCameraStart cellCameraStop cellCameraRead cellCameraReadEx cellCameraReadComplete cellCameraGetAttribute cellCameraSetAttribute cellCameraGetBufferInfoEx cellCameraIsAttached cellCameraIsAvailable cellCameraIsOpen cellCameraIsStarted cellCameraSetNotifyEventQueue cellCameraRemoveNotifyEventQueue cellCameraSetNotifyEventQueue2 cellCameraRemoveNotifyEventQueue2 cellGemInit cellGemGetInfo cellGemUpdateStart cellGemUpdateFinish cellGemPrepareCamera cellGemEnableCameraPitchAngleCorrection cellGemTrackHues cellGemGetState cellGemReset cellGemCalibrate cellGemInvalidateCalibration cellGemGetInertialState cellGemGetImageState cellGemSetRumble cellGemGetRumble cellGemGetStatusFlags cellGemClearStatusFlags cellGemEnableMagnetometer cellGemFilterState cellGemForceRGB cellGemGetRGB cellGemGetTrackerHue cellGemGetAccelerometerPositionInDevice cellGemPrepareVideoConvert cellGemConvertVideoStart cellGemConvertVideoFinish cellGemGetCameraState cellGemGetAllTrackableHues cellKbRead cellKbClearBuf cellKbSetCodeType cellKbSetReadMode cellKbSetLEDStatus cellKbGetConfiguration cellMouseClearBuf cellMouseGetData cellMouseGetDataList cellMouseGetRawData cellAudioInGetDeviceInfo cellAudioInRegisterDevice cellAudioInUnregisterDevice cellAudioInSetDeviceMode cellAudioInGetAvailableDeviceInfo cellAudioOutGetAvailableDeviceInfo".split()},
**{n:"keyboard of the host, its look is not configurable" for n in "cellOskDialogLoadAsync cellOskDialogAddSupportLanguage cellOskDialogDisableDimmer cellOskDialogSetDeviceMask cellOskDialogSetInitialInputDevice cellOskDialogSetInitialKeyLayout cellOskDialogSetKeyLayoutOption cellOskDialogSetLayoutMode".split()},
"sceNpTrophyRegisterContext":"returns before the progress events, which follow through cellSysutilCheckCallback","sceNpTrophyUnlockTrophy":"no notice on the screen","sceNpTrophySetSoundLevel":"there is no sound to set",
**{n:"answers as a console without a network account" for n in "sceNpManagerRegisterCallback sceNpManagerUnregisterCallback sceNpManagerGetStatus sceNpManagerGetNetworkTime sceNpManagerGetOnlineId sceNpManagerGetNpId sceNpManagerGetOnlineName sceNpManagerGetAvatarUrl sceNpManagerGetMyLanguages sceNpManagerGetAccountRegion sceNpManagerGetAccountAge sceNpManagerGetContentRatingFlag sceNpManagerGetChatRestrictionFlag sceNpBasicRegisterHandler sceNpBasicRegisterContextSensitiveHandler sceNpBasicGetEvent sceNpBasicGetFriendListEntryCount".split()},
"cellVideoOutSetGamma":"kept, not applied to the picture","gethostbyname":"names are looked up synchronously","cellMsgDialogOpen":"text and buttons, answered by the host","cellMsgDialogOpenErrorCode":"the code without the console's explanation",
"socket":"no P2P sockets","cellAdecStartSeq":"no CELP, WMA, DTS, TrueHD or MPEG layer 2","cellAdecOpenEx":"SPURS settings are not used","cellVdecOpen":"H.264 and MPEG-2","cellVdecOpenEx":"SPURS settings are not used","cellVdecDecodeAu":"no picture skipping modes","sys_net_initialize_network_ex":"memory parameters are not used",
"cellPngDecOpen":"allocation callbacks are not called","cellJpgDecOpen":"allocation callbacks are not called","cellPngDecSetParameter":"8 bits per channel","cellJpgDecSetParameter":"no reduced decoding",
"cellSpursJobGuardInitialize":"requestSpuCount is recorded only","cellSpursJobSetMaxGrab":"jobs are taken one at a time","cellSpursCreateJobChain":"host job manager with its own local store layout, no label commands","cellSpursCreateJobChainWithAttribute":"host job manager with its own local store layout, no label commands",
**{n:"files are stored without the console's encryption, no error dialogs" for n in "cellSaveDataAutoSave cellSaveDataAutoSave2 cellSaveDataAutoLoad cellSaveDataAutoLoad2 cellSaveDataListAutoSave cellSaveDataListAutoLoad cellSaveDataFixedSave cellSaveDataFixedSave2 cellSaveDataFixedLoad cellSaveDataFixedLoad2".split()},
"cellMsgDialogOpen2":"text and buttons, answered by the host","cellAudioOutConfigure":"stereo or downmix to stereo","cellFsGetFreeSize":"reports a fixed amount","cellFsAioRead":"transfers happen when their turn comes, without a host thread","cellFsAioWrite":"transfers happen when their turn comes, without a host thread","cellFsAioInit":"one queue for all mount points","cellFsAioFinish":"does not wait",
**{n:"tiled and compressed layouts are not modelled, memory stays linear" for n in "cellGcmSetTile cellGcmSetTileInfo cellGcmBindTile cellGcmUnbindTile cellGcmSetInvalidateTile".split()},
**{n:"depth culling hints have no effect" for n in "cellGcmSetZcull cellGcmBindZcull cellGcmUnbindZcull".split()},
"cellGcmSetGraphicsHandler":"stored, graphics exceptions stop the title instead","cellGcmSetVBlankFrequency":"stays at 59.94 Hz",
"cellGcmInitDefaultFifoMode":"the default command buffer is always drained as a whole","cellGcmSetDefaultFifoSize":"the default command buffer is always drained as a whole","cellGcmGetCurrentField":"progressive output only",
"cellGcmSetWaitFlip":"flips are already ordered with the commands",
"cellGcmSetFlipMode":"flips always follow the vertical blank","cellVideoOutConfigure":"only the primary output",
"sys_ppu_thread_create":"interrupt threads are refused","_sys_heap_create_heap":"all heaps share one arena","_sys_heap_delete_heap":"blocks stay allocated",
"sys_prx_load_module":"decrypted modules only","cellSysmoduleLoadModule":"host modules are marked as loaded",
}
# Present in titles but impossible to provide faithfully here.
INCOMPATIBLE = {"sceNpDrmIsAvailable":"DRM","sceNpDrmIsAvailable2":"DRM","sys_isolated_spu_create":"isolated SPU"}
def names():
    out={}
    for line in (Path(__file__).parent/"hle_names.txt").read_text().splitlines():
        if line and line[0]!="#":
            module,_,rest=line.partition(":"); out[module]=rest.split()
    return out
def coverage():
    known=names(); rows=[]
    print("# Firmware module coverage\n\nGenerated by `python3 tools/gen_hle.py --coverage`. *Complete* functions implement the documented behaviour,")
    print("*partial* ones cover the listed subset. A call to anything else stops the title and names the function.\n")
    print("| Module | Complete | Partial | Known functions |\n|---|---:|---:|---:|")
    for module,items in TABLE.items():
        part=[n for n,_ in items if n in PARTIAL]
        print(f"| {module.split('@')[0]} | {len(items)-len(part)} | {len(part)} | {max(len(set(known.get(module.split('@')[0],[]))|{n for n,_ in items}),len(items))} |")
    print("\n## Partial functions\n")
    for module,items in TABLE.items():
        for n,_ in items:
            if n in PARTIAL: print(f"- `{n}` ({module}): {PARTIAL[n]}")
    print("\n## Implemented functions\n")
    for module,items in TABLE.items(): print(f"- **{module}**: "+", ".join(f"`{n}`" for n,_ in items))
if __name__ == "__main__":
    import sys
    produced = {nid(n) for rows in TABLE.values() for n,_ in rows}
    missing = KNOWN - produced
    assert not missing, [hex(x) for x in missing]
    unknown = set(PARTIAL)-{n for rows in TABLE.values() for n,_ in rows}
    assert not unknown, unknown
    if "--coverage" in sys.argv: coverage(); raise SystemExit
    include = Path(__file__).resolve().parent.parent / "include"
    head = ["// SPDX-License-Identifier: MIT","// Generated by tools/gen_hle.py. Do not edit."]
    out,ids,seen = list(head),list(head),{}
    for module,rows in TABLE.items():
        first=len(seen)
        for name,call in rows:
            if isinstance(call,str) and call.startswith("H_") and call not in seen:
                seen[call]=len(seen); ids.append(f"{call}={hex(0x7040+seen[call])},")
            level="HLE_PARTIAL" if name in PARTIAL else "HLE_COMPLETE"
            out.append(f'HLE("{module.split("@")[-1]}",0x{nid(name):08x},{call},"{name}",{level})')
        if len(seen)>first: tag=module.split("@")[0].upper(); ids.append(f"H_FIRST_{tag}={hex(0x7040+first)},H_LAST_{tag}={hex(0x7040+len(seen)-1)},")
    assert len(seen)<0x3c0
    (include/"hle_table.inc").write_text("\n".join(out) + "\n")
    (include/"hle_ids.inc").write_text("\n".join(ids) + "\n")
    extra,total = list(head),0
    for module,items in names().items():
        have={n for rows in TABLE.values() for n,_ in rows}
        rows=[n for n in items if n not in have]
        if not rows: continue
        extra.append(f'MODULE("{module}")')
        for n in rows: extra.append(f'NAME(0x{nid(n):08x},"{n}",{"HLE_INCOMPATIBLE" if n in INCOMPATIBLE else "HLE_MISSING"})'); total+=1
    (include/"hle_names.inc").write_text("\n".join(extra) + "\n")
    print(len(out)-2, "functions,", total, "known names without an implementation")
