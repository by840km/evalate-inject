#pragma once
// Shared IOCTL contract between usermode launcher and MmStealth.sys.
// Plain C so it can be included from both kernel and usermode code.

#ifdef __cplusplus
extern "C" {
#endif

#define MMSTEALTH_DEVICE_NAME   L"\\Device\\MmStealth"
#define MMSTEALTH_DOSLINK_NAME  L"\\DosDevices\\MmStealth"
#define MMSTEALTH_USERMODE_PATH L"\\\\.\\MmStealth"

#define MMSTEALTH_FILE_DEVICE 0x8000

#define MMSTEALTH_IOCTL_WIPE_HEADERS \
    CTL_CODE(MMSTEALTH_FILE_DEVICE, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define MMSTEALTH_IOCTL_HIDE_VAD \
    CTL_CODE(MMSTEALTH_FILE_DEVICE, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define MMSTEALTH_IOCTL_HIDE_THREAD \
    CTL_CODE(MMSTEALTH_FILE_DEVICE, 0x802, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define MMSTEALTH_IOCTL_HIDE_MODULE \
    CTL_CODE(MMSTEALTH_FILE_DEVICE, 0x803, METHOD_BUFFERED, FILE_ANY_ACCESS)

// NOTE: a full kernel manual-map IOCTL (map a usermode DLL image in target
// from kernel, relocating + resolving imports + unlinking VAD) is intentionally
// NOT provided as a working verified path here. The proven manual-map pipeline
// in this repo is usermode (source/src/manual_map.cpp). For kernel-side
// injection see Nidhogg (kernel injection / hiding) and kdmapper (manual-map
// a kernel driver). See kernel/README.md.

#pragma pack(push, 8)
typedef struct _MMSTEALTH_TARGET {
    unsigned long pid;          // target process id
    unsigned long long base;    // image base in target
    unsigned long long size;    // image size in bytes
    unsigned long flags;        // reserved
} MMSTEALTH_TARGET, *PMMSTEALTH_TARGET;
#pragma pack(pop)

#ifdef __cplusplus
}
#endif
