#include "platform_api_vmcore.h"
#include "platform_api_extension.h"

int bh_platform_init(void) { return 0; }
void bh_platform_destroy(void) {}
void *os_malloc(unsigned size) { return malloc(size); }
void *os_realloc(void *ptr,unsigned size) { return realloc(ptr,size); }
void os_free(void *ptr) { free(ptr); }
int os_printf(const char *format,...) { (void)format; return 0; }
int os_vprintf(const char *format,va_list args) { (void)format; (void)args; return 0; }
uint64 os_time_get_boot_us(void) { return 0; }
uint64 os_time_thread_cputime_us(void) { return 0; }
korp_tid os_self_thread(void) { return 1; }
uint8 *os_thread_get_stack_boundary(void) { return NULL; }
int os_mutex_init(korp_mutex *mutex) { *mutex=0; return 0; }
int os_recursive_mutex_init(korp_mutex *mutex) { return os_mutex_init(mutex); }
int os_mutex_destroy(korp_mutex *mutex) { (void)mutex; return 0; }
int os_mutex_lock(korp_mutex *mutex) { (void)mutex; return 0; }
int os_mutex_unlock(korp_mutex *mutex) { (void)mutex; return 0; }
int os_thread_env_init(void) { return 0; }
void os_thread_env_destroy(void) {}
bool os_thread_env_inited(void) { return true; }
int os_getpagesize(void) { return 4096; }
/* WAMR checks bounds on every access. Its mapping API only needs ordinary,
 * non-executable storage for a page of guest memory in this configuration. */
void *os_mmap(void *hint,size_t size,int prot,int flags,os_file_handle file) {
    (void)hint;
    if (size>65536 || flags || file!=-1 || (prot&MMAP_PROT_EXEC)) return NULL;
    return calloc(1,size);
}
void os_munmap(void *address,size_t size) { (void)size; free(address); }
int os_mprotect(void *address,size_t size,int prot) {
    (void)address;
    return size<=65536 && !(prot&MMAP_PROT_EXEC)?0:-1;
}
void *os_mremap(void *address,size_t old_size,size_t new_size) {
    return os_mremap_slow(address,old_size,new_size);
}
int os_dumps_proc_mem_info(char *out,unsigned int size) {
    if (size) out[0]=0;
    return -1;
}
uint64 bh_get_tick_ms(void) { return os_time_get_boot_us()/1000; }
