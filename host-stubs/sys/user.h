#pragma once
struct kinfo_proc { int ki_structsize; int ki_pid; char ki_comm[32]; };
#ifndef SYS_thr_set_name
#define SYS_thr_set_name 464
#endif
