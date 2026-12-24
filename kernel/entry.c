#include <linux/module.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/init.h>
#include <linux/kallsyms.h>
#include <linux/set_memory.h>
#include <linux/mutex.h>
#include <linux/slab.h>

#include "comm.h"
#include "memory.h"
#include "process.h"
#include "hide_proc.h"

static DEFINE_MUTEX(init_mutex);
static bool is_initialized = false;

static pid_t client_pid;

static long (*sysop_original_binder_ioctl)(struct file *, unsigned int, unsigned long);

bool is_pid_alive(pid_t pid)
{
	struct task_struct *task;

	if (pid <= 0)
		return false;

	task = get_pid_task(find_get_pid(pid), PIDTYPE_PID);
	if (task) {
		put_task_struct(task);
		return true;
	}
	return false;
}

static long sysop_dispatch_ioctl(struct file *const file, unsigned int const cmd, unsigned long const arg)
{
	COPY_MEMORY cm;
	MODULE_BASE mb;
	char name[0x100] = {0};
	HIDE_PROC *hp = NULL;
	int ret = -1;

	if (cmd == OP_INIT_KEY) {
		if (client_pid != 0 && is_pid_alive(client_pid))
			return -ENOTTY; /* Another client is active */
		client_pid = current->tgid;
	}

	if (client_pid != current->tgid)
		return -ENOIOCTLCMD;

	switch (cmd) {
	case OP_READ_MEM:
		if (copy_from_user(&cm, (void __user *)arg, sizeof(cm)) != 0)
			return -1;
		if (sysop_read_process_memory(cm.pid, cm.addr, cm.buffer, cm.size) == false)
			return -1;
		break;

	case OP_WRITE_MEM:
		if (copy_from_user(&cm, (void __user *)arg, sizeof(cm)) != 0)
			return -1;
		if (sysop_write_process_memory(cm.pid, cm.addr, cm.buffer, cm.size) == false)
			return -1;
		break;

	case OP_MODULE_BASE:
		if (copy_from_user(&mb, (void __user *)arg, sizeof(mb)) != 0 ||
		    copy_from_user(name, (void __user *)mb.name, sizeof(name) - 1) != 0)
			return -1;
		mb.base = sysop_get_module_base(mb.pid, name);
		if (copy_to_user((void __user *)arg, &mb, sizeof(mb)) != 0)
			return -1;
		break;

	case OP_HIDE_PROC:
		if (!is_initialized) {
			mutex_lock(&init_mutex);
			if (!is_initialized) {
#ifdef CONFIG_HIDE_PROC_MODE
				if (hide_proc_init() == 0)
					is_initialized = true;
				else {
					mutex_unlock(&init_mutex);
					return -EFAULT;
				}
#endif
			}
			mutex_unlock(&init_mutex);
		}

		hp = kmalloc(sizeof(HIDE_PROC), GFP_KERNEL);
		if (!hp)
			return -ENOMEM;

		if (copy_from_user(hp, (void __user *)arg, sizeof(HIDE_PROC)) != 0) {
			kfree(hp);
			return -1;
		}

		switch (hp->action) {
		case ACTION_HIDE:
			add_hidden_pid(hp->pid);
			ret = 0;
			break;
		case ACTION_UNHIDE:
			remove_hidden_pid(hp->pid);
			ret = 0;
			break;
		case ACTION_CLEAR:
			clear_hidden_pids();
			ret = 0;
			break;
		default:
			ret = -1;
			break;
		}
		kfree(hp);
		return ret;

	default:
		return -ENOIOCTLCMD;
	}

	return 0;
}

static long sysop_hooked_binder_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	long ret = sysop_dispatch_ioctl(file, cmd, arg);

	if (ret == -ENOIOCTLCMD)
		return sysop_original_binder_ioctl(file, cmd, arg);

	return ret;
}

static int __init sysop_init(void)
{
	char fops_name[] = {'b','i','n','d','e','r','_','f','o','p','s','\0'};
	struct file_operations *binder_fops;

	binder_fops = (struct file_operations *)kallsyms_lookup_name(fops_name);
	if (!binder_fops)
		return 0;

	sysop_original_binder_ioctl = binder_fops->unlocked_ioctl;

	set_memory_rw((unsigned long)binder_fops & PAGE_MASK, 1);
	binder_fops->unlocked_ioctl = sysop_hooked_binder_ioctl;
	set_memory_ro((unsigned long)binder_fops & PAGE_MASK, 1);

	return 0;
}

static void __exit sysop_exit(void)
{
	/* TODO: restore binder_fops->unlocked_ioctl if needed */
}

late_initcall(sysop_init);
module_exit(sysop_exit);
