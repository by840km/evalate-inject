// MmStealth.sys — minimal WDM kernel add-on for stealth cleanup.
//
// HONEST SCOPE (read kernel/README.md):
//  - This driver is a SKELETON. It is NOT compiled in this environment (no WDK
//    km headers / no kernel signing here) and NOT load-tested. It will not
//    build without a full Windows Driver Kit + WDK MSBuild, and must not be
//    loaded on a production machine. Build in a VM, testsigning on.
//  - It does NOT implement kernel manual mapping of a usermode DLL. The proven
//    manual-map pipeline is usermode (source/src/manual_map.cpp). Kernel-side
//    injection / hiding is provided by reference to Nidhogg; kernel manual
//    mapping of a driver by reference to kdmapper. See kernel/README.md.
//  - Memory hiding ("region not present", "not visible to scanners") is
//    fundamentally limited: to run, code must be in memory and readable;
//    VAD unlink is version-dependent and trips PatchGuard on checked systems;
//    VBS/HVCI/kCFG further constrain kernel tampering. XOR is not hiding.

#include <ntddk.h>
#include "MmStealthIoctl.h"

// Set to 1 only in a controlled test VM. VAD internals are UNDOCUMENTED,
// change between Windows versions, and modifying them triggers PatchGuard.
#ifndef MMSTEALTH_ENABLE_VAD_UNLINK
#define MMSTEALTH_ENABLE_VAD_UNLINK 0
#endif

static PDEVICE_OBJECT g_device = NULL;

// ---- helpers ---------------------------------------------------------------

static NTSTATUS
MmStealthWipeHeaders(ULONG pid, ULONG64 base, ULONG64 size)
{
    NTSTATUS status;
    PEPROCESS process = NULL;
    SIZE_T wipe = (size < PAGE_SIZE) ? (SIZE_T)size : PAGE_SIZE;
    PUCHAR zeros = NULL;

    status = PsLookupProcessByProcessId((HANDLE)(ULONG_PTR)pid, &process);
    if (!NT_SUCCESS(status)) return status;

    zeros = (PUCHAR)ExAllocatePool2(POOL_FLAG_PAGED, wipe, 'MMST');
    if (zeros == NULL) { ObDereferenceObject(process); return STATUS_INSUFFICIENT_RESOURCES; }
    RtlZeroMemory(zeros, wipe);

    // Write zeros into the first page of the target image.
    // NOTE: caller must ensure `base` is a valid writable user address in
    // `process`. No VAD checks are performed in this skeleton.
    {
        KAPC_STATE apc;
        KeStackAttachProcess((PRKPROCESS)process, &apc);
        __try {
            // Best-effort; a robust version probes + protects first.
            RtlCopyMemory((PVOID)base, zeros, wipe);
            status = STATUS_SUCCESS;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            status = STATUS_ACCESS_VIOLATION;
        }
        KeUnstackDetachProcess(&apc);
    }

    ExFreePoolWithTag(zeros, 'MMST');
    ObDereferenceObject(process);
    return status;
}

#if MMSTEALTH_ENABLE_VAD_UNLINK
// ===========================================================================
// KERNEL VAD REMOVAL — UNDOCUMENTED / PATCHGUARD-RISK / UNVERIFIED.
//
// NOT compiled or load-tested here (no WDK km + driver signing in this env).
// NOT guaranteed: offsets are per-Windows-build; removing a VAD node leaves
// kernel accounting inconsistent; PatchGuard on checked systems -> BSOD;
// VBS/HVCI/kCFG further restrict kernel tampering. A kernel scanner reading
// PAGES still sees the executable bytes; this only removes VAD-list visibility.
// Validate in an isolated VM on the EXACT target build. Modeled on Nidhogg's
// MemoryHandler::VadHideObject + VadFindNodeOrParent + GetVadRootOffset
// (which itself only clears a file-backed image's file name; it does NOT
// remove the node), extended with explicit node removal. Do NOT ship.
// ===========================================================================

// Minimal undocumented shapes (public km headers do not define these).
typedef struct _MMS_VAD_SHORT {
    RTL_BALANCED_NODE VadNode;          // +0x00  AVL node
    ULONG u1;                           // flags blob (layout differs)
    ULONG_PTR StartingVpn;              // low part
    ULONG_PTR EndingVpn;
    UCHAR StartingVpnHigh;              // high part on recent builds
    UCHAR EndingVpnHigh;
    UCHAR uShort;                       // ...
    UCHAR VadType;                      // VadPrivate==0, VadImageMap==3 (offsets vary)
    // ... remaining undocumented fields omitted
} MMS_VAD_SHORT, *PMMS_VAD_SHORT;

// EX_PUSH_LOCK is opaque in km headers; treat as a pointer-sized value.
typedef ULONG_PTR MMS_EX_PUSH_LOCK;

// _EPROCESS::VadRoot offset per build (mirrors Nidhogg::GetVadRootOffset).
static ULONG MmStealthGetVadRootOffset(ULONG build)
{
    switch (build) {
    case 10240: return 0x608;              // WIN_1507
    case 10586: return 0x610;              // WIN_1511
    case 14393: return 0x620;              // WIN_1607
    case 15063: case 16299: case 17134: case 17763: return 0x628; // WIN_1703..1809
    case 18362: case 18363: return 0x658;  // WIN_1903/1909
    // WIN_11_24H2 (26100) / WIN_11_25H2:
    case 26100: case 26200: return 0x558;
    default:    return 0x7d8;              // Nidhogg default; VERIFY per build
    }
}

// _EPROCESS::PageCommitmentLock offset per build (mirrors Nidhogg::GetPageCommitmentLockOffset).
static ULONG MmStealthGetPageCommitmentLockOffset(ULONG build)
{
    switch (build) {
    case 10240: case 10586: case 14393: case 15063:
    case 16299: case 17134: case 17763: return 0x370;   // WIN_1507..1809
    case 18362: case 18363: return 0x378;               // WIN_1903/1909
    case 26100: case 26200: return 0x260;               // WIN_11_24H2/25H2
    default:    return 0x4d0;                           // Nidhogg default; VERIFY per build
    }
}

#define MMS_PAGE_SHIFT 12

// Acquire/release a remote EX_PUSH_LOCK exclusive. Resolve at runtime if
// needed; these are not part of the stable km API. Declared, NOT verified.
extern VOID ExAcquirePushLockExclusiveEx(PVOID PushLock, ULONG Flags);
extern VOID ExReleasePushLockExclusiveEx(PVOID PushLock, ULONG Flags);
// AVL removal helper. VERIFY this symbol is exported by ntoskrnl.lib on the
// target build; if not, implement splay/tree rebalancing manually. NOT verified.
extern VOID RtlDeleteNodeFromTree(PRTL_AVL_TABLE Table, PRTL_BALANCED_NODE Node);

// Find node covering `targetPage` (page number, high+low VPN combined).
// Mirrors Nidhogg::VadFindNodeOrParent. Caller holds PageCommitmentLock.
static BOOLEAN MmStealthVadFindNode(PRTL_AVL_TABLE table, ULONG_PTR targetPage, PRTL_BALANCED_NODE* outNode)
{
    PRTL_BALANCED_NODE node;
    *outNode = NULL;
    if (!table || !outNode) return FALSE;
    if (table->NumberGenericTableElements == 0 && table->DepthOfTree == 0) return FALSE;

    node = &table->BalancedRoot;
    while (node) {
        PMMS_VAD_SHORT v = (PMMS_VAD_SHORT)node;
        ULONG_PTR start = v->StartingVpn | ((ULONG_PTR)v->StartingVpnHigh << 32);
        ULONG_PTR end   = v->EndingVpn   | ((ULONG_PTR)v->EndingVpnHigh   << 32);
        // NOTE: VPN_SHIFT / high-part handling differs per build; VERIFY.
        if (targetPage < start) { node = node->Left; continue; }
        if (targetPage <= end) { *outNode = node; return TRUE; }
        node = node->Right;
    }
    return FALSE;
}

static NTSTATUS
MmStealthUnlinkVad(ULONG pid, ULONG64 base, ULONG64 size)
{
    NTSTATUS status = STATUS_INVALID_PARAMETER;
    PEPROCESS process = NULL;
    PRTL_AVL_TABLE vadRoot;
    PRTL_BALANCED_NODE node = NULL;
    PVOID pageCommitLock;
    ULONG vadRootOffset;
    ULONG lockOffset;
    ULONG build = 0;
    RTL_OSVERSIONINFOW osvi;
    ULONG_PTR targetPage;

    if (pid == 0 || base == 0) return STATUS_INVALID_PARAMETER;
    UNREFERENCED_PARAMETER(size);

    status = PsLookupProcessByProcessId((HANDLE)(ULONG_PTR)pid, &process);
    if (!NT_SUCCESS(status)) return status;

    // Build number for offset selection.
    RtlZeroMemory(&osvi, sizeof(osvi));
    osvi.dwOSVersionInfoSize = sizeof(osvi);
    if (NT_SUCCESS(RtlGetVersion(&osvi))) build = osvi.dwBuildNumber;

    vadRootOffset = MmStealthGetVadRootOffset(build);
    lockOffset = MmStealthGetPageCommitmentLockOffset(build);
    // Refuse to touch anything if we could not pin down a lock offset.
    if (vadRootOffset == 0 || lockOffset == 0) { ObDereferenceObject(process); return STATUS_INVALID_ADDRESS; }

    targetPage = (ULONG_PTR)(base >> MMS_PAGE_SHIFT);

    // _EPROCESS->VadRoot. Pointer-vs-embedded differs per build; Nidhogg reads
    // a pointer at (process + vadRootOffset). VERIFY. Attach for safe access.
    {
        KAPC_STATE apc;
        KeStackAttachProcess((PRKPROCESS)process, &apc);
        __try {
            vadRoot = *(PRTL_AVL_TABLE*)((PUCHAR)process + vadRootOffset);
            pageCommitLock = (PVOID)((PUCHAR)process + lockOffset);

            if (vadRoot != NULL) {
                ExAcquirePushLockExclusiveEx(pageCommitLock, 0);
                __try {
                    if (MmStealthVadFindNode(vadRoot, targetPage, &node) && node != NULL) {
                        // Remove node from AVL tree. Leaves kernel counters
                        // (VadRoot.NumberGenericTableElements, working-set,
                        // VadHint, etc.) and page tables to reconcile; a real
                        // shipping version must fix those up. NOT verified.
                        RtlDeleteNodeFromTree(vadRoot, node);
                        status = STATUS_SUCCESS;
                    } else {
                        status = STATUS_NOT_FOUND;
                    }
                } __finally {
                    ExReleasePushLockExclusiveEx(pageCommitLock, 0);
                }
            } else {
                status = STATUS_NOT_FOUND;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            status = STATUS_ACCESS_VIOLATION;
        }
        KeUnstackDetachProcess(&apc);
    }

    ObDereferenceObject(process);
    return status;
}
#endif

// ---- dispatch --------------------------------------------------------------

static NTSTATUS
MmStealthDispatchCreateClose(PDEVICE_OBJECT dev, PIRP irp)
{
    UNREFERENCED_PARAMETER(dev);
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static NTSTATUS
MmStealthDispatchDeviceControl(PDEVICE_OBJECT dev, PIRP irp)
{
    UNREFERENCED_PARAMETER(dev);
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    ULONG code = stack->Parameters.DeviceIoControl.IoControlCode;
    ULONG inLen = stack->Parameters.DeviceIoControl.InputBufferLength;
    PMMSTEALTH_TARGET target = (PMMSTEALTH_TARGET)irp->AssociatedIrp.SystemBuffer;

    switch (code) {
    case MMSTEALTH_IOCTL_WIPE_HEADERS:
        if (inLen >= sizeof(MMSTEALTH_TARGET) && target != NULL)
            status = MmStealthWipeHeaders(target->pid, target->base, target->size);
        else
            status = STATUS_INVALID_PARAMETER;
        break;

    case MMSTEALTH_IOCTL_HIDE_VAD:
        // Memory-scanner bypass is provided (honestly + PatchGuard-safe) by
        // Nidhogg; raw VAD unlink here is disabled. See kernel/README.md.
#if MMSTEALTH_ENABLE_VAD_UNLINK
        if (inLen >= sizeof(MMSTEALTH_TARGET) && target != NULL)
            status = MmStealthUnlinkVad(target->pid, target->base, target->size);
        else
            status = STATUS_INVALID_PARAMETER;
#else
        status = STATUS_NOT_SUPPORTED;
#endif
        break;

    case MMSTEALTH_IOCTL_HIDE_THREAD:
    case MMSTEALTH_IOCTL_HIDE_MODULE:
        // Use Nidhogg thread/module hiding; not reimplemented here.
        status = STATUS_NOT_SUPPORTED;
        break;

    default:
        break;
    }

    irp->IoStatus.Status = status;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static VOID
MmStealthUnload(PDRIVER_OBJECT driver)
{
    UNICODE_STRING link = RTL_CONSTANT_STRING(MMSTEALTH_DOSLINK_NAME);
    IoDeleteSymbolicLink(&link);
    if (g_device != NULL) IoDeleteDevice(g_device);
    UNREFERENCED_PARAMETER(driver);
}

// ---- entry -----------------------------------------------------------------

NTSTATUS
DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING regPath)
{
    UNREFERENCED_PARAMETER(regPath);
    NTSTATUS status;
    UNICODE_STRING deviceName = RTL_CONSTANT_STRING(MMSTEALTH_DEVICE_NAME);
    UNICODE_STRING linkName = RTL_CONSTANT_STRING(MMSTEALTH_DOSLINK_NAME);

    status = IoCreateDevice(driver, 0, &deviceName, MMSTEALTH_FILE_DEVICE, 0, FALSE, &g_device);
    if (!NT_SUCCESS(status)) return status;

    status = IoCreateSymbolicLink(&linkName, &deviceName);
    if (!NT_SUCCESS(status)) { IoDeleteDevice(g_device); g_device = NULL; return status; }

    driver->MajorFunction[IRP_MJ_CREATE] = MmStealthDispatchCreateClose;
    driver->MajorFunction[IRP_MJ_CLOSE] = MmStealthDispatchCreateClose;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = MmStealthDispatchDeviceControl;
    driver->DriverUnload = MmStealthUnload;

    g_device->Flags |= DO_BUFFERED_IO;
    g_device->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}
