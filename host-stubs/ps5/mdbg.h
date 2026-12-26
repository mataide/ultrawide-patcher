#pragma once
#include <sys/types.h>
#include <stdint.h>
int mdbg_copyout(pid_t pid, intptr_t from, void *to, size_t len);
int mdbg_copyin(pid_t pid, const void *from, intptr_t to, size_t len);
