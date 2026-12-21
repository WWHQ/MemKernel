#include <linux/kernel.h>

uintptr_t sysop_get_module_base(pid_t pid, char *name);

pid_t get_process_pid(const char *name);
