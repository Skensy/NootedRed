// AMDRadeonX6000Framebuffer Patches
//
// Copyright © 2022-2025 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.

#include "AmdAtomPspDirectoryDummy.hpp"
#include "AmdAtomVramInfoIGP.hpp"
#include <ASICCaps.hpp>
#include <GPUDriversAMD/ATOMBIOS.hpp>
#include <GPUDriversAMD/CAIL/ASICCaps.hpp>
#include <GPUDriversAMD/FB/AmdAsicInfo.hpp>
#include <GPUDriversAMD/FB/AmdDeviceMemoryManager.hpp>
#include <GPUDriversAMD/FB/VidMemType.hpp>
#include <GPUDriversAMD/Family.hpp>
#include <GPUDriversAMD/RavenIPOffset.hpp>
#include <Headers/kern_mach.hpp>
#include <Headers/kern_patcher.hpp>
#include <Headers/kern_util.hpp>
#include <IOKit/IOReturn.h>
#include <IOKit/IOTypes.h>
#include <IOKit/acpi/IOACPIPlatformExpert.h>
#include <Kexts.hpp>
#include <NRed.hpp>
#include <PenguinWizardry/KernelVersion.hpp>
#include <PenguinWizardry/PatcherPlus.hpp>
#include <Regs/OSSSYS_4.hpp>
#include <Regs/SMUIO.hpp>
#include <X6000FB.hpp>
#include <libkern/OSTypes.h>
#include <mach/i386/vm_param.h>
#include <mach/i386/vm_types.h>
#include <mach/kern_return.h>

static const UInt8 kCailAsicCapsTablePattern[] = {0x6E, 0x00, 0x00, 0x00, 0x98, 0x67, 0x00, 0x00,
                                                  0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
                                                  0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00};

static const UInt8 kPopulateVramInfoPattern[]     = {0x55, 0x48, 0x89, 0xE5, 0x41, 0x57, 0x41, 0x56, 0x53, 0x48,
                                                     0x81, 0xEC, 0x08, 0x01, 0x00, 0x00, 0x40, 0x89, 0xF0, 0x40,
                                                     0x89, 0xF0, 0x4C, 0x8D, 0xBD, 0xE0, 0xFE, 0xFF, 0xFF};
static const UInt8 kPopulateVramInfoPatternMask[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                                     0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xF0, 0xFF, 0xF0, 0xF0,
                                                     0xFF, 0xF0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

static const UInt8 kIH40IVRingInitHardwarePattern[]     = {0x55, 0x48, 0x89, 0xE5, 0x41, 0x57, 0x41, 0x56, 0x41,
                                                           0x55, 0x41, 0x54, 0x53, 0x50, 0x40, 0x89, 0xF0, 0x49,
                                                           0x89, 0xF0, 0x40, 0x8B, 0x00, 0x00, 0x44, 0x00, 0x00};
static const UInt8 kIH40IVRingInitHardwarePatternMask[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                                           0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xF0, 0xFF, 0xF0, 0xFF,
                                                           0xFF, 0xF0, 0xF0, 0xFF, 0x00, 0x00, 0xFF, 0xFF, 0xFF};

static const UInt8      kIRQMGRWriteRegisterCallPattern[]          = {0xBE, 0x4F, 0x0E, 0x00, 0x00, 0x4C, 0x89, 0xF7,
                                                                      0x89, 0xC2, 0xE8, 0x00, 0x00, 0x00, 0x00};
static const UInt8      kIRQMGRWriteRegisterCallPatternMask[]      = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                                                      0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00};
static constexpr size_t kIRQMGRWriteRegisterCallPatternJumpInstOff = 10;

static const UInt8      kIRQMGRReadRegisterCallPattern[]          = {0xBE, 0x4F, 0x0E, 0x00, 0x00, 0x4C, 0x89,
                                                                     0xF7, 0xE8, 0x00, 0x00, 0x00, 0x00};
static const UInt8      kIRQMGRReadRegisterCallPatternMask[]      = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                                                     0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00};
static constexpr size_t kIRQMGRReadRegisterCallPatternJumpInstOff = 8;

static const UInt8 kDpReceiverPowerCtrlPattern1404[] = {0x55, 0x48, 0x89, 0xE5, 0x41, 0x57, 0x41, 0x56,
                                                        0x41, 0x54, 0x53, 0x48, 0x83, 0xEC, 0x10, 0x41,
                                                        0x89, 0xF7, 0xB0, 0x02, 0x44, 0x28, 0xF8};

static const UInt8      kCreateVramInfoCallPattern[]          = {0x48, 0x8B, 0x7B, 0x18, 0x48, 0x8B, 0x43, 0x20, 0x0F,
                                                                 0xB7, 0x70, 0x3C, 0xE8, 0x00, 0x00, 0x00, 0x00};
static const UInt8      kCreateVramInfoCallPatternMask[]      = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                                                 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00};
static constexpr UInt32 kCreateVramInfoCallPatternJumpInstOff = 12;

static const UInt8      kCreatePspDirectoryCallPattern[]     = {0x48, 0x8B, 0x7B, 0x18, 0x48, 0x8B, 0x43, 0x20, 0x0F,
                                                                0xB7, 0x70, 0x16, 0xE8, 0x00, 0x00, 0x00, 0x00};
static const UInt8      kCreatePspDirectoryCallPatternMask[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                                                0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00};
static constexpr UInt32 kCreatePspDirectoryCallPatternJumpInstOff = 12;

static const UInt8      kCreateObjectInfoCallPattern[]          = {0x48, 0x8B, 0x7B, 0x18, 0x48, 0x8B, 0x43, 0x20, 0x0F,
                                                                   0xB7, 0x70, 0x30, 0xE8, 0x00, 0x00, 0x00, 0x00};
static const UInt8      kCreateObjectInfoCallPatternMask[]      = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                                                   0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00};
static constexpr UInt32 kCreateObjectInfoCallPatternJumpInstOff = 12;

// Fix register read (0xD31 -> 0xD2F) and family ID (0x8F -> 0x8E).
static const UInt8 kPopulateDeviceInfoOriginal[]{0xBE, 0x31, 0x0D, 0x00, 0x00, 0xFF, 0x90, 0x40, 0x01,
                                                 0x00, 0x00, 0xC7, 0x43, 0x00, 0x8F, 0x00, 0x00, 0x00};
static const UInt8 kPopulateDeviceInfoMask[]{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                             0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0xFF, 0xFF, 0xFF, 0xFF};
static const UInt8 kPopulateDeviceInfoPatched[]{0xBE, 0x2F, 0x0D, 0x00, 0x00, 0xFF, 0x90, 0x40, 0x01,
                                                0x00, 0x00, 0xC7, 0x43, 0x00, 0x8E, 0x00, 0x00, 0x00};

// Remove check for Navi family
static const UInt8 kInitializeDmcubServices1Original[] = {0x81, 0x79, 0x2C, 0x8F, 0x00, 0x00, 0x00};
static const UInt8 kInitializeDmcubServices1Patched[]  = {0x39, 0xC0, 0x66, 0x90, 0x66, 0x90, 0x90};

// Ditto, 14.4+
static const UInt8 kInitializeDmcubServices2Original1404[] = {0x83, 0xC0, 0xC4, 0x31, 0xC9, 0x83,
                                                              0xF8, 0x0A, 0x83, 0xD1, 0x03};
static const UInt8 kInitializeDmcubServices2Patched1404[]  = {0xB9, 0x02, 0x00, 0x00, 0x00, 0x66,
                                                              0x90, 0x66, 0x90, 0x66, 0x90};

// Change cursor and underflow tracker count to 4 instead of 6.
static const UInt8 kCreateControllerServicesOriginal[]     = {0x40, 0x00, 0x00, 0x40, 0x83, 0x00, 0x06};
static const UInt8 kCreateControllerServicesOriginalMask[] = {0xF0, 0x00, 0x00, 0xF0, 0xFF, 0x00, 0xFF};
static const UInt8 kCreateControllerServicesPatched[]      = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04};
static const UInt8 kCreateControllerServicesPatchedMask[]  = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0F};

// Ditto, 12.0+.
static const UInt8 kSetupCursorsOriginal12[]     = {0x40, 0x83, 0x00, 0x06};
static const UInt8 kSetupCursorsOriginalMask12[] = {0xF0, 0xFF, 0x00, 0xFF};
static const UInt8 kSetupCursorsPatched12[]      = {0x00, 0x00, 0x00, 0x04};
static const UInt8 kSetupCursorsPatchedMask12[]  = {0x00, 0x00, 0x00, 0x0F};

// Change link count to 4 instead of 6.
static const UInt8 kCreateLinksOriginal[]     = {0x06, 0x00, 0x00, 0x00, 0x40};
static const UInt8 kCreateLinksOriginalMask[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xF0};
static const UInt8 kCreateLinksPatched[]      = {0x04, 0x00, 0x00, 0x00, 0x00};
static const UInt8 kCreateLinksPatchedMask[]  = {0x0F, 0x00, 0x00, 0x00, 0x00};

// Remove new FB count condition so we can restore the original behaviour before Ventura.
static const UInt8 kControllerPowerUpOriginal[]     = {0x38, 0xC8, 0x0F, 0x42, 0xC8, 0x88, 0x8F,
                                                       0xBC, 0x00, 0x00, 0x00, 0x72, 0x00};
static const UInt8 kControllerPowerUpOriginalMask[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                                       0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00};
static const UInt8 kControllerPowerUpReplace[]      = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                                                       0x00, 0x00, 0x00, 0x00, 0xEB, 0x00};
static const UInt8 kControllerPowerUpReplaceMask[]  = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                                                       0x00, 0x00, 0x00, 0x00, 0xFF, 0x00};

// Remove new problematic Ventura pixel clock multiplier calculation which causes timing validation mishaps.
static const UInt8 kValidateDetailedTimingOriginal[] = {0x66, 0x0F, 0x2E, 0xC1, 0x76, 0x06, 0xF2, 0x0F, 0x5E, 0xC1};
static const UInt8 kValidateDetailedTimingPatched[]  = {0x66, 0x0F, 0x2E, 0xC1, 0x66, 0x90, 0xF2, 0x0F, 0x5E, 0xC1};

static X6000FB moduleInstance;

X6000FB& X6000FB::singleton() { return moduleInstance; }

void X6000FB::processKext(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size)
{
    if (kextRadeonX6000Framebuffer.loadIndex != id) { return; }

    NRed::singleton().hwLateInit();

    CAILAsicCapsEntry*                   orgAsicCapsTable       = nullptr;
    void*                                orgAmdAsicInfoNavi10VT = nullptr;
    PenguinWizardry::PatternSolveRequest solveRequests[]        = {
        {"__ZL20CAIL_ASIC_CAPS_TABLE", orgAsicCapsTable, kCailAsicCapsTablePattern},
        {"__ZN37AMDRadeonX6000_AmdDeviceMemoryManager17mapMemorySubRangeE25AmdReservedMemorySelectoryyj",
         this->mapMemorySubRange},
        {"__ZTV32AMDRadeonX6000_AmdAsicInfoNavi10", orgAmdAsicInfoNavi10VT},
        {"__ZNK34AMDRadeonX6000_AmdBiosParserHelper20readEfiAtomBiosImageEPhm", this->readEfiAtomBiosImage},
        {"__ZNK34AMDRadeonX6000_AmdBiosParserHelper20readPciAtomBiosImageEPhm", this->readPciAtomBiosImage},
        {"__ZNK34AMDRadeonX6000_AmdBiosParserHelper21validateAtomBiosImageEPhm", this->validateAtomBiosImage},
    };
    PANIC_COND(!PenguinWizardry::PatternSolveRequest::solveAll(patcher, id, solveRequests, slide, size), "X6000FB",
               "Failed to resolve symbols");

    PANIC_COND(MachInfo::setKernelWriting(true, KernelPatcher::kernelWriteLock) != KERN_SUCCESS, "X6000FB",
               "Failed to enable kernel writing");
    getMember<decltype(getGpuBrandingNameListRenoir)*>(orgAmdAsicInfoNavi10VT, 0x228) =
        getGpuBrandingNameListRenoir;
    MachInfo::setKernelWriting(false, KernelPatcher::kernelWriteLock);

    if (checkKernelArgument("-NRedDPDelay")) {
        PenguinWizardry::PatternRouteRequest request{"_dp_receiver_power_ctrl", wrapDpReceiverPowerCtrl,
                                                     this->orgDpReceiverPowerCtrl, kDpReceiverPowerCtrlPattern1404};
        PANIC_COND(!request.route(patcher, id, slide, size), "X6000FB",
                   "Failed to route dp_receiver_power_ctrl (14.4+)");
    }

    this->orgMessageAccelerator = patcher.solveSymbol<decltype(this->orgMessageAccelerator)>(
        id, "__ZNK34AMDRadeonX6000_AmdRadeonController18messageAcceleratorE25_eAMDAccelIOFBRequestTypePvS1_S1_",
        slide, size);
    PANIC_COND(this->orgMessageAccelerator == nullptr, "X6000FB", "Failed to resolve messageAccelerator");

    KernelPatcher::RouteRequest powerUpRequest{"__ZN34AMDRadeonX6000_AmdRadeonController7powerUpEv",
                                               wrapControllerPowerUp, this->orgControllerPowerUp};
    PANIC_COND(!patcher.routeMultiple(id, &powerUpRequest, 1, slide, size), "X6000FB", "Failed to route powerUp");

    const PenguinWizardry::MaskedLookupPatch patches[] = {
        {&kextRadeonX6000Framebuffer, kControllerPowerUpOriginal, kControllerPowerUpOriginalMask,
         kControllerPowerUpReplace, kControllerPowerUpReplaceMask, 1},
        {&kextRadeonX6000Framebuffer, kValidateDetailedTimingOriginal, kValidateDetailedTimingPatched, 1},
    };
    PANIC_COND(!PenguinWizardry::MaskedLookupPatch::applyAll(patcher, patches, slide, size), "X6000FB",
               "Failed to apply logic revert patches");

    PenguinWizardry::PatternRouteRequest requests[] = {
        {"__ZNK15AmdAtomVramInfo16populateVramInfoER16AtomFirmwareInfo", wrapPopulateVramInfo, kPopulateVramInfoPattern,
         kPopulateVramInfoPatternMask},
        {"__ZNK32AMDRadeonX6000_AmdAsicInfoNavi1027getEnumeratedRevisionNumberEv", getEnumeratedRevision},
        {"__ZN41AMDRadeonX6000_AmdDeviceMemoryManagerNavi21intializeReservedVramEv", initialiseReservedVRAM},
        {"__ZN38AMDRadeonX6000_AmdRadeonControllerNavi19setupBootWatermarksEv", dummyIOReturnSuccess},
        {"__ZNK30AMDRadeonX6000_AmdAgdcServices13getVendorInfoEP16AGDCVendorInfo_tm", wrapGetVendorInfo,
         this->orgGetVendorInfo},
        {"__ZN34AMDRadeonX6000_AmdBiosParserHelper12readAtomBiosEv", readAtomBios},
    };
    PANIC_COND(!PenguinWizardry::PatternRouteRequest::routeAll(patcher, id, requests, slide, size), "X6000FB",
               "Failed to route symbols");

    PenguinWizardry::JumpPatternRouteRequest atombiosRequests[] = {
        {"__ZN15AmdAtomVramInfo14createVramInfoEP15AmdAtomFwHelperj", wrapCreateVramInfo, this->orgCreateVramInfo,
         kCreateVramInfoCallPattern, kCreateVramInfoCallPatternMask, kCreateVramInfoCallPatternJumpInstOff},
        {"__ZN17AmdAtomObjectInfo16createObjectInfoEP15AmdAtomFwHelperj", wrapCreateObjectInfo,
         this->orgCreateObjectInfo, kCreateObjectInfoCallPattern, kCreateObjectInfoCallPatternMask,
         kCreateObjectInfoCallPatternJumpInstOff},
    };
    PANIC_COND(!PenguinWizardry::JumpPatternRouteRequest::routeAll(patcher, id, atombiosRequests, slide, size),
               "X6000FB", "Failed to route ATOMBIOS-related functions");

    PenguinWizardry::JumpPatternRouteRequest createPspDirectoryRequest{
        "__ZN19AmdAtomPspDirectory18createPspDirectoryEP15AmdAtomFwHelperj",
        wrapCreatePspDirectory,
        this->orgCreatePspDirectory,
        kCreatePspDirectoryCallPattern,
        kCreatePspDirectoryCallPatternMask,
        kCreatePspDirectoryCallPatternJumpInstOff};
    PANIC_COND(!createPspDirectoryRequest.route(patcher, id, slide, size), "X6000FB",
               "Failed to route createPspDirectory");

    KernelPatcher::RouteRequest registerAccessRequest{
        "__ZN32AMDRadeonX6000_AmdRegisterAccess20createRegisterAccessERNS_8InitDataE", wrapCreateRegisterAccess,
        this->orgCreateRegisterAccess};
    PANIC_COND(!patcher.routeMultiple(id, &registerAccessRequest, 1, slide, size), "X6000FB",
               "Failed to route createRegisterAccess");

    PenguinWizardry::PatternRouteRequest ihRequest{"_IH_4_0_IVRing_InitHardware", wrapIH40IVRingInitHardware,
                                                 this->orgIH40IVRingInitHardware, kIH40IVRingInitHardwarePattern,
                                                 kIH40IVRingInitHardwarePatternMask};
    PANIC_COND(!ihRequest.route(patcher, id, slide, size), "X6000FB", "Failed to route IH_4_0_IVRing_InitHardware");
    PenguinWizardry::JumpPatternRouteRequest jumpPatternRequest{"_IRQMGR_WriteRegister",
                                                                wrapIRQMGRWriteRegister,
                                                                this->orgIRQMGRWriteRegister,
                                                                kIRQMGRWriteRegisterCallPattern,
                                                                kIRQMGRWriteRegisterCallPatternMask,
                                                                kIRQMGRWriteRegisterCallPatternJumpInstOff};
    PANIC_COND(!jumpPatternRequest.route(patcher, id, slide, size), "X6000FB",
               "Failed to route IRQMGR_WriteRegister");
    PenguinWizardry::JumpPatternSolveRequest jumpPatternSolveRequest{
        "_IRQMGR_ReadRegister", this->irqMGRReadRegister, kIRQMGRReadRegisterCallPattern,
        kIRQMGRReadRegisterCallPatternMask, kIRQMGRReadRegisterCallPatternJumpInstOff};
    PANIC_COND(!jumpPatternSolveRequest.solve(patcher, id, slide, size), "X6000FB",
               "Failed to solve IRQMGR_ReadRegister");

    const PenguinWizardry::MaskedLookupPatch patch{&kextRadeonX6000Framebuffer, kPopulateDeviceInfoOriginal,
                                                   kPopulateDeviceInfoMask,     kPopulateDeviceInfoPatched,
                                                   kPopulateDeviceInfoMask,     1};
    PANIC_COND(!patch.apply(patcher, slide, size), "X6000FB", "Failed to apply populateDeviceInfo patch");

    const PenguinWizardry::MaskedLookupPatch dmcubFamilyPatch{
        &kextRadeonX6000Framebuffer, kInitializeDmcubServices1Original, kInitializeDmcubServices1Patched, 1};
    PANIC_COND(!dmcubFamilyPatch.apply(patcher, slide, size), "X6000FB",
               "Failed to apply initializeDmcubServices family id patch");
    const PenguinWizardry::MaskedLookupPatch dmcubAsicPatch{
        &kextRadeonX6000Framebuffer, kInitializeDmcubServices2Original1404, kInitializeDmcubServices2Patched1404, 1};
    PANIC_COND(!dmcubAsicPatch.apply(patcher, slide, size), "X6000FB",
               "Failed to apply initializeDmcubServices ASIC patch (14.4+)");

    PANIC_COND(MachInfo::setKernelWriting(true, KernelPatcher::kernelWriteLock) != KERN_SUCCESS, "X6000FB",
               "Failed to enable kernel writing");
    orgAsicCapsTable->familyId = AMD_FAMILY_RAVEN;
    orgAsicCapsTable->ddiCaps  = ddiCapsRenoir;
    orgAsicCapsTable->deviceId = NRed::singleton().getDeviceID();
    orgAsicCapsTable->revision = NRed::singleton().getDevRevision();
    orgAsicCapsTable->extRevision =
        static_cast<UInt32>(NRed::singleton().getEnumRevision()) + NRed::singleton().getDevRevision();
    orgAsicCapsTable->pciRevision = NRed::singleton().getPciRevision();
    MachInfo::setKernelWriting(false, KernelPatcher::kernelWriteLock);
    DBGLOG("X6000FB", "Applied DDI Caps patches");

    // We need to patch the kext to create only 4 cursors, links and underflow trackers.
    auto* const orgCreateControllerServices = patcher.solveSymbol<void*>(
        id, "__ZN40AMDRadeonX6000_AmdRadeonControllerNavi1024createControllerServicesEv", slide, size, true);
    PANIC_COND(orgCreateControllerServices == nullptr, "X6000FB", "Failed to solve createControllerServices");

    auto* const orgSetupCursors =
        patcher.solveSymbol<void*>(id, "__ZN34AMDRadeonX6000_AmdRadeonController12setupCursorsEv", slide, size, true);
    PANIC_COND(orgSetupCursors == nullptr, "X6000FB", "Failed to solve setupCursors");

    auto* const orgCreateLinks =
        patcher.solveSymbol<void*>(id, "__ZN34AMDRadeonX6000_AmdRadeonController11createLinksEv", slide, size, true);
    PANIC_COND(orgCreateLinks == nullptr, "X6000FB", "Failed to solve createLinks");

    PANIC_COND(!KernelPatcher::findAndReplaceWithMask(
                   orgCreateControllerServices, PAGE_SIZE, kCreateControllerServicesOriginal,
                   kCreateControllerServicesOriginalMask, kCreateControllerServicesPatched,
                   kCreateControllerServicesPatchedMask, 2, 0),
               "X6000FB", "Failed to apply createControllerServices patch");

    PANIC_COND(!KernelPatcher::findAndReplaceWithMask(orgSetupCursors, PAGE_SIZE, kSetupCursorsOriginal12,
                                                      kSetupCursorsOriginalMask12, kSetupCursorsPatched12,
                                                      kSetupCursorsPatchedMask12, 1, 0),
               "X6000FB", "Failed to apply setupCursors patch (12.0+)");

    PANIC_COND(!KernelPatcher::findAndReplaceWithMask(orgCreateLinks, PAGE_SIZE, kCreateLinksOriginal,
                                                      kCreateLinksOriginalMask, kCreateLinksPatched,
                                                      kCreateLinksPatchedMask, 1, 0),
               "X6000FB", "Failed to apply createLinks patch");
}

UInt16 X6000FB::getEnumeratedRevision() { return NRed::singleton().getEnumRevision(); }

enum IRQMgrIVRingMemoryType
{
    IRQMgrIVRingMemoryTypeGART        = 0x0,
    IRQMgrIVRingMemoryTypeSysPhysical = 0x1,
    IRQMgrIVRingMemoryTypeFB          = 0x2,
};

bool X6000FB::wrapIH40IVRingInitHardware(void* const ctx, void* const ring)
{
    if (getMember<IRQMgrIVRingMemoryType>(ring, 0x24) == IRQMgrIVRingMemoryTypeSysPhysical) {
        singleton().orgIRQMGRWriteRegister(ctx, IH_CHICKEN,
                                           singleton().irqMGRReadRegister(ctx, IH_CHICKEN) | IH_MC_SPACE_GPA_ENABLE);
    }
    return FunctionCast(wrapIH40IVRingInitHardware, singleton().orgIH40IVRingInitHardware)(ctx, ring);
}

void X6000FB::wrapIRQMGRWriteRegister(void* const ctx, const UInt64 off, UInt32 value)
{
    if (off == IH_CLK_CTRL) {
        if ((value & getBit(IH_DBUS_MUX_CLK_SOFT_OVERRIDE_SHIFT)) != 0) {
            value |= getBit(IH_IH_BUFFER_MEM_CLK_SOFT_OVERRIDE_SHIFT);
        }
    }
    singleton().orgIRQMGRWriteRegister(ctx, off, value);
}

void* X6000FB::wrapCreateRegisterAccess(void* const initData)
{
    getMember<UInt32>(initData, 0x24) = SMUIO_BASE_0 + ROM_INDEX;
    getMember<UInt32>(initData, 0x28) = SMUIO_BASE_0 + ROM_DATA;
    return FunctionCast(wrapCreateRegisterAccess, singleton().orgCreateRegisterAccess)(initData);
}

IOReturn X6000FB::initialiseReservedVRAM(void* const self)
{
#define CHECK(_expr)                                                     \
    if (const auto ret = _expr; ret != kIOReturnSuccess) { return ret; }
    static constexpr IOOptionBits mapOptions = kIOMapWriteCombineCache | kIOMapAnywhere;
    CHECK(singleton().mapMemorySubRange(self, AmdReservedMemorySelector::Cursor1_32bpp, 0, 0x40000, mapOptions));
    CHECK(singleton().mapMemorySubRange(self, AmdReservedMemorySelector::Cursor1_2bpp, 0x40000, 0x40000, mapOptions));
    CHECK(singleton().mapMemorySubRange(self, AmdReservedMemorySelector::Cursor2_32bpp, 0x80000, 0x40000, mapOptions));
    CHECK(singleton().mapMemorySubRange(self, AmdReservedMemorySelector::Cursor2_2bpp, 0xC0000, 0x40000, mapOptions));
    CHECK(singleton().mapMemorySubRange(self, AmdReservedMemorySelector::Cursor3_32bpp, 0x100000, 0x40000, mapOptions));
    CHECK(singleton().mapMemorySubRange(self, AmdReservedMemorySelector::Cursor3_2bpp, 0x140000, 0x40000, mapOptions));
    CHECK(singleton().mapMemorySubRange(self, AmdReservedMemorySelector::Cursor4_32bpp, 0x180000, 0x40000, mapOptions));
    CHECK(singleton().mapMemorySubRange(self, AmdReservedMemorySelector::Cursor4_2bpp, 0x1C0000, 0x40000, mapOptions));
    CHECK(
        singleton().mapMemorySubRange(self, AmdReservedMemorySelector::PPLIBReserved, 0x200000, 0x100000, mapOptions));
    CHECK(singleton().mapMemorySubRange(self, AmdReservedMemorySelector::DMCUBReserved, 0x300000, 0x100000,
                                        mapOptions));
    return singleton().mapMemorySubRange(self, AmdReservedMemorySelector::ReserveVRAM, 0, 0x400000, mapOptions);
#undef CHECK
}

static const AmdAsicBrandingTableEntry renoirBrandingTable[] = {
    {0x1636, 0xD1, "Radeon Pro", "Graphics"},
    {0x1636, 0xD3, "Radeon Pro", "Graphics"},
    {"Radeon RX", "Renoir Graphics"},
};

const AmdAsicBrandingTableEntry* X6000FB::getGpuBrandingNameListRenoir(const void*) { return renoirBrandingTable; }

IOReturn X6000FB::dummyIOReturnSuccess() { return kIOReturnSuccess; }

UInt32 X6000FB::wrapControllerPowerUp(void* const self)
{
    auto& m_flags  = getMember<UInt8>(self, 0x5F18);
    auto  send     = (m_flags & 2) == 0;
    m_flags       |= 4;    // All framebuffers enabled
    auto ret       = FunctionCast(wrapControllerPowerUp, singleton().orgControllerPowerUp)(self);
    if (send) { singleton().orgMessageAccelerator(self, IOFBRequestControllerEnabled, nullptr, nullptr, nullptr); }
    return ret;
}

void X6000FB::wrapDpReceiverPowerCtrl(void* const link, const bool powerOn)
{
    FunctionCast(wrapDpReceiverPowerCtrl, singleton().orgDpReceiverPowerCtrl)(link, powerOn);
    IOSleep(250);
}

void* X6000FB::wrapCreateObjectInfo(void* const helper, const UInt32 tableOffset)
{
    const auto ret = FunctionCast(wrapCreateObjectInfo, singleton().orgCreateObjectInfo)(helper, tableOffset);
    if (ret == nullptr) { return ret; }

    const auto infoTable = getMember<DispObjInfoTableV1*>(ret, 0x28);
    const auto n         = infoTable->pathCount;
    for (UInt8 i = 0, j = 0; i < n; i++) {
        // Skip invalid device tags
        if (infoTable->paths[i].devTag == 0) { infoTable->pathCount--; }
        else {
            infoTable->paths[j++] = infoTable->paths[i];
        }
    }

    return ret;
}

static UInt32 getTableOffset(const AmdAtomFwHelper* const biosHelper, const UInt32 index)
{
    const auto romTableOffset = static_cast<const UInt16*>(biosHelper->getImage(ATOM_ROM_TABLE_PTR, sizeof(UInt16)));
    if (romTableOffset == nullptr) { return 0; }
    const auto mdtOffset =
        static_cast<const UInt16*>(biosHelper->getImage(*romTableOffset + ATOM_ROM_DATA_PTR, sizeof(UInt32)));
    if (mdtOffset == nullptr) { return 0; }
    const auto mdt =
        static_cast<const UInt8*>(biosHelper->getImage(*mdtOffset, /*sizeof(atom_master_data_table_v2_1)*/ 0x4A));
    if (mdt == nullptr) { return 0; }
    return reinterpret_cast<const UInt16*>(mdt + sizeof(ATOMCommonTableHeader))[index];
}

AmdAtomVramInfo* X6000FB::wrapCreateVramInfo(AmdAtomFwHelper* const biosHelper, const UInt32 tableOffset)
{
    if (biosHelper == nullptr || tableOffset != 0) {
        return FunctionCast(wrapCreateVramInfo, singleton().orgCreateVramInfo)(biosHelper, tableOffset);
    }
    return AmdAtomVramInfoIGP::createVramInfoIGP(biosHelper, getTableOffset(biosHelper, 0x1E));
}

IOReturn X6000FB::wrapPopulateVramInfo(AmdAtomVramInfo* const self, AtomFirmwareInfo& fwInfo)
{ return self->populateVramInfo(fwInfo); }

IOReturn X6000FB::wrapGetVendorInfo(const void* const self, AGDCVendorInfo_t* const vendorInfo,
                                    const size_t sizeofVendorInfo)
{
    const auto ret = FunctionCast(wrapGetVendorInfo, singleton().orgGetVendorInfo)(self, vendorInfo, sizeofVendorInfo);
    if (ret == kIOReturnSuccess) [[likely]] { vendorInfo->VendorClass = kAGDCVendorClassIntegratedGPU; }
    return ret;
}

// Hack
class AppleACPIPlatformExpert : IOACPIPlatformExpert
{
    friend class X6000FB;
};

size_t X6000FB::readVfctAtomBiosImage(void* const self, UInt8* const buffer, const size_t bufferSize, const bool strict)
{
    const auto pciDevice = getMember<IOPCIDevice*>(self, 0x28);

    const auto expert = static_cast<AppleACPIPlatformExpert*>(pciDevice->getPlatform());
    if (expert == nullptr) [[unlikely]] { return 0; }

    const auto vfctData = expert->getACPITableData("VFCT", 0);
    if (vfctData == nullptr) [[unlikely]] { return 0; }

    const auto vfct = static_cast<const VFCT*>(vfctData->getBytesNoCopy());
    if (vfct == nullptr) [[unlikely]] { return 0; }

    if (sizeof(VFCT) > vfctData->getLength()) [[unlikely]] { return 0; }

    const auto deviceID = pciDevice->extendedConfigRead16(kIOPCIConfigDeviceID);
    const auto vendor   = pciDevice->extendedConfigRead16(kIOPCIConfigVendorID);
    const auto busNum   = pciDevice->getBusNumber();
    const auto devNum   = pciDevice->getDeviceNumber();
    const auto devFunc  = pciDevice->getFunctionNumber();

    for (auto offset = vfct->vbiosImageOffset; offset < vfctData->getLength();) {
        auto vHdr =
            static_cast<const GOPVideoBIOSHeader*>(vfctData->getBytesNoCopy(offset, sizeof(GOPVideoBIOSHeader)));
        if (vHdr == nullptr) [[unlikely]] { return 0; }

        const auto vContent =
            static_cast<const UInt8*>(vfctData->getBytesNoCopy(offset + sizeof(GOPVideoBIOSHeader), vHdr->imageLength));
        if (vContent == nullptr) [[unlikely]] { return 0; }

        offset += sizeof(GOPVideoBIOSHeader) + vHdr->imageLength;

        if (vHdr->imageLength != 0 && vHdr->imageLength <= bufferSize
            && (!strict || (vHdr->pciBus == busNum && vHdr->pciDevice == devNum && vHdr->pciFunction == devFunc))
            && vHdr->vendorID == vendor && vHdr->deviceID == deviceID) [[likely]]
        {
            if (singleton().validateAtomBiosImage(self, const_cast<UInt8*>(vContent), vHdr->imageLength)) [[likely]] {
                memcpy(buffer, vContent, vHdr->imageLength);
                return vHdr->imageLength;
            }
            else {
                SYSLOG("X6000FB", "BIOS Validation Failed - Reading from VFCT.");
            }
        }
        else {
            SYSLOG("NRed",
                   "VFCT image does not match, is empty or too long (pciBus: 0x%X pciDevice: 0x%X pciFunction: 0x%X "
                   "vendorID: 0x%X deviceID: 0x%X imageLength: 0x%X).",
                   vHdr->pciBus, vHdr->pciDevice, vHdr->pciFunction, vHdr->vendorID, vHdr->deviceID, vHdr->imageLength);
        }
    }

    SYSLOG("NRed", "VFCT table present but broken.");
    return 0;
}

size_t X6000FB::readVramAtomBiosImage(void* const self, UInt8* const buffer, const size_t bufferSize)
{
    const auto pciDevice = getMember<IOPCIDevice*>(self, 0x28);

    const auto bar0 =
        pciDevice->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0, kIOMapWriteCombineCache | kIOMapAnywhere);
    if (bar0 == nullptr) [[unlikely]] { return 0; }

    if (bar0->getLength() == 0) [[unlikely]] {
        bar0->release();
        return 0;
    }

    const auto fb = reinterpret_cast<UInt8*>(bar0->getVirtualAddress());

    if (singleton().validateAtomBiosImage(self, fb, bufferSize)) [[likely]] {
        memcpy(buffer, fb, bufferSize);
        bar0->release();
        return bufferSize;
    }

    SYSLOG("X6000FB", "BIOS Validation Failed - Reading from VRAM.");
    bar0->release();
    return 0;
}

// TODO: See `amdgpu_device_need_post`, `amdgpu_get_bios_dgpu`, `amdgpu_get_bios_apu`.
IOReturn X6000FB::readAtomBios(void* const self)
{
    auto& biosImage = getMember<UInt8[0x10000]>(self, 0x48);
    auto  size      = singleton().readEfiAtomBiosImage(self, biosImage, sizeof(biosImage));
    if (size == 0) [[likely]] {
        size = readVfctAtomBiosImage(self, biosImage, sizeof(biosImage));
        if (size == 0) [[unlikely]] {
            size = readVramAtomBiosImage(self, biosImage, sizeof(biosImage));
            if (size == 0) [[unlikely]] {
                size = singleton().readPciAtomBiosImage(self, biosImage, sizeof(biosImage));
                if (size == 0) [[likely]] {
                    size = readVfctAtomBiosImage(self, biosImage, sizeof(biosImage), false);
                    if (size == 0) [[unlikely]] { return kIOReturnInternalError; }
                }
                else if (!singleton().validateAtomBiosImage(self, biosImage, sizeof(biosImage))) [[unlikely]] {
                    SYSLOG("X6000FB", "BIOS Validation Failed - Reading from PCI Device.");
                    return kIOReturnInternalError;
                }
            }
        }
    }
    getMember<size_t>(self, 0x10048) = size;
    return kIOReturnSuccess;
}

AmdAtomPspDirectory* X6000FB::wrapCreatePspDirectory(AmdAtomFwHelper* const biosHelper, const UInt32 tableOffset)
{
    if (biosHelper == nullptr || tableOffset != 0) {
        return FunctionCast(wrapCreatePspDirectory, singleton().orgCreatePspDirectory)(biosHelper, tableOffset);
    }
    return AmdAtomPspDirectoryDummy::create();
}
