// AMDRadeonX5000 Patches
//
// Copyright © 2022-2025 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.

#pragma once
#include <GPUDriversAMD/Accel/HWAlignManager.hpp>
#include <GPUDriversAMD/Accel/HWDisplay.hpp>
#include <GPUDriversAMD/Accel/HWEngine.hpp>
#include <GPUDriversAMD/AddrLib.hpp>
#include <GPUDriversAMD/FB/FramebufferInfo.hpp>
#include <GPUDriversAMD/FB/SurfaceInfo.hpp>
#include <Headers/kern_patcher.hpp>
#include <IOKit/graphics/IOFramebuffer.h>
#include <PenguinWizardry/ObjectField.hpp>

class X5000
{
    static constexpr ObjectField<void*> pm4EngineField{0x3B8};
    static constexpr ObjectField<void*> sdma0EngineField{0x3C0};
    static constexpr ObjectField<UInt32> supportedDisplayCountField{0x34};
    static constexpr ObjectField<UInt32> seCountField{0x64};
    static constexpr ObjectField<UInt32> shCountField{0x6C};
    static constexpr ObjectField<UInt32> hwMaxCUsField{0xA0};
    static constexpr ObjectField<bool> hasUVD0Field{0xB4};
    static constexpr ObjectField<bool> hasVCEField{0xB6};
    static constexpr ObjectField<bool> hasVCN0Field{0xB7};
    static constexpr ObjectField<bool> hasSDMAPagingQueueField{0xBF};
    static constexpr ObjectField<bool> hasGetAllClockLimitsField{0xBE};
    static constexpr ObjectField<bool> dccDisplayableSupportField{0xC0};
    static constexpr ObjectField<UInt32> familyTypeField{0x308};
    static constexpr ObjectField<Gfx9ChipSettings> chipSettingsField{0x5B10};
    static constexpr ObjectField<void*> hwChannelHWInterfaceField{0x20};
    static constexpr ObjectField<mach_vm_address_t> hwChannelSubmitCommandBuffer{0x188};
    OSMetaClass*                   pm4EngineMC{nullptr};
    OSMetaClass*                   sdmaEngineMC{nullptr};
    mach_vm_address_t              orgGFX9SetupAndInitializeHWCapabilities{0};
    mach_vm_address_t              orgGetHWChannel{0};
    mach_vm_address_t              orgAdjustVRAMAddress{0};
    mach_vm_address_t              orgObtainAccelChannelGroup{0};
    mach_vm_address_t              orgHwlConvertChipFamily{0};
    mach_vm_address_t              orgPM4SubmitCommandBuffer{0};
    void                           (*notifyGfxAccess)(void*){nullptr};

public:
    static X5000& singleton();

    void processKext(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size);

private:
    static bool   allocateHWEngines(void* self);
    static void   wrapSetupAndInitializeHWCapabilities(void* self);
    static void*  wrapGetHWChannel(void* self, AMDHWEngineType engineType, UInt32 ringId);
    static void   initializeFamilyType(void* self);
    static void*  allocateAMDHWDisplay(void* self);
    static UInt64 wrapAdjustVRAMAddress(void* self, UInt64 addr);
    static UInt32 returnZero();
    static void*  wrapObtainAccelChannelGroup1304(void* self, UInt32 priority, void* task);
    static UInt32 wrapHwlConvertChipFamily(void* self, UInt32 family, UInt32 revision);
    static UInt32 computeSubmitCommandBuffer(void* self, void* info);
    static bool   fixedGetDisplayInfo(AMDRadeonX5000_AMDHWDisplay* self, UInt32 fbIndex, bool isCRTEnabled,
                                      bool ignoreCRTOffsetCheck, IOFramebuffer* fb, FramebufferInfo* fbInfo);
    static void   fixedGetSurfaceInfo(AMDRadeonX5000_AMDHWAlignManager* self, AMD_SURFACE_INFO_STRUCT* pStruct);
};
