/* PC stand-ins for the SDK, for test-uw-sites.c only. */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>
extern const off_t KERNEL_OFFSET_PROC_P_VMSPACE;
uint32_t kernel_get_fw_version(void);
intptr_t kernel_get_proc(pid_t pid);
int kernel_copyout(intptr_t from, void *to, size_t len);
int kernel_proc_copyin(pid_t pid, const void *from, intptr_t to, size_t len);
int kernel_get_vmem_protection(pid_t pid, intptr_t at, size_t len);
int kernel_mprotect(pid_t pid, intptr_t at, size_t len, int prot);
intptr_t kernel_dynlib_dlsym(pid_t pid, uint32_t handle, const char *name);
