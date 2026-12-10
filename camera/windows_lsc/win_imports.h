static void unsupported_0(void) {unsupported("ObfDereferenceObject");}
static void unsupported_1(void) {unsupported("MmFreePagesFromMdl");}
static void unsupported_2(void) {unsupported("KeWaitForMultipleObjects");}
static void unsupported_8(void) {unsupported("MmUnmapLockedPages");}
static void unsupported_9(void) {unsupported("KeClearEvent");}
static void unsupported_10(void) {unsupported("KeInitializeMutex");}
static void unsupported_11(void) {unsupported("KeSetPriorityThread");}
static void unsupported_12(void) {unsupported("KeSetEvent");}
static void unsupported_13(void) {unsupported("KeInitializeEvent");}
static void unsupported_14(void) {unsupported("KeFlushIoBuffers");}
static void unsupported_15(void) {unsupported("IoFreeMdl");}
static void unsupported_16(void) {unsupported("KeReleaseMutex");}
static void unsupported_17(void) {unsupported("MmMapLockedPagesSpecifyCache");}
static void unsupported_18(void) {unsupported("KeGetCurrentThread");}
static void unsupported_19(void) {unsupported("PsTerminateSystemThread");}
static void unsupported_20(void) {unsupported("ExEventObjectType");}
static void unsupported_21(void) {unsupported("MmProbeAndLockPages");}
static void unsupported_22(void) {unsupported("MmUnlockPages");}
static void unsupported_23(void) {unsupported("IoAllocateMdl");}
static void unsupported_24(void) {unsupported("sprintf_s");}
static void unsupported_25(void) {unsupported("RtlInitUnicodeString");}
static void unsupported_26(void) {unsupported("ZwCreateFile");}
static void unsupported_27(void) {unsupported("_vsnwprintf");}
static void unsupported_28(void) {unsupported("ZwWriteFile");}
static void unsupported_29(void) {unsupported("KeWaitForSingleObject");}
static void unsupported_30(void) {unsupported("ObReferenceObjectByHandle");}
static void unsupported_31(void) {unsupported("RtlCopyUnicodeString");}
static void unsupported_32(void) {unsupported("EtwUnregister");}
static void unsupported_33(void) {unsupported("vDbgPrintEx");}
static void unsupported_34(void) {unsupported("vDbgPrintExWithPrefix");}
static void unsupported_35(void) {unsupported("EtwRegister");}
static void unsupported_36(void) {unsupported("ZwQueryValueKey");}
static void unsupported_37(void) {unsupported("EtwWrite");}
static void unsupported_40(void) {unsupported("ZwOpenKey");}
static void unsupported_41(void) {unsupported("ZwClose");}
static void unsupported_42(void) {unsupported("IoBuildDeviceIoControlRequest");}
static void unsupported_43(void) {unsupported("KeResetEvent");}
static void unsupported_44(void) {unsupported("IoGetDeviceObjectPointer");}
static void unsupported_45(void) {unsupported("IoGetDeviceInterfaces");}
static void unsupported_46(void) {unsupported("IofCallDriver");}
static void unsupported_47(void) {unsupported("_purecall");}
static void unsupported_49(void) {unsupported("RtlAnsiStringToUnicodeString");}
static void unsupported_50(void) {unsupported("ZwReadFile");}
static void unsupported_51(void) {unsupported("RtlInitAnsiString");}
static void unsupported_52(void) {unsupported("KeQuerySystemTime");}
static void unsupported_53(void) {unsupported("KeDelayExecutionThread");}
static void unsupported_54(void) {unsupported("RtlFreeUnicodeString");}
static void unsupported_55(void) {unsupported("DbgPrintEx");}
static void unsupported_56(void) {unsupported("_wcsnicmp");}
static void unsupported_57(void) {unsupported("wcstombs");}
static void unsupported_58(void) {unsupported("KeQueryMaximumProcessorCount");}
static void unsupported_61(void) {unsupported("_itoa_s");}
static void unsupported_63(void) {unsupported("strcat_s");}
static void unsupported_64(void) {unsupported("_snprintf_s");}
static void unsupported_65(void) {unsupported("_snprintf");}
static void unsupported_66(void) {unsupported("ExSystemTimeToLocalTime");}
static void unsupported_67(void) {unsupported("RtlTimeToTimeFields");}
static void unsupported_68(void) {unsupported("KeSetBasePriorityThread");}
static void unsupported_69(void) {unsupported("ExIsManufacturingModeEnabled");}
static void unsupported_70(void) {unsupported("IoBuildPartialMdl");}
static void unsupported_71(void) {unsupported("KeBugCheckEx");}
static void unsupported_72(void) {unsupported("PsCreateSystemThread");}
static void unsupported_74(void) {unsupported("MmAllocatePagesForMdlEx");}
static void unsupported_75(void) {unsupported("ExInterlockedRemoveHeadList");}
static void unsupported_76(void) {unsupported("KeGetRecommendedSharedDataAlignment");}
static void unsupported_77(void) {unsupported("RtlRaiseException");}
static void unsupported_78(void) {unsupported("MmMapIoSpace");}
static void unsupported_79(void) {unsupported("_itoa");}
static void unsupported_80(void) {unsupported("qsort");}
static void unsupported_81(void) {unsupported("__C_specific_handler");}
static void unsupported_82(void) {unsupported("strcat");}
static void unsupported_85(void) {unsupported("wcslen");}
static void unsupported_86(void) {unsupported("KeStallExecutionProcessor");}
static void unsupported_87(void) {unsupported("KeGetCurrentIrql");}
static void unsupported_88(void) {unsupported("KeQueryPerformanceCounter");}
static void unsupported_89(void) {unsupported("WdfVersionUnbind");}
static void unsupported_90(void) {unsupported("WdfVersionUnbindClass");}
static void unsupported_91(void) {unsupported("WdfVersionBindClass");}
static void unsupported_92(void) {unsupported("WdfVersionBind");}
struct import {uint32_t rva;void (*target)(void);};
static const struct import imports[]={
{0x1a2024,(void(*)(void))unsupported_0},
{0x1a2028,(void(*)(void))unsupported_1},
{0x1a202c,(void(*)(void))unsupported_2},
{0x1a2030,(void(*)(void))pool_alloc},
{0x1a2034,(void(*)(void))strlen},
{0x1a2038,(void(*)(void))strncpy},
{0x1a203c,(void(*)(void))isxdigit},
{0x1a2040,(void(*)(void))copy_string_n},
{0x1a2044,(void(*)(void))unsupported_8},
{0x1a2048,(void(*)(void))unsupported_9},
{0x1a204c,(void(*)(void))unsupported_10},
{0x1a2050,(void(*)(void))unsupported_11},
{0x1a2054,(void(*)(void))unsupported_12},
{0x1a2058,(void(*)(void))unsupported_13},
{0x1a205c,(void(*)(void))unsupported_14},
{0x1a2060,(void(*)(void))unsupported_15},
{0x1a2064,(void(*)(void))unsupported_16},
{0x1a2068,(void(*)(void))unsupported_17},
{0x1a206c,(void(*)(void))unsupported_18},
{0x1a2070,(void(*)(void))unsupported_19},
{0x1a2074,(void(*)(void))unsupported_20},
{0x1a2078,(void(*)(void))unsupported_21},
{0x1a207c,(void(*)(void))unsupported_22},
{0x1a2080,(void(*)(void))unsupported_23},
{0x1a2084,(void(*)(void))unsupported_24},
{0x1a2088,(void(*)(void))unsupported_25},
{0x1a208c,(void(*)(void))unsupported_26},
{0x1a2090,(void(*)(void))unsupported_27},
{0x1a2094,(void(*)(void))unsupported_28},
{0x1a2098,(void(*)(void))unsupported_29},
{0x1a209c,(void(*)(void))unsupported_30},
{0x1a20a0,(void(*)(void))unsupported_31},
{0x1a20a4,(void(*)(void))unsupported_32},
{0x1a20a8,(void(*)(void))unsupported_33},
{0x1a20ac,(void(*)(void))unsupported_34},
{0x1a20b0,(void(*)(void))unsupported_35},
{0x1a20b4,(void(*)(void))unsupported_36},
{0x1a20b8,(void(*)(void))unsupported_37},
{0x1a20bc,(void(*)(void))pool_free},
{0x1a20c0,(void(*)(void))format_string},
{0x1a20c4,(void(*)(void))unsupported_40},
{0x1a20c8,(void(*)(void))unsupported_41},
{0x1a20cc,(void(*)(void))unsupported_42},
{0x1a20d0,(void(*)(void))unsupported_43},
{0x1a20d4,(void(*)(void))unsupported_44},
{0x1a20d8,(void(*)(void))unsupported_45},
{0x1a20dc,(void(*)(void))unsupported_46},
{0x1a20e0,(void(*)(void))unsupported_47},
{0x1a20e4,(void(*)(void))bounded_copy},
{0x1a20e8,(void(*)(void))unsupported_49},
{0x1a20ec,(void(*)(void))unsupported_50},
{0x1a20f0,(void(*)(void))unsupported_51},
{0x1a20f4,(void(*)(void))unsupported_52},
{0x1a20f8,(void(*)(void))unsupported_53},
{0x1a20fc,(void(*)(void))unsupported_54},
{0x1a2100,(void(*)(void))unsupported_55},
{0x1a2104,(void(*)(void))unsupported_56},
{0x1a2108,(void(*)(void))unsupported_57},
{0x1a210c,(void(*)(void))unsupported_58},
{0x1a2110,(void(*)(void))strnlen},
{0x1a2114,(void(*)(void))format_string},
{0x1a2118,(void(*)(void))unsupported_61},
{0x1a211c,(void(*)(void))copy_string},
{0x1a2120,(void(*)(void))unsupported_63},
{0x1a2124,(void(*)(void))unsupported_64},
{0x1a2128,(void(*)(void))unsupported_65},
{0x1a212c,(void(*)(void))unsupported_66},
{0x1a2130,(void(*)(void))unsupported_67},
{0x1a2134,(void(*)(void))unsupported_68},
{0x1a2138,(void(*)(void))unsupported_69},
{0x1a213c,(void(*)(void))unsupported_70},
{0x1a2140,(void(*)(void))unsupported_71},
{0x1a2144,(void(*)(void))unsupported_72},
{0x1a2148,(void(*)(void))pool_free_tag},
{0x1a214c,(void(*)(void))unsupported_74},
{0x1a2150,(void(*)(void))unsupported_75},
{0x1a2154,(void(*)(void))unsupported_76},
{0x1a2158,(void(*)(void))unsupported_77},
{0x1a215c,(void(*)(void))unsupported_78},
{0x1a2160,(void(*)(void))unsupported_79},
{0x1a2164,(void(*)(void))unsupported_80},
{0x1a2168,(void(*)(void))unsupported_81},
{0x1a216c,(void(*)(void))unsupported_82},
{0x1a2170,(void(*)(void))strcmp},
{0x1a2174,(void(*)(void))strncmp},
{0x1a2178,(void(*)(void))unsupported_85},
{0x1a2000,(void(*)(void))unsupported_86},
{0x1a2004,(void(*)(void))unsupported_87},
{0x1a2008,(void(*)(void))unsupported_88},
{0x1a2010,(void(*)(void))unsupported_89},
{0x1a2014,(void(*)(void))unsupported_90},
{0x1a2018,(void(*)(void))unsupported_91},
{0x1a201c,(void(*)(void))unsupported_92},
};
