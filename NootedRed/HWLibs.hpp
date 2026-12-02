// AMDRadeonX5000HWLibs Patches
//
// Copyright © 2022-2025 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.

#pragma once
#include <GPUDriversAMD/CAIL/DeviceType.hpp>
#include <GPUDriversAMD/CAIL/HWBlock.hpp>
#include <GPUDriversAMD/CAIL/Result.hpp>
#include <GPUDriversAMD/TTL/COS.hpp>
#include <GPUDriversAMD/TTL/Event.hpp>
#include <GPUDriversAMD/TTL/SWIP/DMCU.hpp>
#include <GPUDriversAMD/TTL/SWIP/GC.hpp>
#include <GPUDriversAMD/TTL/SWIP/IPVersion.hpp>
#include <GPUDriversAMD/TTL/SWIP/SDMA.hpp>
#include <GPUDriversAMD/TTL/SWIP/SMU.hpp>
#include <Headers/kern_patcher.hpp>
#include <Headers/kern_util.hpp>
#include <PenguinWizardry/ObjectField.hpp>

class X5000HWLibs
{
    using t_createFirmware = void*(const void* data, UInt32 size, UInt32 ipVersion, const char* filename);
    using t_putFirmware    = bool(void* self, AMDDeviceType deviceType, void* fw);

    static constexpr ObjectField<void*> fwDirField{0xB0};
    static constexpr ObjectField<UInt32> pspBootloaderVersionField{0x391C};
    static constexpr ObjectField<UInt8> pspSecurityCapsField{0x3918};
    static constexpr ObjectField<UInt32> pspTOSVersionField{0x3920};
    static constexpr ObjectField<UInt8*> pspCommandDataField{0xB48};
    static constexpr ObjectField<bool> smuSwInitialisedFieldBase{0x2D0};
    static constexpr ObjectField<void*> smuInternalSWInitField{0x6C0};
    static constexpr ObjectField<void*> smuFullscreenEventField{0x708};
    static constexpr ObjectField<void*> smuGetUCodeConstsField{0x7A8};
    static constexpr ObjectField<void*> smuInternalHWInitField{0x6C8};
    static constexpr ObjectField<void*> smuNotifyEventField{0x6F0};
    static constexpr ObjectField<void*> smuInternalSWExitField{0x6D0};
    static constexpr ObjectField<void*> smuInternalHWExitField{0x6D8};
    static constexpr ObjectField<void*> smuFullAsicResetField{0x6E8};
    static constexpr ObjectField<GCFirmwareInfo> gcSwFirmwareField{0x340};
    static constexpr ObjectField<UInt32> dmcuEnablePSPFWLoadField{0x298};
    static constexpr ObjectField<UInt32> dmcuABMLevelField{0x29C};
    static constexpr ObjectField<bool (*)(void* ctx, const SDMAFWConstant** out)> sdmaGetFwConstantsField{0x2C8};
    static constexpr ObjectField<bool (*)(void* ctx)> sdmaStartEngineField{0x2F0};
    mach_vm_address_t                                            orgGetIpFw{0};
    t_createFirmware*                                            orgCreateFirmware{nullptr};
    t_putFirmware*                                               orgPutFirmware{nullptr};
    mach_vm_address_t                                            orgPspCmdKmSubmit{0};
    mach_vm_address_t                                            orgSmuInitFunctionPointerList{0};
    mach_vm_address_t                                            orgGcSetFwEntryInfo{0};
    mach_vm_address_t                                            orgSdmaInitFunctionPointerList{0};
    CAILResult (*smu90SendMessageWithParameter)(void* ctx, UInt32 message, UInt32 param){nullptr};
    CAILResult (*smuCosWaitFor)(void* ctx, CosWaitForFunc* func, void* handle, UInt32 duration){nullptr};
    UInt32     (*smuCgsReadRegister)(void* ctx, UInt32 regOff, UInt32 blockInstance, CAILHWBlock block,
                                     UInt32 regOffBase){nullptr};
    UInt32     (*smuCgsReadIndirectRegister)(void* ctx, UInt32 regOff, CAILHWBlock block){nullptr};
    void   (*smuCgsWriteRegister)(void* ctx, UInt32 regOff, UInt32 blockInstance, UInt32 regValue, CAILHWBlock block,
                                  UInt32 regOffBase){nullptr};
    UInt32 (*sdmaCgsReadRegister)(void* ctx, UInt32 regOff, UInt32 blockInstance, CAILHWBlock block){nullptr};
    void   (*sdmaCgsWriteRegister)(void* ctx, UInt32 regOff, UInt32 blockInstance, UInt32 regValue,
                                   CAILHWBlock block){nullptr};

public:
    static X5000HWLibs& singleton();

    void processKext(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size);

private:
    static void       wrapPopulateFirmwareDirectory(void* self);
    static CAILResult pspIsSosRunning();
    static CAILResult retUnsupported();
    static CAILResult retOK();
    static CAILResult pspBootloaderLoadSos10(void* ctx);
    static CAILResult pspSecurityFeatureCapsSet12(void* ctx);
    static CAILResult wrapPspCmdKmSubmit(void* ctx, void* cmd, void* outData, void* outResponse);
    CAILResult        smuSendMessage(void* ctx, UInt32 message, UInt32 param = 0, UInt32* outParam = nullptr) const;
    static CAILResult smuPowerUpConfigCommon(void* ctx);
    static CAILResult smuInternalSwInit(void* ctx, void* input, AMDSMUSWInitOutput* output);
    static CAILResult smuGetUCodeConsts(void* ctx, AMDSMUUCodeConstants* consts);
    static bool       smu12IsFwLoaded(void* ctx);
    static CAILResult smu12WaitForFwLoaded(void* ctx);
    static CAILResult smu12PowerUpConfig(void* ctx);
    static CAILResult smu12InternalHwInit(void* ctx);
    static CAILResult smuInternalHwExit(void* ctx);
    static CAILResult smuFullAsicReset(void* ctx, void* data);
    static CAILResult smu12NotifyEvent(void* ctx, TTLEventInput* input);
    static CAILResult smuFullScreenEvent(void* ctx, TTLFullScreenEvent event);
    static CAILResult wrapSmuInitFunctionPointerList(void* ctx, SWIPIPVersion ipVersion);
    static void       gc93GetFwConstants(void* ctx, GCFirmwareInfo* fwData);
    static void       processGCFWEntries(void* ctx, void* initData);
    static CAILResult wrapGcSetFwEntryInfo(void* ctx, SWIPIPVersion ipVersion, void* initData);
    static bool       getDcn21FwConstants(void* ctx, DMCUFirmwareInfo* fwData);
    static bool       sdma412StartEngine(void* ctx);
    static CAILResult wrapSdmaInitFunctionPointerList(void* ctx, UInt32 major, UInt32 minor, UInt32 patch);
};
