/* uw_kmem.h -- v3.11: one lock for every kernel-memory and credential-changing call.
 *
 * Since v3.7 the label watcher runs on its own thread, beside the main thread, the AV worker and
 * the server thread. Two SDK facilities are process-wide and not safe to use from two threads:
 *  - mdbg_copyout/mdbg_copyin raise this process's ucred (authid + caps) and restore it afterwards.
 *    Interleaved, one thread can save the raised credentials as "original" and put them back at the
 *    end, or restore the original ones while another thread is still inside its mdbg call.
 *  - kernel_copyout/kernel_copyin (and kernel_get_proc, kernel_dynlib_dlsym, the vm_map helpers,
 *    which use them) drive one shared kernel pipe pair (rw_pair.0/1). Two threads at once read
 *    each other's data or fail.
 *
 * v3.11 fix for the v3.10 freeze-on-load:
 * The wrappers are linked with -Wl,--wrap=<name> (build-uw-patcher.sh), so the PS5 Payload SDK CRT
 * itself (__crt_start -> __kernel_init / __klog_init / __rtld_init) also goes through __wrap_*.
 * During CRT startup, __rtld_lib_open has NOT run yet, so dynamic PLT/GOT symbols like pthread_once
 * and pthread_mutex_* are still unresolved; calling them in v3.10 froze the console before main().
 * The same happens during CRT teardown after __rtld_lib_close if main() returns.
 *
 * Therefore uw_kmem_enabled lives in .bss (guaranteed 0 at load time). While it is 0, every wrapper
 * bypasses pthread completely (zero PLT calls) and calls __real_* directly. main() calls
 * uw_kmem_enable() once CRT is done and before any second thread starts, and uw_kmem_disable()
 * before returning from main(). Included once, by uw-patcher.c. */
#pragma once

static pthread_mutex_t uw_kmem_mutex;
static volatile int uw_kmem_enabled;
static volatile unsigned long uw_kmem_calls, uw_kmem_waits, uw_kmem_early;

__attribute__((unused)) static void uw_kmem_enable(void)
{
    pthread_mutexattr_t a;
    if (__atomic_load_n(&uw_kmem_enabled, __ATOMIC_ACQUIRE)) return;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&uw_kmem_mutex, &a);
    pthread_mutexattr_destroy(&a);
    __atomic_store_n(&uw_kmem_enabled, 1, __ATOMIC_RELEASE);
}

__attribute__((unused)) static void uw_kmem_disable(void)
{
    __atomic_store_n(&uw_kmem_enabled, 0, __ATOMIC_RELEASE);
}

static int uw_kmem_lock(void)
{
    if (!__atomic_load_n(&uw_kmem_enabled, __ATOMIC_ACQUIRE)) {
        __atomic_add_fetch(&uw_kmem_early, 1, __ATOMIC_RELAXED);
        return 0;
    }
    if (pthread_mutex_trylock(&uw_kmem_mutex) != 0) {
        __atomic_add_fetch(&uw_kmem_waits, 1, __ATOMIC_RELAXED);
        pthread_mutex_lock(&uw_kmem_mutex);
    }
    __atomic_add_fetch(&uw_kmem_calls, 1, __ATOMIC_RELAXED);
    return 1;
}

static void uw_kmem_unlock(int locked)
{
    if (locked) pthread_mutex_unlock(&uw_kmem_mutex);
}

extern int __real_mdbg_copyout(pid_t, intptr_t, void *, size_t);
extern int __real_mdbg_copyin(pid_t, const void *, intptr_t, size_t);
extern int32_t __real_kernel_copyout(intptr_t, void *, size_t);
extern int32_t __real_kernel_copyin(const void *, intptr_t, size_t);
extern intptr_t __real_kernel_get_proc(pid_t);
extern int __real_kernel_proc_copyin(pid_t, const void *, intptr_t, size_t);
extern int __real_kernel_proc_copyout(pid_t, intptr_t, void *, size_t);
extern int __real_kernel_get_vmem_protection(pid_t, intptr_t, size_t);
extern int __real_kernel_mprotect(pid_t, intptr_t, size_t, int);
extern intptr_t __real_kernel_dynlib_dlsym(pid_t, uint32_t, const char *);

int __wrap_mdbg_copyout(pid_t pid, intptr_t addr, void *buf, size_t len)
{
    int locked = uw_kmem_lock();
    int rc = __real_mdbg_copyout(pid, addr, buf, len);
    uw_kmem_unlock(locked);
    return rc;
}

int __wrap_mdbg_copyin(pid_t pid, const void *buf, intptr_t addr, size_t len)
{
    int locked = uw_kmem_lock();
    int rc = __real_mdbg_copyin(pid, buf, addr, len);
    uw_kmem_unlock(locked);
    return rc;
}

int32_t __wrap_kernel_copyout(intptr_t from, void *to, size_t len)
{
    int locked = uw_kmem_lock();
    int32_t rc = __real_kernel_copyout(from, to, len);
    uw_kmem_unlock(locked);
    return rc;
}

int32_t __wrap_kernel_copyin(const void *from, intptr_t to, size_t len)
{
    int locked = uw_kmem_lock();
    int32_t rc = __real_kernel_copyin(from, to, len);
    uw_kmem_unlock(locked);
    return rc;
}

intptr_t __wrap_kernel_get_proc(pid_t pid)
{
    int locked = uw_kmem_lock();
    intptr_t rc = __real_kernel_get_proc(pid);
    uw_kmem_unlock(locked);
    return rc;
}

int __wrap_kernel_proc_copyin(pid_t pid, const void *buf, intptr_t addr, size_t len)
{
    int locked = uw_kmem_lock();
    int rc = __real_kernel_proc_copyin(pid, buf, addr, len);
    uw_kmem_unlock(locked);
    return rc;
}

int __wrap_kernel_proc_copyout(pid_t pid, intptr_t addr, void *buf, size_t len)
{
    int locked = uw_kmem_lock();
    int rc = __real_kernel_proc_copyout(pid, addr, buf, len);
    uw_kmem_unlock(locked);
    return rc;
}

int __wrap_kernel_get_vmem_protection(pid_t pid, intptr_t addr, size_t len)
{
    int locked = uw_kmem_lock();
    int rc = __real_kernel_get_vmem_protection(pid, addr, len);
    uw_kmem_unlock(locked);
    return rc;
}

int __wrap_kernel_mprotect(pid_t pid, intptr_t addr, size_t len, int prot)
{
    int locked = uw_kmem_lock();
    int rc = __real_kernel_mprotect(pid, addr, len, prot);
    uw_kmem_unlock(locked);
    return rc;
}

intptr_t __wrap_kernel_dynlib_dlsym(pid_t pid, uint32_t handle, const char *name)
{
    int locked = uw_kmem_lock();
    intptr_t rc = __real_kernel_dynlib_dlsym(pid, handle, name);
    uw_kmem_unlock(locked);
    return rc;
}
